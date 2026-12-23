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

#ifndef DEFENSE_MANAGER_HPP
#define DEFENSE_MANAGER_HPP

#include <vector>

#include "combat_force.hpp"
#include "taskobtainunits.hpp"
#include "weighttable.hpp"

/* What an area still lacks from a manager: a share of the threats of these kinds there.
 */
struct DefenseDemand {
    const CombatForce* threats;
    uint32_t kinds;
    int32_t lack;
};

class DefenseManager {
    SmartList<UnitInfo> units;
    WeightTable weight_table;
    // the manager's requests, which know the units on order
    SmartList<TaskObtainUnits> requests;

    std::vector<ResourceID> GetOrderedTypes();
    std::vector<int32_t> GetShares(const DefenseDemand& demand, int32_t percent, uint16_t team) const;

public:
    DefenseManager();
    ~DefenseManager();

    void ClearUnitsList();
    bool HasRule(ResourceID unit_type) const;
    void AddUnit(UnitInfo* unit);
    bool RemoveUnit(UnitInfo* unit);
    SmartList<UnitInfo>& GetUnits();
    void AddRule(uint16_t team, ResourceID unit_type, int32_t weight);
    bool HasRequest(const Task* task) const;
    void MaintainDefences(Task* task);
    void EvaluateNeeds(uint16_t team, int32_t* unit_counts);

    /* Orders what the demands lack beyond the units on order, with a request of the task for units at the site. The
     * given percentage of the units that would win the fight is enough.
     */
    void PlanDefenses(std::vector<DefenseDemand>& demands, int32_t percent, Task* task, Point site,
                      int32_t* unit_counts);

    /* The mobile types that may take the place of a unit of the type on order: those that take on at least as much of
     * the largest demand that it helps with, by the weights that draw new units. Only an aircraft takes the place of
     * an aircraft. No type has a weight when the unit helps with no demand.
     */
    WeightTable GetOrderTable(ResourceID unit_type, std::vector<DefenseDemand>& demands, int32_t percent,
                              uint16_t team) const;
};

#endif /* DEFENSE_MANAGER_HPP */
