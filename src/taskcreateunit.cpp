/* Copyright (c) 2022 M.A.X. Port Team
 *
 * Permission is hereby granted, free of charge, to any person obtaining a copy
 * of this software and associated documentation files (the "Software"), to deal
 * in the Software without restriction, including without limitation the rights
 * to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
 * copies of the Software, and to permit persons to whom the Software is
 * furnished to do so, subject to the following conditions:
 *
 * The above copyright notice and this permission notice shall be included in all
 * copies or substantial portions of the Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
 * AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 * LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
 * OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
 * SOFTWARE.
 */

#include "taskcreateunit.hpp"

#include <format>

#include "ai.hpp"
#include "ailog.hpp"
#include "builder.hpp"
#include "buildmenu.hpp"
#include "game_manager.hpp"
#include "settings.hpp"
#include "task_manager.hpp"
#include "taskactivate.hpp"
#include "taskescort.hpp"
#include "unit.hpp"
#include "units_manager.hpp"

enum {
    CREATE_UNIT_STATE_INITIALIZING,
    CREATE_UNIT_STATE_OBTAININING_BUILDER,
    CREATE_UNIT_STATE_WAITING_FOR_MATERIALS,
    CREATE_UNIT_STATE_BUILDING,
    CREATE_UNIT_STATE_ACTIVATING,
    CREATE_UNIT_STATE_FINISHED
};

#if !defined(NDEBUG)
// the need that an order serves, the first task above its requests, for the AI log
static std::string TaskCreateUnit_GetNeed(Task* task) {
    while (task && task->GetType() == TaskType_TaskObtainUnits) {
        task = task->GetParent();
    }

    return task ? task->WriteStatusLog() : std::string("no task");
}
#endif /* !defined(NDEBUG) */

TaskCreateUnit::TaskCreateUnit(ResourceID unit_type, Task* task, Point site_)
    : TaskCreate(task, task->GetPriority(), unit_type), site(site_), op_state(CREATE_UNIT_STATE_INITIALIZING) {}

TaskCreateUnit::TaskCreateUnit(UnitInfo* unit_, Task* task)
    : TaskCreate(task, unit_), site(unit_->grid_x, unit_->grid_y), op_state(CREATE_UNIT_STATE_BUILDING) {}

TaskCreateUnit::~TaskCreateUnit() {}

uint16_t TaskCreateUnit::GetPriority() const {
    uint16_t result;

    if (m_parent) {
        result = m_parent->GetPriority();

    } else {
        result = m_base_priority;
    }

    return result;
}

std::string TaskCreateUnit::WriteStatusLog() const {
    std::string result = std::format("Create a {}", ResourceManager_GetUnit(unit_type).GetSingularName().data());

    if (builder && builder->GetBuildRate() > 1) {
        result += " at x2 rate";
    }

    return result;
}

uint8_t TaskCreateUnit::GetType() const { return TaskType_TaskCreateUnit; }

// an order is needed while it is not finished, its need wants it and the mission leaves the time to build it
bool TaskCreateUnit::IsNeeded() {
    return op_state != CREATE_UNIT_STATE_FINISHED && m_parent && m_parent->IsNeeded() &&
           Task_EstimateTurnsTillMissionEnd() >
               UnitsManager_GetCurrentUnitValues(&UnitsManager_TeamInfo[m_team], unit_type)->GetAttribute(ATTRIB_TURNS);
}

