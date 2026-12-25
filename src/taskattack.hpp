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

#ifndef TASKATTACK_HPP
#define TASKATTACK_HPP

#include "spottedunit.hpp"
#include "taskkillunit.hpp"
#include "tasksupportattack.hpp"

enum {
    ATTACK_STATE_INIT = 0x0,
    ATTACK_STATE_WAIT = 0x1,
    ATTACK_STATE_GATHER_FORCES = 0x2,
    ATTACK_STATE_ADVANCE = 0x3,
    ATTACK_STATE_ADVANCE_USING_TRANSPORT = 0x4,
    ATTACK_STATE_NORMAL_SEARCH = 0x5,
    ATTACK_STATE_BOLD_SEARCH = 0x6,
    ATTACK_STATE_ATTACK = 0x7,
};

class TaskAttack : public Task {
    uint16_t target_team;
    uint8_t op_state;
    SmartList<TaskKillUnit> primary_targets;
    SmartList<TaskKillUnit> secondary_targets;
    SmartPointer<TaskKillUnit> kill_unit_task;
    SmartPointer<TaskSupportAttack> support_attack_task;
    SmartPointer<UnitInfo> leader;
    SmartPointer<Task> leader_task;
    uint32_t access_flags;
    // the domains chosen for the attack, which the air units leave in a turn when they would die near the target
    uint32_t unit_domains{MOBILE_AIR_UNIT | MOBILE_SEA_UNIT | MOBILE_LAND_UNIT};
    // the turn in which the attack last waited for units or destroyed a target
    int32_t march_turn{0};
    SmartPointer<UnitInfo> recon_unit;
    SmartObjectArray<ResourceID> managed_unit_types;
    bool attack_zone_reached;
    // the defenders' fire on the current target, summed once per turn and target
    const SpottedUnit* fire_target{nullptr};
    int32_t fire_turn{-1};
    int32_t defenders_fire{0};
    SmartList<UnitInfo> fodder_units;
    int32_t fodder_turn{-1};
    int32_t fodder_cost{0};

    enum : uint8_t {
        STRIKE_NONE,
        STRIKE_MOVE,
        STRIKE_HOLD,
    };

    /* The losses within this many cells of a target count for the attack's unit domains.
     */
    static constexpr int32_t KillZoneRange{10};

    /* Two attacks merge only while their current targets lie within this many cells.
     */
    static constexpr int32_t MergeRange{8};

    /* An attack takes on further targets within this many cells of one that is gone.
     */
    static constexpr int32_t NextTargetRange{15};

    /* An attack under way holds its units this many turns after it set out or last destroyed a target.
     */
    static constexpr int32_t MarchTurns{10};

    int32_t GetKillZoneLoss(const SpottedUnit* target, uint32_t domains);
    bool IsInSeaKillZone(const SpottedUnit* target);
    uint32_t EvaluateUnitDomains();
    void AvoidAirKillZone();
    void Finish();
    bool RequestReconUnit(ResourceID unit_type, int32_t safe_distance);
    bool FindReconUnit(ResourceID unit_type, int32_t safe_distance);
    bool IsReconUnitUsable(UnitInfo* unit);
    bool IsWithinAttackRange(SpottedUnit* target, Point position);
    void GetSafeDistances(int32_t* safe_distance_air, int32_t* safe_distance_ground);
    void UpdateReconUnit();
    void ChooseFirstTarget();
    void CopyTargets(TaskAttack* other);
    bool IsTargetGroupInSight();
    bool IsThereTimeToPrepare();
    bool MoveUnit(Task* task, UnitInfo* unit, Point site, int32_t caution_level);
    Point FindClosestDirectRoute(UnitInfo* unit, int32_t caution_level);
    bool MoveReconUnit(int32_t caution_level);
    bool IsAttackUnderControl();
    bool PlanMoveForReconUnit();
    bool IsViableLeader(UnitInfo* unit);
    Point GetLeaderDestination();
    void FindNewSiteForUnit(UnitInfo* unit);
    bool MoveUnits();
    bool IsAnyTargetInRange();
    bool IsReconUnitAvailable();
    void EvaluateAttackReadiness();
    bool IsDefenderDangerous(SpottedUnit* spotted_unit);
    bool IsNear(const TaskAttack& other) const;
    void RemoveTask(TaskKillUnit* task);
    void AssessEnemyUnits();
    TaskKillUnit* FindNearestTarget() const;
    TaskKillUnit* FindNextTarget(UnitInfo& unit, const SpottedUnit& lost_target);
    void PassOnUnits(const std::vector<UnitInfo*>& units, const SpottedUnit& lost_target);
    bool AddNextTarget(const SpottedUnit& lost_target);
    void HandOverUnit(UnitInfo& unit, TaskKillUnit& task);
    void AddTargetsWithinReach(SmartList<UnitInfo>& units);
    uint8_t Strike(Task* task, UnitInfo* unit, Point site);
    bool SendFodder(UnitInfo* unit, Point site, int32_t site_damage);
    bool IsFodderMoving();
    int32_t GetStrikeDamage();

    static void FodderMoveFinishedCallback(Task* task, UnitInfo* unit, char result);

public:
    TaskAttack(SpottedUnit* spotted_unit, uint16_t task_priority);
    ~TaskAttack();

    /* Keeps the units of a kill task whose target was destroyed for the targets they can strike this turn.
     */
    void PressOn(TaskKillUnit& task);

    /* Keeps the units of a kill task whose target was destroyed for the attack's other targets, or for further ones
     * near the destroyed one when no other needs them.
     */
    void KeepUnits(TaskKillUnit& task);

    /* Whether one of the attack's kill tasks has a unit.
     */
    bool HasUnits() const;

    bool IsUnitUsable(UnitInfo& unit);
    bool RefusesUnits(uint16_t task_priority) const;
    int32_t GetCautionLevel(UnitInfo& unit);
    uint16_t GetPriority() const;
    std::string WriteStatusLog() const;
    Rect* GetBounds(Rect* bounds);
    uint8_t GetType() const;
    bool IsNeeded();
    bool IsUrgent();
    void AddUnit(UnitInfo& unit);
    void Init();
    void BeginTurn();
    void ChildComplete(Task* task);
    void EndTurn();
    bool ExchangeOperator(UnitInfo& unit);
    bool Execute(UnitInfo& unit);
    void RemoveSelf();
    void RemoveUnit(UnitInfo& unit);
    void EventTargetLost(SpottedUnit& target);

    UnitInfo* DetermineLeader();
    bool MoveCombatUnit(Task* task, UnitInfo* unit);
    int32_t GetHighestScan();
    bool IsDestinationReached(UnitInfo* unit);
    uint32_t GetAccessFlags() const;
    bool IsExecutionPhase();

    /* Adds the units in the attack's kill tasks and their escorts to the list.
     */
    void GetMembers(std::vector<UnitInfo*>& members);

    /* Sums the strength of the members.
     */
    int32_t GetUnitValue();

    /* Sums the attack times rounds of the armed enemies that cover the current target.
     */
    int32_t GetDefendersFire();

    bool IsCurrentTarget(const TaskKillUnit* task) const;
    TaskKillUnit* GetCurrentTask() const;

#if !defined(NDEBUG)
    std::string GetCensus();
#endif /* !defined(NDEBUG) */
};

#endif /* TASKATTACK_HPP */
