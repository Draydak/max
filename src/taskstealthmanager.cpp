/* Copyright (c) 2026 M.A.X. Port Team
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

#include "taskstealthmanager.hpp"

#include <algorithm>
#include <cmath>
#include <format>
#include <vector>

#include "access.hpp"
#include "aiattack.hpp"
#include "ailog.hpp"
#include "aiplayer.hpp"
#include "builder.hpp"
#include "game_manager.hpp"
#include "resource_manager.hpp"
#include "settings.hpp"
#include "task_manager.hpp"
#include "taskcreateunit.hpp"
#include "taskmove.hpp"
#include "taskobtainunits.hpp"
#include "transportermap.hpp"
#include "units_manager.hpp"

/* The turns of its speed within which an infiltrator looks for a target to sabotage, and the turns after which the
 * team tries again a target that it gave up on.
 */
static constexpr int32_t TaskStealthManager_SabotageTurns{2};
static constexpr int32_t TaskStealthManager_RetryTurns{10};

/* The turns of a submarine's speed within which the submarines of a strike are from its target.
 */
static constexpr int32_t TaskStealthManager_StrikeTurns{3};

/* The cells of the submarines that a strike of the team may take, and of the shipyards that build new ones.
 */
struct TaskStealthManager_StrikeForce {
    std::vector<Point> submarines;
    std::vector<Point> shipyards;
};

/* The enemy bases that the team knows for each infiltrator that it keeps.
 */
static constexpr int32_t TaskStealthManager_BasesPerInfiltrator{2};

/* The units of the type that the team has, and the units of the type that it is building.
 */
static int32_t TaskStealthManager_CountUnits(uint16_t team, ResourceID unit_type) {
    int32_t result = 0;

    for (auto it = UnitsManager_MobileLandSeaUnits.Begin(), it_end = UnitsManager_MobileLandSeaUnits.End();
         it != it_end; ++it) {
        if ((*it).team == team && (*it).GetUnitType() == unit_type && (*it).hits > 0) {
            ++result;
        }
    }

    for (auto it = TaskManager.GetTaskList().Begin(), it_end = TaskManager.GetTaskList().End(); it != it_end; ++it) {
        if ((*it).GetTeam() == team && (*it).GetType() == TaskType_TaskCreateUnit &&
            dynamic_cast<TaskCreateUnit*>(it->Get())->GetUnitType() == unit_type) {
            ++result;
        }
    }

    return result;
}

/* The infiltrators that the team keeps for the enemy bases that it knows.
 */
static int32_t TaskStealthManager_GetBaseInfiltrators(uint16_t team) {
    const int32_t enemy_bases = static_cast<int32_t>(AiPlayer_Teams[team].GetEnemyBases().size());

    return (enemy_bases + TaskStealthManager_BasesPerInfiltrator - 1) / TaskStealthManager_BasesPerInfiltrator;
}

/* Whether the team has a factory that builds the type.
 */
static bool TaskStealthManager_HasFactory(uint16_t team, ResourceID unit_type) {
    const ResourceID builder_type = Builder_GetBuilderType(team, unit_type);

    return builder_type != INVALID_ID && TaskMove::FindUnit(&UnitsManager_StationaryUnits, team, builder_type);
}

/* The squared distance from the site to the nearest base of the team, zero when the team has no base.
 */
static int32_t TaskStealthManager_GetBaseDistance(uint16_t team, Point site) {
    const std::vector<BaseCircle>& bases = AiPlayer_Teams[team].GetOwnBases();
    int32_t result = bases.empty() ? 0 : INT32_MAX;

    for (size_t i = 0; i < bases.size(); ++i) {
        result = std::min(result, Access_GetSquaredDistance(site, bases[i].center));
    }

    return result;
}

/* The strike force of the team as it stands now.
 */