void TaskCreateUnit::AddUnit(UnitInfo& unit_) {
    AILOG(log, "Task Create Unit: Add builder {}.",
          ResourceManager_GetUnit(unit_.GetUnitType()).GetSingularName().data());

    if (op_state == CREATE_UNIT_STATE_OBTAININING_BUILDER && (unit_.flags & STATIONARY)) {
        op_state = CREATE_UNIT_STATE_WAITING_FOR_MATERIALS;
        builder = unit_;

        if (IsUnitStillNeeded()) {
            builder->AddTask(this);
            StartBuild();
        }

    } else if (op_state == CREATE_UNIT_STATE_FINISHED && (unit_.flags & STATIONARY)) {
        TaskManager.ClearUnitTasksAndRemindAvailable(&unit_);

    } else if (op_state != CREATE_UNIT_STATE_FINISHED && unit_type == unit_.GetUnitType()) {
        op_state = CREATE_UNIT_STATE_FINISHED;

        TaskEscort_AppendEscorts(&unit_);

        TaskManager.ClearUnitTasksAndRemindAvailable(&unit_);

        if (builder) {
            TaskManager.ClearUnitTasksAndRemindAvailable(&*builder);
        }

        m_parent = nullptr;

        TaskManager.RemoveTask(*this);
    }
}

void TaskCreateUnit::Init() {
    AILOG(log, "Task Create Unit: Begin.");

    if (builder) {
        builder->AddTask(this);
    }

    RemindTurnStart(true);
}

void TaskCreateUnit::BeginTurn() {
    AILOG(log, "Task Create Unit: Begin Turn.");

    if (op_state == CREATE_UNIT_STATE_WAITING_FOR_MATERIALS) {
        StartBuild();
    }

    if (op_state == CREATE_UNIT_STATE_BUILDING && builder->GetOrderState() == ORDER_STATE_UNIT_READY) {
        op_state = CREATE_UNIT_STATE_ACTIVATING;

        builder->GetParent()->AddTask(this);

        SmartPointer<Task> activate_task(new (std::nothrow) TaskActivate(builder->GetParent(), this, &*builder));

        TaskManager.AppendTask(*activate_task);
    }

    EndTurn();
}

void TaskCreateUnit::EndTurn() {
    AILOG(log, "Create {}: End Turn.", ResourceManager_GetUnit(unit_type).GetSingularName().data());

    if (op_state == CREATE_UNIT_STATE_INITIALIZING) {
        const auto builder_type = Builder_GetBuilderType(m_team, unit_type);

        if (builder_type != INVALID_ID) {
            SmartPointer<TaskObtainUnits> task_obtain_units = new (std::nothrow) TaskObtainUnits(this, site);
            op_state = CREATE_UNIT_STATE_OBTAININING_BUILDER;

            task_obtain_units->AddUnit(builder_type);

            TaskManager.AppendTask(*task_obtain_units);

        } else {
            RemoveSelf();
        }
    }

    if (op_state != CREATE_UNIT_STATE_FINISHED) {
        IsUnitStillNeeded();
    }
}

bool TaskCreateUnit::Execute(UnitInfo& unit_) {
    if (op_state != CREATE_UNIT_STATE_FINISHED && unit_.GetUnitType() == unit_type) {
        AddUnit(unit_);
    }

    if (op_state != CREATE_UNIT_STATE_FINISHED && builder == unit_) {
        BeginTurn();
    }

    return false;
}

void TaskCreateUnit::RemoveUnit(UnitInfo& unit_) {
    AILOG(log, "Task Create Unit: Remove {}.", ResourceManager_GetUnit(unit_.GetUnitType()).GetSingularName().data());

    if (builder == unit_) {
        if (op_state <= CREATE_UNIT_STATE_BUILDING) {
            op_state = CREATE_UNIT_STATE_INITIALIZING;
        }

        builder = nullptr;
    }
}

void TaskCreateUnit::EventZoneCleared(Zone* zone, bool status) {}

bool TaskCreateUnit::IsActivelyBuilding() { return op_state >= CREATE_UNIT_STATE_BUILDING; }

int32_t TaskCreateUnit::GetBuildRate(int32_t raw_materials) {
    int32_t result = 1;

    if (raw_materials > 100 && ResourceManager_GetSettings()->GetNumericValue("opponent") >= OPPONENT_TYPE_AVERAGE) {
        result = 2;
    }

    return result;
}

