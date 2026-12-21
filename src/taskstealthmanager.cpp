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
#include <cstddef>
#include <format>
#include <iterator>
#include <string>
#include <vector>

#include "access.hpp"
#include "aiattack.hpp"
#include "ailog.hpp"
#include "aiplayer.hpp"
#include "builder.hpp"
#include "buildmenu.hpp"
#include "cargo.hpp"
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

/* A target of a strike or a sabotage, the submarines that a strike on it takes, its danger to the team and its worth:
 * its build turns, or for a connector those of the buildings that its loss cuts off.
 */
struct TaskStealthManager_Target {
    SpottedUnit* target;
    int32_t size;
    int32_t danger;
    int32_t worth;
};

/* The target with the submarines that a strike on it takes, its danger to the team and its worth.
 */
static TaskStealthManager_Target TaskStealthManager_MakeTarget(uint16_t team, SpottedUnit& record, int32_t size) {
    TaskStealthManager_Target result;

    result.target = &record;
    result.size = size;
    result.danger = AiAttack_GetDanger(record, team);
    result.worth = (record.GetUnitFlags() & CONNECTOR_UNIT) ? TaskStealthOperation::GetConnectorCut(team, record).turns
                                                            : record.GetValues()->GetAttribute(ATTRIB_TURNS);

    return result;
}

/* Whether the target at the distance ranks before the other target at its distance: the more dangerous first, then
 * the one of more worth, then the nearer.
 */
static bool TaskStealthManager_IsRankedBefore(const TaskStealthManager_Target& target, int32_t distance,
                                              const TaskStealthManager_Target& other, int32_t other_distance) {
    bool result;

    if (target.danger != other.danger) {
        result = target.danger > other.danger;

    } else if (target.worth != other.worth) {
        result = target.worth > other.worth;

    } else {
        result = distance < other_distance;
    }

    return result;
}

#if !defined(NDEBUG)
/* The supplies that a cut part lacks, for the AI log.
 */
static std::string TaskStealthManager_GetLacksName(uint8_t lacks) {
    static constexpr const char* names[] = {"power", "workers", "raw material", "fuel", "gold"};
    std::string result;

    for (size_t i = 0; i < std::size(names); ++i) {
        if (lacks & (1 << i)) {
            if (!result.empty()) {
                result += ", ";
            }

            result += names[i];
        }
    }

    return result;
}
#endif /* !defined(NDEBUG) */

/* The enemy bases that the team knows for each infiltrator that it keeps.
 */
static constexpr int32_t TaskStealthManager_BasesPerInfiltrator{2};

/* The turns of its speed within which an infiltrator beyond the reconnaissance quota goes after an enemy unit that
 * infiltrators counter.
 */
static constexpr int32_t TaskStealthManager_CounterTurns{4};

/* The units of the type that the team has.
 */
static int32_t TaskStealthManager_CountLiveUnits(uint16_t team, ResourceID unit_type) {
    int32_t result = 0;

    for (auto it = UnitsManager_MobileLandSeaUnits.Begin(), it_end = UnitsManager_MobileLandSeaUnits.End();
         it != it_end; ++it) {
        if ((*it).team == team && (*it).GetUnitType() == unit_type && (*it).hits > 0) {
            ++result;
        }
    }

    return result;
}

/* The units of the type that the team has, and the units of the type that it is building.
 */