static void TaskStealthManager_FindStrikeForce(uint16_t team, TaskStealthManager_StrikeForce& force) {
    const ResourceID builder_type = Builder_GetBuilderType(team, SUBMARNE);

    for (auto it = UnitsManager_MobileLandSeaUnits.Begin(), it_end = UnitsManager_MobileLandSeaUnits.End();
         it != it_end; ++it) {
        if ((*it).GetUnitType() == SUBMARNE &&
            TaskObtainUnits::IsCandidate(it->Get(), team, TASK_PRIORITY_STEALTH_OPERATION, false)) {
            force.submarines.push_back(Point((*it).grid_x, (*it).grid_y));
        }
    }

    for (auto it = UnitsManager_StationaryUnits.Begin(), it_end = UnitsManager_StationaryUnits.End(); it != it_end;
         ++it) {
        if ((*it).team == team && (*it).GetUnitType() == builder_type && (*it).hits > 0) {
            force.shipyards.push_back(Point((*it).grid_x, (*it).grid_y));
        }
    }
}

/* The squared distance from the site within which the submarines of a strike of the size are: the nearest ones of the
 * force, and its nearest shipyard for those the team has to build. INT32_MAX when the force has neither.
 */
static int32_t TaskStealthManager_GetStrikeDistance(const TaskStealthManager_StrikeForce& force, Point site,
                                                    int32_t size) {
    std::vector<int32_t> distances;
    int32_t result = INT32_MAX;

    for (const Point& submarine : force.submarines) {
        distances.push_back(Access_GetSquaredDistance(submarine, site));
    }

    std::sort(distances.begin(), distances.end());

    if (size > 0 && static_cast<int32_t>(distances.size()) >= size) {
        result = distances[size - 1];

    } else if (size > 0) {
        for (const Point& shipyard : force.shipyards) {
            result = std::min(result, Access_GetSquaredDistance(shipyard, site));
        }

        if (result != INT32_MAX && !distances.empty()) {
            result = std::max(result, distances.back());
        }
    }

    return result;
}

/* Whether the unit of the map walks to a cell next to the target.
 */
static bool TaskStealthManager_IsReachable(TransporterMap& transporter_map, const SpottedUnit& target) {
    Rect bounds;
    bool result = false;

    target.GetLastBounds(&bounds);

    for (int32_t grid_x = bounds.ulx - 1; grid_x <= bounds.lrx && !result; ++grid_x) {
        for (int32_t grid_y = bounds.uly - 1; grid_y <= bounds.lry && !result; ++grid_y) {
            if (grid_x >= 0 && grid_y >= 0 && grid_x < ResourceManager_MapSize.x &&
                grid_y < ResourceManager_MapSize.y &&
                (grid_x < bounds.ulx || grid_x >= bounds.lrx || grid_y < bounds.uly || grid_y >= bounds.lry)) {
                result = transporter_map.Search(Point(grid_x, grid_y));
            }
        }
    }

    return result;
}

TaskStealthManager::TaskStealthManager(uint16_t team_) : Task(team_, nullptr, TASK_PRIORITY_STEALTH_RECON) {}

TaskStealthManager::~TaskStealthManager() {}

bool TaskStealthManager::IsLeftToInfiltrators(const SpottedUnit& target) {
    return target.GetUnitTeam() == PLAYER_TEAM_ALIEN &&
           ResourceManager_GetSettings()->GetNumericValue("opponent") >= OPPONENT_TYPE_EXPERT;
}

bool TaskStealthManager::IsCaptureTarget(const SpottedUnit& target) {
    const uint32_t unit_flags = target.GetUnitFlags();

    return IsLeftToInfiltrators(target) && target.GetHits() > 0 && !target.IsArea() && (unit_flags & ELECTRONIC_UNIT) &&
           !(unit_flags & (STATIONARY | HOVERING)) &&
           Access_IsValidAttackTarget(COMMANDO, target.GetUnitType(), target.GetLastPosition());
}

void TaskStealthManager::StartOperation(uint8_t operation, SpottedUnit* target, UnitInfo* unit) {
    SmartPointer<TaskStealthOperation> stealth_operation(new (std::nothrow)
                                                             TaskStealthOperation(this, operation, target));

    operations.PushBack(*stealth_operation);

    TaskManager.AppendTask(*stealth_operation);

    if (unit) {
        unit->RemoveTasks();

        stealth_operation->AddUnit(*unit);
    }
}

