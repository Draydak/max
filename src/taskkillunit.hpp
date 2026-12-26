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

#ifndef TASKKILLUNIT_HPP
#define TASKKILLUNIT_HPP

#include <vector>

#include "spottedunit.hpp"
#include "task.hpp"
#include "transportermap.hpp"
#include "weighttable.hpp"

class TaskAttack;

class TaskKillUnit : public Task {
public:
    /* A unit and the damage that it is expected to deal.
     */
    struct UnitDamage {
        SmartPointer<UnitInfo> unit;
        int32_t damage;
    };

private:
    uint16_t unit_requests;
    SmartPointer<SpottedUnit> spotted_unit;
    SmartList<UnitInfo> units;
    // the damage each unit was expected to deal when it joined the task
    std::vector<UnitDamage> unit_damages;
    uint16_t required_damage;
    uint16_t hits;
    SmartPointer<UnitInfo> managed_unit;
    WeightTable weight_table;
    bool seek_target;
    // the turn from which the task recruits, a target added within reach of an attack keeps to the units on site
    int32_t recruit_turn{0};
    int32_t put_back_turn{0};

    /* The groups of cells from which units of a type fire at the target, and whether the team builds the type where it
     * gets to one of them on its own way.
     */
    struct FireGroups {
        ResourceID unit_type;
        std::vector<int32_t> groups;
        bool is_built_beside;
    };

    // for the turn and the target's site for which they were asked first
    std::vector<FireGroups> fire_groups;
    int32_t fire_groups_turn{-1};
    Point fire_groups_site;

    static void MoveFinishedCallback(Task* task, UnitInfo* unit, char result);

    void FindVaildTypes();
    const FireGroups& GetFireGroups(ResourceID unit_type);
    bool IsWayNeeded();
    int32_t GetStanding(ResourceID unit_type) const;
    WeightTable GetCounterTable();
    bool IsEqualOrBetter(const WeightTable& table, ResourceID unit_type, ResourceID ordered_type) const;
    WeightTable GetOrderTable(ResourceID unit_type);
    void UpdateDemand();
    bool IsUnitSuitable(UnitInfo& unit);
    bool IsAttackShareLeft();
    bool GetNewUnits();
    UnitInfo* FindClosestCombatUnit(SmartList<UnitInfo>* units, UnitInfo* unit, int32_t* distance, TransporterMap* map);
    bool GiveOrdersToUnit(UnitInfo* unit);
    int32_t GetEscortsProjectedDamage(bool on_site_only) const;

public:
    TaskKillUnit(TaskAttack* task_attack, SpottedUnit* spotted_unit, uint16_t priority);
    ~TaskKillUnit();

    static int32_t GetProjectedDamage(UnitInfo* attacker, const SpottedUnit& target);

    void HoldRecruitsThisTurn();
    bool IsPutBackThisTurn() const;
    void MarkPutBack();

    bool IsUnitUsable(UnitInfo& unit);
    bool AddFinisher(UnitInfo& unit);

    /* Whether units of the type may fight the target.
     */
    bool IsTypeUsable(ResourceID unit_type);

    /* Whether the unit gets to a site from which it fires at the target on its own way, or needs none.
     */
    bool IsWayOpen(UnitInfo& unit);

    /* Lets the unit fire at an enemy, or move up to one, on its own account. A member of a group that strikes together
     * only fires at what is within its range.
     */
    bool Assault(UnitInfo& unit);

    uint16_t GetPriority() const;
    std::string WriteStatusLog() const;
    Rect* GetBounds(Rect* bounds);
    uint8_t GetType() const;
    bool IsNeeded();
    void AddUnit(UnitInfo& unit);
    void BeginTurn();
    void ChildComplete(Task* task);
    void EndTurn();
    bool Execute(UnitInfo& unit);
    void RemoveSelf();
    bool CheckReactions();
    void RemoveUnit(UnitInfo& unit);
    void EventUnitDestroyed(UnitInfo& unit);
    void EventEnemyUnitSpotted(UnitInfo& unit);
    ResourceID ChooseUnitType(ResourceID unit_type, ResourceID builder_type, const Task* child);
    std::vector<ResourceID> FindFactoryTypes(ResourceID unit_type, ResourceID builder_type, const Task* child);

    int32_t GetTotalProjectedDamage();
    bool MoveUnits();
    SpottedUnit* GetSpottedUnit() const;
    SmartList<UnitInfo>& GetUnits();
    uint16_t GetRequiredDamage() const;
    int32_t GetProjectedDamage() const;

    /* Adds the units of the task and the escorts that fight with them.
     */
    void GetUnitDamages(std::vector<UnitDamage>& damages) const;
    void GetEscorts(std::vector<UnitInfo*>& escorts) const;
};

#endif /* TASKKILLUNIT_HPP */