bool TaskCreateUnit::IsStartable(UnitInfo& factory) {
    bool result = false;

    if ((op_state == CREATE_UNIT_STATE_OBTAININING_BUILDER || op_state == CREATE_UNIT_STATE_WAITING_FOR_MATERIALS) &&
        GameManager_IsActiveTurn(m_team) && factory.GetComplex()) {
        Cargo materials;
        Cargo capacity;

        factory.GetComplex()->GetCargoInfo(materials, capacity);

        if (materials.raw >= Cargo_GetRawConsumptionRate(factory.GetUnitType(), GetBuildRate(materials.raw)) &&
            ((unit_type != ENGINEER && unit_type != CONSTRCT) || Task_GetReadyUnitsCount(m_team, unit_type) <= 0 ||
             !TaskManager_NeedToReserveRawMaterials(m_team))) {
            result = IsFuelFreed(factory, false);
        }
    }

    return result;
}

/* Whether the fuel of the factory's complex lets a build start: below 10 fuel, greenhouses and communication towers go
 * off first as far as the team's mining stations ask for it, or the build waits. Only a start switches them off.
 */
bool TaskCreateUnit::IsFuelFreed(UnitInfo& factory, bool is_start) {
    Cargo materials;
    Cargo capacity;
    bool result = true;

    factory.GetComplex()->GetCargoInfo(materials, capacity);

    if (materials.fuel < 10) {
        int32_t mining_station_count = 0;
        int32_t buildings_count = 0;
        int32_t switched_on_count = 0;
        int32_t power_consumption = 0;
        int32_t required_mining_stations;

        for (auto it = UnitsManager_StationaryUnits.Begin(), it_end = UnitsManager_StationaryUnits.End(); it != it_end;
             ++it) {
            if ((*it).team == m_team) {
                if ((*it).GetUnitType() == MININGST) {
                    ++mining_station_count;

                } else if ((*it).GetUnitType() == GREENHSE || (*it).GetUnitType() == COMMTWR) {
                    ++buildings_count;

                    if ((*it).IsSwitchedOn()) {
                        ++switched_on_count;
                    }

                } else if ((*it).GetOrder() == ORDER_BUILD && (*it).GetOrderState() != ORDER_STATE_UNIT_READY) {
                    int32_t consumption = Cargo_GetPowerConsumptionRate((*it).GetUnitType());

                    if (consumption > 0) {
                        power_consumption += consumption;
                    }
                }
            }
        }

        required_mining_stations = 6 - (mining_station_count % 6);

        if (required_mining_stations > 3) {
            required_mining_stations = 0;
        }

        required_mining_stations -= power_consumption;

        if (buildings_count >= required_mining_stations) {
            if (buildings_count > 0) {
                int32_t buildings_to_shut_down = buildings_count - required_mining_stations + 1;

                result = switched_on_count >= buildings_to_shut_down;

                if (result && is_start) {
                    for (auto it = UnitsManager_StationaryUnits.Begin(), it_end = UnitsManager_StationaryUnits.End();
                         it != it_end && buildings_to_shut_down > 0; ++it) {
                        if ((*it).team == m_team && (*it).GetUnitType() == GREENHSE && (*it).IsSwitchedOn()) {
                            UnitsManager_SetNewOrder(it->Get(), ORDER_REQUEST_COMMAND, ORDER_POWER_OFF,
                                                     ORDER_STATE_INIT);

                            --buildings_to_shut_down;
                        }
                    }

                    for (auto it = UnitsManager_StationaryUnits.Begin(), it_end = UnitsManager_StationaryUnits.End();
                         it != it_end && buildings_to_shut_down > 0; ++it) {
                        if ((*it).team == m_team && (*it).GetUnitType() == COMMTWR && (*it).IsSwitchedOn()) {
                            UnitsManager_SetNewOrder(it->Get(), ORDER_REQUEST_COMMAND, ORDER_POWER_OFF,
                                                     ORDER_STATE_INIT);

                            --buildings_to_shut_down;
                        }
                    }
                }

            } else {
                Cargo mining_production;
                Cargo mining_capacity;

                /* consider corner case where there is plenty of available raw materials but there are no fuel
                 * reserves even if production capacity is available */

                factory.GetComplex()->GetCargoMining(mining_production, mining_capacity);

                result = materials.raw >= (capacity.raw / 2) && materials.fuel == 0 &&
                         mining_capacity.fuel != mining_production.fuel;
            }
        }
    }

    return result;
}