bool TaskStealthManager::IsTargeted(const SpottedUnit& target) const {
    bool result = false;

    for (auto it = operations.Begin(), it_end = operations.End(); it != it_end && !result; ++it) {
        result = (*it).GetTarget() == &target;
    }

    return result;
}

bool TaskStealthManager::IsUnreachable(const SpottedUnit& target) const {
    bool result = false;

    for (size_t i = 0; i < unreachable_targets.size() && !result; ++i) {
        result = unreachable_targets[i].target.Get() == &target;
    }

    return result;
}

void TaskStealthManager::UpdateUnreachableTargets() {
    SmartList<SpottedUnit>& records = AiPlayer_Teams[m_team].GetSpottedUnits();
    std::vector<UnreachableTarget> kept_targets;

    for (size_t i = 0; i < unreachable_targets.size(); ++i) {
        if (GameManager_TurnCounter - unreachable_targets[i].turn < TaskStealthManager_RetryTurns &&
            records.Find(*unreachable_targets[i].target) != records.End()) {
            kept_targets.push_back(unreachable_targets[i]);
        }
    }

    unreachable_targets = kept_targets;
}

int32_t TaskStealthManager::CountOperations(uint8_t operation) const {
    int32_t result = 0;

    for (auto it = operations.Begin(), it_end = operations.End(); it != it_end; ++it) {
        if ((*it).GetOperation() == operation) {
            ++result;
        }
    }

    return result;
}

void TaskStealthManager::RequestKills() {
    AiPlayer& player = AiPlayer_Teams[m_team];
    SmartList<SpottedUnit>& records = player.GetSpottedUnits();
    SmartList<SpottedUnit> threats;

    for (auto it = records.Begin(), it_end = records.End(); it != it_end; ++it) {
        const ResourceID unit_type = (*it).GetUnitType();
        const bool is_land_detector = Access_IsStealthLandDetector(unit_type);
        const bool is_sea_detector = Access_IsStealthSeaDetector(unit_type);

        if ((is_land_detector || is_sea_detector) && !(*it).GetTask() && (*it).GetHits() > 0 && !(*it).IsArea() &&
            player.IsEnemyTeam((*it).GetUnitTeam())) {
            UnitValues* const values = (*it).GetValues();
            const int32_t reach = values->GetAttribute(ATTRIB_SCAN) + values->GetAttribute(ATTRIB_SPEED) + 1;
            const Point position = (*it).GetLastPosition();
            bool is_threat = false;

            for (auto unit_it = UnitsManager_MobileLandSeaUnits.Begin(),
                      unit_it_end = UnitsManager_MobileLandSeaUnits.End();
                 unit_it != unit_it_end && !is_threat; ++unit_it) {
                if ((*unit_it).team == m_team && (*unit_it).hits > 0 && (*unit_it).GetOrder() != ORDER_IDLE &&
                    ((is_land_detector && (*unit_it).GetUnitType() == COMMANDO) ||
                     (is_sea_detector && UnitsManager_IsUnitUnderWater(unit_it->Get())))) {
                    is_threat = Access_GetSquaredDistance(unit_it->Get(), position) <= reach * reach;
                }
            }

            if (is_threat) {
                threats.PushBack(*it);
            }
        }
    }

    for (auto it = threats.Begin(), it_end = threats.End(); it != it_end; ++it) {
        AILOG(log, "Stealth manager: attack {} at [{},{}] before it finds a hidden unit.",
              ResourceManager_GetUnit((*it).GetUnitType()).GetSingularName().data(), (*it).GetLastPositionX() + 1,
              (*it).GetLastPositionY() + 1);

        player.DetermineAttack(it->Get(), TASK_PRIORITY_ATTACK_MOBILE);
    }
}

