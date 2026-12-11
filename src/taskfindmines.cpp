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

#include "taskfindmines.hpp"

#include <cmath>
#include <memory>

#include "access.hpp"
#include "ailog.hpp"
#include "aiplayer.hpp"
#include "game_manager.hpp"
#include "resource_manager.hpp"
#include "task_manager.hpp"
#include "taskobtainunits.hpp"
#include "transportermap.hpp"
#include "unit.hpp"
#include "units_manager.hpp"

TaskFindMines::TaskFindMines(uint16_t team_, Point point_)
    : TaskAbstractSearch(team_, nullptr, TASK_PRIORITY_FIND_MINES, point_) {}

TaskFindMines::~TaskFindMines() {}

std::string TaskFindMines::WriteStatusLog() const { return "Look for enemy land/sea mines"; }

uint8_t TaskFindMines::GetType() const { return TaskType_TaskFindMines; }

/* The task's first surveyor, otherwise the surveyor a request of the task would take: the team's surveyor nearest to
 * the task's point that a request may take. nullptr when there is none.
 */
UnitInfo* TaskFindMines::FindSurveyor() {
    UnitInfo* result = nullptr;

    if (units.GetCount() > 0) {
        result = units.Begin()->Get();

    } else {
        int32_t minimum_distance = INT32_MAX;

        for (auto it = UnitsManager_MobileLandSeaUnits.Begin(), it_end = UnitsManager_MobileLandSeaUnits.End();
             it != it_end; ++it) {
            if ((*it).GetUnitType() == SURVEYOR &&
                TaskObtainUnits::IsCandidate(it->Get(), m_team, GetPriority(), false)) {
                const int32_t distance = Access_GetApproximateDistance(point.x - (*it).grid_x, point.y - (*it).grid_y);

                if (!result || distance < minimum_distance) {
                    result = it->Get();
                    minimum_distance = distance;
                }
            }
        }
    }

    return result;
}

/* A suspected mine cell out of the team's kill zones: a surveyor does not search where other danger is.
 */
bool TaskFindMines::IsSearchSite(Point site) {
    return AiPlayer_Teams[m_team].GetMineMapEntry(site) > 0 && !AiPlayer_Teams[m_team].GetKillZones().IsKillZone(site);
}

/* The search sites that are safe and accessible for a surveyor and that the surveyor of FindSurveyor() reaches.
 * Without such a surveyor, the safe and accessible ones. Counted once per turn, and again after a failed search.
 */
int32_t TaskFindMines::CountSearchSites() {
    if (search_sites_turn != GameManager_TurnCounter) {
        UnitInfo* const unit = FindSurveyor();
        int8_t** const mine_map = AiPlayer_Teams[m_team].GetMineMap();
        int16_t** const damage_potential_map =
            unit ? AiPlayer_Teams[m_team].GetDamagePotentialMap(unit, CAUTION_LEVEL_AVOID_ALL_DAMAGE)
                 : AiPlayer_Teams[m_team].GetDamagePotentialMap(SURVEYOR, CAUTION_LEVEL_AVOID_ALL_DAMAGE);
        std::unique_ptr<TransporterMap> map;

        search_sites = 0;
        search_sites_turn = GameManager_TurnCounter;

        if (unit) {
            const bool is_amphibious = ResourceManager_GetUnit(unit->GetUnitType()).GetLandType() & SURFACE_TYPE_WATER;

            map = std::make_unique<TransporterMap>(unit, 1, CAUTION_LEVEL_AVOID_ALL_DAMAGE,
                                                   is_amphibious ? INVALID_ID : AIRTRANS);
        }

        if (damage_potential_map && mine_map) {
            for (int32_t x = 0; x < ResourceManager_MapSize.x; ++x) {
                for (int32_t y = 0; y < ResourceManager_MapSize.y; ++y) {
                    if (IsSearchSite(Point(x, y)) && damage_potential_map[x][y] <= 0 &&
                        Access_IsAccessible(SURVEYOR, m_team, x, y, AccessModifier_EnemySameClassBlocks) &&
                        (!map || map->Search(Point(x, y)))) {
                        ++search_sites;
                    }
                }
            }
        }

        AILOG(log, "Find mines: {} sites to search.", search_sites);
    }

    return search_sites;
}

void TaskFindMines::BeginTurn() {
    AILOG(log, "Find mines: begin turn");

    if (units.GetCount() > 0 && requestors == 0) {
        const uint32_t valuable_sites = std::sqrt(CountSearchSites()) * 0.25;

        if (units.GetCount() < valuable_sites) {
            ++requestors;

            ObtainUnit();
        }
    }

    TaskAbstractSearch::BeginTurn();
}

bool TaskFindMines::Execute(UnitInfo& unit) {
    bool result;

    AILOG(log, "Find mines: move finished.");

    if (unit.IsReadyForOrders(this) && unit.speed) {
        FindDestination(unit, 1);

        result = true;

    } else {
        AILOG_LOG(log, "Not ready for orders.");

        result = false;
    }

    return result;
}

/* A failed search counts the sites again before the task asks for another surveyor.
 */
void TaskFindMines::OnUnitReleased(UnitInfo& unit) {
    search_sites_turn = -1;

    TaskAbstractSearch::OnUnitReleased(unit);
}

/* Only while a surveyor reaches a suspected mine cell, so that a surveyor is not taken and released again and again.
 */
bool TaskFindMines::IsUnitWanted() { return CountSearchSites() > 0; }

bool TaskFindMines::IsVisited(UnitInfo& unit, Point site) { return !IsSearchSite(site); }

void TaskFindMines::ObtainUnit() {
    SmartPointer<TaskObtainUnits> obtain_units_task = new (std::nothrow) TaskObtainUnits(this, point);

    obtain_units_task->AddUnit(SURVEYOR);

    TaskManager.AppendTask(*obtain_units_task);
}