static int32_t TaskStealthManager_CountUnits(uint16_t team, ResourceID unit_type) {
    int32_t result = TaskStealthManager_CountLiveUnits(team, unit_type);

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

/* Whether an infiltrator can sabotage the target.
 */
static bool TaskStealthManager_IsSabotageTarget(const SpottedUnit& target) {
    const uint32_t unit_flags = target.GetUnitFlags();

    return (unit_flags & ELECTRONIC_UNIT) && !(unit_flags & HOVERING);
}

/* Whether the record is an armed enemy unit that the team knows to be alive.
 */
static bool TaskStealthManager_IsArmedEnemy(uint16_t team, const SpottedUnit& record) {
    return AiPlayer_Teams[team].IsEnemyTeam(record.GetUnitTeam()) && record.GetHits() > 0 && !record.IsArea() &&
           record.GetValues()->GetAttribute(ATTRIB_ATTACK) > 0;
}

/* The infiltrators that the team wants against the armed enemy units that it knows: for each one that an infiltrator
 * can sabotage, the infiltrator's share of the effort against it (AiPlayer::GetCounterShare()). The team's strategy
 * weighs the shares. Submarines follow the parties of the strikes instead (PlanStrikes()).
 */
static int32_t TaskStealthManager_GetCounterInfiltrators(uint16_t team) {
    AiPlayer& player = AiPlayer_Teams[team];
    SmartList<SpottedUnit>& records = player.GetSpottedUnits();
    std::vector<int32_t> shares(UNIT_END, -1);
    int32_t total_share = 0;

    for (auto it = records.Begin(), it_end = records.End(); it != it_end; ++it) {
        if (TaskStealthManager_IsArmedEnemy(team, *it) && TaskStealthManager_IsSabotageTarget(*it)) {
            const ResourceID target_type = (*it).GetUnitType();

            if (shares[target_type] < 0) {
                shares[target_type] = player.GetCounterShare(COMMANDO, target_type);
            }

            total_share += shares[target_type];
        }
    }

    return (total_share + 999) / 1000;
}

/* The submarines that the strikes of the team may take in all: those that the team has and those that the raw
 * materials of its complexes with a shipyard pay for, at a submarine's price there, less those that it keeps for
 * reconnaissance. The price is what the shipyard spends on the build at the team's build turns and at the rate of the
 * build, so it follows Cost research and the rate.
 */
static int32_t TaskStealthManager_GetStrikeCap(uint16_t team, int32_t recon_submarines) {
    const ResourceID builder_type = Builder_GetBuilderType(team, SUBMARNE);
    const int32_t build_time = BuildMenu_GetTurnsToBuild(SUBMARNE, team);
    const int32_t submarines = TaskStealthManager_CountLiveUnits(team, SUBMARNE);
    std::vector<Complex*> complexes;
    int32_t paid_submarines = 0;

    AILOG(log, "Stealth manager: strike cap.");

    if (builder_type != INVALID_ID) {
        for (auto it = UnitsManager_StationaryUnits.Begin(), it_end = UnitsManager_StationaryUnits.End(); it != it_end;
             ++it) {
            if ((*it).team == team && (*it).GetUnitType() == builder_type && (*it).hits > 0 && (*it).GetComplex() &&
                std::find(complexes.begin(), complexes.end(), (*it).GetComplex()) == complexes.end()) {
                complexes.push_back((*it).GetComplex());
            }
        }
    }

    for (Complex* const complex : complexes) {
        Cargo materials;
        Cargo capacity;
        int32_t turns;

        complex->GetCargoInfo(materials, capacity);

        const int32_t rate = TaskCreateUnit::GetBuildRate(materials.raw);
        const int32_t price = std::max(BuildMenu_GetBuildCost(builder_type, build_time, rate, INT16_MAX, &turns), 1);

        paid_submarines += materials.raw / price;

        AILOG_LOG(log, "Complex {}: {} raw materials, {} for a submarine in {} turns at {}x.", complex->GetId(),
                  materials.raw, price, turns, rate);
    }

    const int32_t result = std::max(submarines + paid_submarines - recon_submarines, 0);

    AILOG_LOG(log, "Cap {}: submarines {} and {} paid for, {} kept for reconnaissance.", result, submarines,
              paid_submarines, recon_submarines);

    return result;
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
 * force, and when the strike may wait for new ones, the force's nearest shipyard for those the team has to build.
 * INT32_MAX when the force has neither.
 */
static int32_t TaskStealthManager_GetStrikeDistance(const TaskStealthManager_StrikeForce& force, Point site,
                                                    int32_t size, bool may_wait) {
    std::vector<int32_t> distances;
    int32_t result = INT32_MAX;

    for (const Point& submarine : force.submarines) {
        distances.push_back(Access_GetSquaredDistance(submarine, site));
    }

    std::sort(distances.begin(), distances.end());

    if (size > 0 && static_cast<int32_t>(distances.size()) >= size) {
        result = distances[size - 1];

    } else if (size > 0 && may_wait) {
        for (const Point& shipyard : force.shipyards) {
            result = std::min(result, Access_GetSquaredDistance(shipyard, site));
        }

        if (result != INT32_MAX && !distances.empty()) {
            result = std::max(result, distances.back());
        }
    }

    return result;
}

/* Takes the submarines nearest to the site that a strike of the size gets out of the force, all of them when the
 * force has fewer.
 */
static void TaskStealthManager_TakeSubmarines(TaskStealthManager_StrikeForce& force, Point site, int32_t size) {
    for (int32_t i = 0; i < size && !force.submarines.empty(); ++i) {
        size_t nearest = 0;

        for (size_t j = 1; j < force.submarines.size(); ++j) {
            if (Access_GetSquaredDistance(force.submarines[j], site) <
                Access_GetSquaredDistance(force.submarines[nearest], site)) {
                nearest = j;
            }
        }

        force.submarines.erase(force.submarines.begin() + static_cast<std::ptrdiff_t>(nearest));
    }
}

/* Whether the unit of the map gets to a cell next to the target, on foot or on the transporter of the map.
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

void TaskStealthManager::PlanStrikes(int32_t cap) {
    if (ResourceManager_GetSettings()->GetNumericValue("opponent") >= OPPONENT_TYPE_AVERAGE &&
        TaskStealthManager_CountUnits(m_team, SUBMARNE) > 0) {
        AiPlayer& player = AiPlayer_Teams[m_team];
        const int32_t reach =
            UnitsManager_GetCurrentUnitValues(&UnitsManager_TeamInfo[m_team], SUBMARNE)->GetAttribute(ATTRIB_SPEED) *
            TaskStealthManager_StrikeTurns;
        SmartList<SpottedUnit>& records = player.GetSpottedUnits();
        std::vector<TaskStealthManager_Target> targets;
        TaskStealthManager_StrikeForce force;
        int32_t planned = CountStrikeSubmarines();
        int32_t passed_over = 0;
        bool is_waiting = false;
        bool is_cap_reached = false;
        size_t best_index;

        for (auto it = operations.Begin(), it_end = operations.End(); it != it_end && !is_waiting; ++it) {
            is_waiting = (*it).GetOperation() == STEALTH_OPERATION_STRIKE && (*it).IsNeeded();
        }

        for (auto it = records.Begin(), it_end = records.End(); it != it_end; ++it) {
            if (!IsTargeted(*it) && !IsUnreachable(*it) && TaskStealthOperation::IsStrikeTarget(m_team, *it)) {
                targets.push_back(
                    TaskStealthManager_MakeTarget(m_team, *it, TaskStealthOperation::GetStrikeSize(m_team, *it)));
            }
        }

        TaskStealthManager_FindStrikeForce(m_team, force);

        do {
            int32_t best_distance = INT32_MAX;

            best_index = targets.size();

            for (size_t i = 0; i < targets.size(); ++i) {
                const TaskStealthManager_Target& target = targets[i];

                if (target.target) {
                    const int32_t distance = TaskStealthManager_GetStrikeDistance(
                        force, target.target->GetLastPosition(), target.size, !is_waiting);

                    if (distance <= reach * reach &&
                        (best_index == targets.size() ||
                         TaskStealthManager_IsRankedBefore(target, distance, targets[best_index], best_distance))) {
                        best_index = i;
                        best_distance = distance;
                    }
                }
            }

            if (best_index < targets.size()) {
                SpottedUnit* const best_target = targets[best_index].target;
                const int32_t size = targets[best_index].size;

                if (size > cap) {
                    ++passed_over;

                } else if (planned + size > cap) {
                    AILOG(log,
                          "Stealth manager: strike on {} at [{},{}] waits for room under the cap, party {}, {} of {} "
                          "planned.",
                          ResourceManager_GetUnit(best_target->GetUnitType()).GetSingularName().data(),
                          best_target->GetLastPositionX() + 1, best_target->GetLastPositionY() + 1, size, planned, cap);

                    is_cap_reached = true;

                } else {
                    AILOG(log,
                          "Stealth manager: strike {} at [{},{}], danger {}, worth {}, party {}, spares {}, shots per "
                          "submarine {}, its submarines within {} cells.",
                          ResourceManager_GetUnit(best_target->GetUnitType()).GetSingularName().data(),
                          best_target->GetLastPositionX() + 1, best_target->GetLastPositionY() + 1,
                          targets[best_index].danger, targets[best_index].worth, size,
                          size - TaskStealthOperation::GetVolleySize(m_team, *best_target),
                          TaskStealthOperation::GetStrikerShots(m_team),
                          static_cast<int32_t>(std::sqrt(best_distance)));

#if !defined(NDEBUG)
                    if (best_target->GetUnitFlags() & CONNECTOR_UNIT) {
                        const TaskStealthOperation::Cut cut =
                            TaskStealthOperation::GetConnectorCut(m_team, *best_target);

                        AILOG_LOG(log, "Its loss cuts off {} buildings of {} build turns from {}.", cut.buildings,
                                  cut.turns, TaskStealthManager_GetLacksName(cut.lacks));
                    }
#endif /* !defined(NDEBUG) */

                    StartOperation(STEALTH_OPERATION_STRIKE, best_target, nullptr);

                    planned += size;

                    if (static_cast<int32_t>(force.submarines.size()) >= size) {
                        TaskStealthManager_TakeSubmarines(force, best_target->GetLastPosition(), size);

                    } else {
                        force.submarines.clear();
                        is_waiting = true;
                    }
                }

                targets[best_index].target = nullptr;
            }
        } while (best_index < targets.size() && !is_cap_reached);

        if (passed_over > 0) {
            AILOG(log, "Stealth manager: {} targets passed over, as their parties pass the cap of {}.", passed_over,
                  cap);
        }
    }
}