void TaskStealthManager::PlanCaptures() {
    if (CountOperations(STEALTH_OPERATION_CAPTURE) == 0 &&
        (TaskMove::FindUnit(&UnitsManager_MobileLandSeaUnits, m_team, COMMANDO) ||
         TaskStealthManager_HasFactory(m_team, COMMANDO))) {
        SmartList<SpottedUnit>& records = AiPlayer_Teams[m_team].GetSpottedUnits();
        SpottedUnit* best_target = nullptr;
        int32_t best_distance = INT32_MAX;

        for (auto it = records.Begin(), it_end = records.End(); it != it_end; ++it) {
            if (IsCaptureTarget(*it) && !IsTargeted(*it) && !IsUnreachable(*it)) {
                const int32_t distance = TaskStealthManager_GetBaseDistance(m_team, (*it).GetLastPosition());

                if (!best_target || distance < best_distance) {
                    best_target = it->Get();
                    best_distance = distance;
                }
            }
        }

        if (best_target) {
            AILOG(log, "Stealth manager: capture {} at [{},{}].",
                  ResourceManager_GetUnit(best_target->GetUnitType()).GetSingularName().data(),
                  best_target->GetLastPositionX() + 1, best_target->GetLastPositionY() + 1);

            StartOperation(STEALTH_OPERATION_CAPTURE, best_target, nullptr);
        }
    }
}

void TaskStealthManager::PlanStrikes() {
    if (ResourceManager_GetSettings()->GetNumericValue("opponent") >= OPPONENT_TYPE_AVERAGE &&
        CountOperations(STEALTH_OPERATION_STRIKE) == 0 && TaskStealthManager_CountUnits(m_team, SUBMARNE) > 0) {
        const int32_t reach =
            UnitsManager_GetCurrentUnitValues(&UnitsManager_TeamInfo[m_team], SUBMARNE)->GetAttribute(ATTRIB_SPEED) *
            TaskStealthManager_StrikeTurns;
        SmartList<SpottedUnit>& records = AiPlayer_Teams[m_team].GetSpottedUnits();
        TaskStealthManager_StrikeForce force;
        SpottedUnit* best_target = nullptr;
        bool best_is_hunter = false;
        int32_t best_distance = INT32_MAX;

        TaskStealthManager_FindStrikeForce(m_team, force);

        for (auto it = records.Begin(), it_end = records.End(); it != it_end; ++it) {
            if (!IsTargeted(*it) && !IsUnreachable(*it) && TaskStealthOperation::IsStrikeTarget(m_team, *it)) {
                const ResourceID unit_type = (*it).GetUnitType();
                const bool is_hunter =
                    Access_IsStealthSeaDetector(unit_type) && Access_IsValidAttackTargetType(unit_type, SUBMARNE);
                const int32_t distance = TaskStealthManager_GetStrikeDistance(
                    force, (*it).GetLastPosition(), TaskStealthOperation::GetStrikeSize(m_team, *it));

                if (distance <= reach * reach && (!best_target || (is_hunter && !best_is_hunter) ||
                                                  (is_hunter == best_is_hunter && distance < best_distance))) {
                    best_target = it->Get();
                    best_is_hunter = is_hunter;
                    best_distance = distance;
                }
            }
        }

        if (best_target) {
            AILOG(log, "Stealth manager: strike {} at [{},{}], its submarines within {} cells.",
                  ResourceManager_GetUnit(best_target->GetUnitType()).GetSingularName().data(),
                  best_target->GetLastPositionX() + 1, best_target->GetLastPositionY() + 1,
                  static_cast<int32_t>(std::sqrt(best_distance)));

            StartOperation(STEALTH_OPERATION_STRIKE, best_target, nullptr);
        }
    }
}

bool TaskStealthManager::IsOrderWaiting(ResourceID unit_type) const {
    bool result = false;

    for (auto it = TaskManager.GetTaskList().Begin(), it_end = TaskManager.GetTaskList().End(); it != it_end && !result;
         ++it) {
        if ((*it).GetType() == TaskType_TaskCreateUnit && (*it).GetParent() == this) {
            TaskCreateUnit* const create_unit_task = dynamic_cast<TaskCreateUnit*>(it->Get());

            result = create_unit_task->GetUnitType() == unit_type && !create_unit_task->IsActivelyBuilding();
        }
    }

    return result;
}