/* Starts the build at the factory, or gives the factory back when the order cannot start there. The need of the order
 * picks the type at the start, and the order leaves when its need takes nothing from the factory.
 */
void TaskCreateUnit::StartBuild() {
    SDL_assert(op_state == CREATE_UNIT_STATE_WAITING_FOR_MATERIALS);

    if (IsStartable(*builder)) {
        const ResourceID need_type = m_parent ? m_parent->ChooseUnitType(unit_type, builder->GetUnitType()) : unit_type;

        if (need_type != INVALID_ID) {
            SmartObjectArray<ResourceID> build_list;
            Cargo materials;
            Cargo capacity;

            AILOG(log, "Create {}: the {} starts a {} for {}.",
                  ResourceManager_GetUnit(unit_type).GetSingularName().data(),
                  ResourceManager_GetUnit(builder->GetUnitType()).GetSingularName().data(),
                  ResourceManager_GetUnit(need_type).GetSingularName().data(), TaskCreateUnit_GetNeed(m_parent.Get()));

            unit_type = need_type;

            builder->GetComplex()->GetCargoInfo(materials, capacity);

            IsFuelFreed(*builder, true);

            op_state = CREATE_UNIT_STATE_BUILDING;

            builder->SetBuildRate(GetBuildRate(materials.raw));

            build_list.PushBack(&unit_type);

            builder->SetBuildList(build_list);
            builder->BuildOrder(ORDER_REQUEST_COMMAND, {.move_to = Point(0, 0)});

        } else {
            AILOG(log, "Create {}: the order leaves, {} takes nothing from the {}.",
                  ResourceManager_GetUnit(unit_type).GetSingularName().data(), TaskCreateUnit_GetNeed(m_parent.Get()),
                  ResourceManager_GetUnit(builder->GetUnitType()).GetSingularName().data());

            Abort();
        }

    } else {
        AILOG(log, "Create {}: the factory goes back, the build cannot start there now.",
              ResourceManager_GetUnit(unit_type).GetSingularName().data());

        TaskManager.ClearUnitTasksAndRemindAvailable(&*builder);
    }
}

bool TaskCreateUnit::IsUnitStillNeeded() {
    bool result;

    if (op_state <= CREATE_UNIT_STATE_BUILDING) {
        if (GameManager_IsActiveTurn(m_team)) {
            if (IsNeeded()) {
                result = true;

            } else if (builder && op_state == CREATE_UNIT_STATE_BUILDING &&
                       (builder->GetOrderState() != ORDER_STATE_EXECUTING_ORDER ||
                        builder->build_time != BuildMenu_GetTurnsToBuild(unit_type, m_team))) {
                result = true;

            } else {
                AILOG(log, "Create {}: aborting, no longer needed.",
                      ResourceManager_GetUnit(unit_type).GetSingularName().data());

                Abort();

                result = false;
            }

        } else {
            result = true;
        }

    } else {
        result = true;
    }

    return result;
}

void TaskCreateUnit::Abort() {
    if (op_state == CREATE_UNIT_STATE_BUILDING && builder) {
        UnitsManager_SetNewOrder(&*builder, ORDER_REQUEST_COMMAND, ORDER_CANCEL_BUILD, ORDER_STATE_BUILD_CANCEL);
    }

    op_state = CREATE_UNIT_STATE_FINISHED;

    if (builder) {
        TaskManager.ClearUnitTasksAndRemindAvailable(&*builder);
    }

    builder = nullptr;
    m_parent = nullptr;

    TaskManager.RemoveTask(*this);
}

bool TaskCreateUnit::HasCommittedToSite() { return op_state >= CREATE_UNIT_STATE_BUILDING; }