int32_t TaskStealthManager::CountStrikeSubmarines() const {
    int32_t result = 0;

    for (auto it = operations.Begin(), it_end = operations.End(); it != it_end; ++it) {
        if ((*it).GetOperation() == STEALTH_OPERATION_STRIKE && (*it).GetTarget()) {
            result += TaskStealthOperation::GetStrikeSize(m_team, *(*it).GetTarget());
        }
    }

    return result;
}

void TaskStealthManager::PlanSabotage(int32_t recon_infiltrators) {
    AiPlayer& player = AiPlayer_Teams[m_team];
    SmartList<SpottedUnit>& records = player.GetSpottedUnits();
    std::vector<UnitInfo*> infiltrators;
    std::vector<TaskStealthManager_Target> targets;
    std::vector<int32_t> shares(UNIT_END, -1);
    int32_t spare_count = -recon_infiltrators;

    for (auto it = operations.Begin(), it_end = operations.End(); it != it_end; ++it) {
        if ((*it).GetOperation() == STEALTH_OPERATION_RECON) {
            for (auto unit_it = (*it).GetUnits().Begin(), unit_it_end = (*it).GetUnits().End(); unit_it != unit_it_end;
                 ++unit_it) {
                if ((*unit_it).GetUnitType() == COMMANDO) {
                    ++spare_count;

                    if ((*unit_it).shots > 0 && !(*unit_it).IsDetectedByOtherTeam() &&
                        TaskObtainUnits::IsCandidate(unit_it->Get(), m_team, TASK_PRIORITY_STEALTH_OPERATION, false)) {
                        infiltrators.push_back(unit_it->Get());
                    }
                }
            }
        }
    }

    if (spare_count > 0 && !infiltrators.empty()) {
        for (auto it = records.Begin(), it_end = records.End(); it != it_end; ++it) {
            if (TaskStealthManager_IsArmedEnemy(m_team, *it) && !IsTargeted(*it) && !IsUnreachable(*it)) {
                const ResourceID target_type = (*it).GetUnitType();

                if (shares[target_type] < 0) {
                    shares[target_type] = player.GetCounterShare(COMMANDO, target_type);
                }

                if (shares[target_type] > 0) {
                    targets.push_back(TaskStealthManager_MakeTarget(m_team, *it, 0));
                }
            }
        }
    }

    for (size_t i = 0; i < infiltrators.size() && spare_count > 0; ++i) {
        UnitInfo& unit = *infiltrators[i];
        const int32_t reach = unit.GetBaseValues()->GetAttribute(ATTRIB_SPEED) * TaskStealthManager_CounterTurns;
        TransporterMap transporter_map(&unit, 0x01, CAUTION_LEVEL_NONE, TaskMove::GetFerryType(unit));
        size_t best_index = targets.size();
        int32_t best_distance = INT32_MAX;

        for (size_t j = 0; j < targets.size(); ++j) {
            SpottedUnit* const target = targets[j].target;

            if (target && Access_GetSquaredDistance(&unit, target->GetLastPosition()) <= reach * reach) {
                const int32_t distance = TaskStealthManager_GetBaseDistance(m_team, target->GetLastPosition());

                if ((best_index == targets.size() ||
                     TaskStealthManager_IsRankedBefore(targets[j], distance, targets[best_index], best_distance)) &&
                    AiAttack_IsStealthActionWorthy(&unit, *target) &&
                    TaskStealthManager_IsReachable(transporter_map, *target)) {
                    best_index = j;
                    best_distance = distance;
                }
            }
        }

        if (best_index < targets.size()) {
            SpottedUnit* const best_target = targets[best_index].target;

            AILOG(log, "Stealth manager: {} at [{},{}] counters {} at [{},{}], danger {}, worth {}.",
                  ResourceManager_GetUnit(unit.GetUnitType()).GetSingularName().data(), unit.grid_x + 1,
                  unit.grid_y + 1, ResourceManager_GetUnit(best_target->GetUnitType()).GetSingularName().data(),
                  best_target->GetLastPositionX() + 1, best_target->GetLastPositionY() + 1, targets[best_index].danger,
                  targets[best_index].worth);

            StartOperation(STEALTH_OPERATION_SABOTAGE, best_target, &unit);

            targets[best_index].target = nullptr;

            --spare_count;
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
        TransporterMap transporter_map(&unit, 0x01, CAUTION_LEVEL_NONE, TaskMove::GetFerryType(unit));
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

bool TaskStealthManager::IsReconUnitType(uint16_t team, ResourceID unit_type) {
    UnitValues* const values = UnitsManager_GetCurrentUnitValues(&UnitsManager_TeamInfo[team], unit_type);

    return UnitInfo_IsStealthUnitType(unit_type) && values->GetAttribute(ATTRIB_STORAGE) == 0;
}

bool TaskStealthManager::IsUnitUsable(UnitInfo& unit) { return UnitInfo_IsStealthUnitType(unit.GetUnitType()); }

std::string TaskStealthManager::WriteStatusLog() const {
    return std::format("Stealth manager ({} operations)", operations.GetCount());
}

uint8_t TaskStealthManager::GetType() const { return TaskType_TaskStealthManager; }

bool TaskStealthManager::IsEndTurnNeeded() { return false; }

void TaskStealthManager::AddUnit(UnitInfo& unit) {
    if (IsUnitUsable(unit)) {
        const uint8_t operation =
            IsReconUnitType(m_team, unit.GetUnitType()) ? STEALTH_OPERATION_RECON : STEALTH_OPERATION_STANDBY;

        StartOperation(operation, nullptr, &unit);
    }
}

void TaskStealthManager::BeginTurn() {
    if (planned_turn != GameManager_TurnCounter) {
        const int32_t opponent = ResourceManager_GetSettings()->GetNumericValue("opponent");
        const int32_t strategy = AiPlayer_Teams[m_team].GetStrategy();
        const int32_t counter_infiltrators = TaskStealthManager_GetCounterInfiltrators(m_team);
        int32_t recon_infiltrators = 0;
        int32_t recon_submarines = 0;
        int32_t wanted_carriers = 0;
        bool has_idle_carrier = false;

        planned_turn = GameManager_TurnCounter;

        AILOG(log, "{}: begin turn.", WriteStatusLog());

        if (strategy == AI_STRATEGY_ESPIONAGE) {
            recon_infiltrators = 2;

        } else if (opponent >= OPPONENT_TYPE_EXPERT) {
            recon_infiltrators = 1;
        }

        recon_infiltrators = std::max(recon_infiltrators, TaskStealthManager_GetBaseInfiltrators(m_team));

        if (opponent >= OPPONENT_TYPE_AVERAGE) {
            recon_submarines = (strategy == AI_STRATEGY_SEA) ? 2 : 1;
        }

        AILOG_LOG(log,
                  "Wanted for reconnaissance and against enemies: infiltrators {} and {}, submarines {} and the "
                  "parties of the strikes.",
                  recon_infiltrators, counter_infiltrators, recon_submarines);

        UpdateUnreachableTargets();
        RequestKills();
        PlanCaptures();

        const int32_t strike_cap =
            (opponent >= OPPONENT_TYPE_AVERAGE) ? TaskStealthManager_GetStrikeCap(m_team, recon_submarines) : 0;

        PlanStrikes(strike_cap);

        const int32_t strike_submarines = std::min(CountStrikeSubmarines(), strike_cap);

        AILOG_LOG(log, "Submarines for the strikes: {} within the cap of {}.", strike_submarines, strike_cap);

        PlanSabotage(recon_infiltrators);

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

        BuildUnits(COMMANDO, recon_infiltrators + counter_infiltrators);
        BuildUnits(SUBMARNE, recon_submarines + strike_submarines);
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