void TaskStealthManager::BuildUnits(ResourceID unit_type, int32_t wanted_count) {
    const ResourceID builder_type = Builder_GetBuilderType(m_team, unit_type);
    const bool is_factory_requested =
        unit_type == COMMANDO && builder_type != INVALID_ID && Builder_IsBuildable(m_team, builder_type);

    if (wanted_count > 0 && Builder_IsBuildable(m_team, unit_type) &&
        (is_factory_requested || TaskStealthManager_HasFactory(m_team, unit_type)) && !IsOrderWaiting(unit_type) &&
        Task_EstimateTurnsTillMissionEnd() >
            UnitsManager_GetCurrentUnitValues(&UnitsManager_TeamInfo[m_team], unit_type)->GetAttribute(ATTRIB_TURNS) &&
        TaskStealthManager_CountUnits(m_team, unit_type) < wanted_count) {
        SmartPointer<TaskCreateUnit> create_unit_task(new (std::nothrow) TaskCreateUnit(
            unit_type, this, Point(ResourceManager_MapSize.x / 2, ResourceManager_MapSize.y / 2)));

        AILOG(log, "Stealth manager: build {}.", ResourceManager_GetUnit(unit_type).GetSingularName().data());

        TaskManager.AppendTask(*create_unit_task);
    }
}

bool TaskStealthManager::StartSabotage(UnitInfo& unit) {
    bool result = false;

    if (unit.GetUnitType() == COMMANDO && unit.shots > 0 && !unit.IsDetectedByOtherTeam()) {
        AiPlayer& player = AiPlayer_Teams[m_team];
        SmartList<SpottedUnit>& records = player.GetSpottedUnits();
        const int32_t reach = unit.GetBaseValues()->GetAttribute(ATTRIB_SPEED) * TaskStealthManager_SabotageTurns;
        TransporterMap transporter_map(&unit, 0x01, CAUTION_LEVEL_NONE, INVALID_ID);
        SpottedUnit* best_target = nullptr;
        bool best_is_disabled = false;
        int32_t best_value = 0;
        int32_t best_distance = INT32_MAX;

        for (auto it = records.Begin(), it_end = records.End(); it != it_end; ++it) {
            const uint16_t target_team = (*it).GetUnitTeam();

            if ((player.IsEnemyTeam(target_team) || target_team == PLAYER_TEAM_ALIEN) && (*it).GetHits() > 0 &&
                !(*it).IsArea() && (!(*it).GetUnit() || (*it).GetUnit()->team != m_team) && !IsTargeted(*it) &&
                !IsUnreachable(*it)) {
                const int32_t distance = Access_GetSquaredDistance(&unit, (*it).GetLastPosition());

                if (distance <= reach * reach && AiAttack_IsStealthActionWorthy(&unit, *it)) {
                    const bool is_disabled = (*it).IsDisabled();
                    const int32_t value = (*it).GetNormalRateBuildCost();

                    if ((!best_target || (is_disabled && !best_is_disabled) ||
                         (is_disabled == best_is_disabled &&
                          (value > best_value || (value == best_value && distance < best_distance)))) &&
                        TaskStealthManager_IsReachable(transporter_map, *it)) {
                        best_target = it->Get();
                        best_is_disabled = is_disabled;
                        best_value = value;
                        best_distance = distance;
                    }
                }
            }
        }

        if (best_target) {
            AILOG(log, "Stealth manager: {} at [{},{}] goes after {} at [{},{}].",
                  ResourceManager_GetUnit(unit.GetUnitType()).GetSingularName().data(), unit.grid_x + 1,
                  unit.grid_y + 1, ResourceManager_GetUnit(best_target->GetUnitType()).GetSingularName().data(),
                  best_target->GetLastPositionX() + 1, best_target->GetLastPositionY() + 1);

            StartOperation(STEALTH_OPERATION_SABOTAGE, best_target, &unit);

            result = true;
        }
    }

    return result;
}

bool TaskStealthManager::IsUnitUsable(UnitInfo& unit) { return UnitInfo_IsStealthUnitType(unit.GetUnitType()); }

std::string TaskStealthManager::WriteStatusLog() const {
    return std::format("Stealth manager ({} operations)", operations.GetCount());
}

uint8_t TaskStealthManager::GetType() const { return TaskType_TaskStealthManager; }

bool TaskStealthManager::IsEndTurnNeeded() { return false; }

void TaskStealthManager::AddUnit(UnitInfo& unit) {
    if (IsUnitUsable(unit)) {
        const uint8_t operation = (unit.GetBaseValues()->GetAttribute(ATTRIB_STORAGE) > 0) ? STEALTH_OPERATION_STANDBY
                                                                                           : STEALTH_OPERATION_RECON;

        StartOperation(operation, nullptr, &unit);
    }
}

void TaskStealthManager::BeginTurn() {
    if (planned_turn != GameManager_TurnCounter) {
        const int32_t opponent = ResourceManager_GetSettings()->GetNumericValue("opponent");
        const int32_t strategy = AiPlayer_Teams[m_team].GetStrategy();
        int32_t wanted_infiltrators = 0;
        int32_t wanted_submarines = 0;
        int32_t wanted_carriers = 0;
        bool has_idle_carrier = false;

        planned_turn = GameManager_TurnCounter;

        AILOG(log, "{}: begin turn.", WriteStatusLog());

        UpdateUnreachableTargets();
        RequestKills();
        PlanCaptures();
        PlanStrikes();

        if (strategy == AI_STRATEGY_ESPIONAGE) {
            wanted_infiltrators = 2;

        } else if (opponent >= OPPONENT_TYPE_EXPERT) {
            wanted_infiltrators = 1;
        }

        wanted_infiltrators = std::max(wanted_infiltrators, TaskStealthManager_GetBaseInfiltrators(m_team));

        if (opponent >= OPPONENT_TYPE_AVERAGE) {
            wanted_submarines = (strategy == AI_STRATEGY_SEA) ? 2 : 1;
        }

        for (auto it = operations.Begin(), it_end = operations.End(); it != it_end && !has_idle_carrier; ++it) {
            if ((*it).GetOperation() == STEALTH_OPERATION_STANDBY) {
                for (auto unit_it = (*it).GetUnits().Begin(), unit_it_end = (*it).GetUnits().End();
                     unit_it != unit_it_end && !has_idle_carrier; ++unit_it) {
                    has_idle_carrier = (*unit_it).storage == 0;
                }
            }
        }

        if (!has_idle_carrier) {
            wanted_carriers = (TaskStealthManager_CountUnits(m_team, INFANTRY) +
                               TaskStealthManager_CountUnits(m_team, COMMANDO) + 8) /
                              10;
        }

        BuildUnits(COMMANDO, wanted_infiltrators);
        BuildUnits(SUBMARNE, wanted_submarines);
        BuildUnits(CLNTRANS, wanted_carriers);
    }
}

void TaskStealthManager::ChildComplete(Task* task) {
    if (task->GetType() == TaskType_TaskStealthOperation) {
        TaskStealthOperation* const stealth_operation = dynamic_cast<TaskStealthOperation*>(task);

        if (stealth_operation->IsBlocked() && stealth_operation->GetTarget()) {
            unreachable_targets.push_back({stealth_operation->GetTarget(), GameManager_TurnCounter});
        }

        operations.Remove(*stealth_operation);
    }
}

void TaskStealthManager::RemoveSelf() {
    SmartPointer<Task> task(this);
    SmartList<TaskStealthOperation> stopped_operations(operations);

    for (auto it = stopped_operations.Begin(), it_end = stopped_operations.End(); it != it_end; ++it) {
        (*it).RemoveSelf();
    }

    operations.Clear();
    unreachable_targets.clear();

    m_parent = nullptr;

    TaskManager.RemoveTask(*this);
}
