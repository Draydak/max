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

#ifndef TASKOBTAINUNITS_HPP
#define TASKOBTAINUNITS_HPP

#include "task.hpp"

class TaskCreateUnit;

class TaskObtainUnits : public Task {
    SmartObjectArray<ResourceID> units;
    Point point;
    bool init;
    bool reinit;

    TaskCreateUnit* GetOrder() const;
    UnitInfo* FindServingUnit(ResourceID unit_type);
    void RequestBuilding(ResourceID unit_type);
    int32_t CountOrderedUnits(ResourceID unit_type);
    void RequestUnits(ResourceID unit_type, uint16_t team, int32_t requested_amount, Point site);

public:
    TaskObtainUnits(Task* task, Point point);
    ~TaskObtainUnits();

    /* Whether a request of the team at the priority takes the unit: a unit of the team ready for orders without a
     * task, or, unless only such units count, one whose task ranks below the request and gives it up.
     */
    static bool IsCandidate(UnitInfo* unit, uint16_t team, uint16_t priority, bool mode, Task* taker = nullptr);

    uint32_t CountInstancesOfUnitType(ResourceID unit_type);

    /* The types of the units that the request still waits for.
     */
    std::vector<ResourceID> GetUnitTypes() const;
    UnitInfo* FindUnit(ResourceID unit_type, bool mode);
    Point GetSite() const;

    /* The type in the list that the unit serves, INVALID_ID for none: its own type, and for the factory of an order any
     * type that can start the order.
     */
    ResourceID GetServedType(const UnitInfo& unit);

    /* Whether the requester takes the unit now: an order takes a factory only when it can start its build there, and a
     * builder that gets to its site. A strike takes a submarine that gets to its target, and its orders a shipyard from
     * which one gets there. The defense reserve takes a unit that one of its areas needs, and a task against an enemy
     * unit one that it can send there, with ammunition for a salvo. An attack takes a spotter that sees far enough.
     */
    bool IsUnitTaken(UnitInfo& unit);

    uint16_t GetPriority() const;
    std::string WriteStatusLog() const;
    uint8_t GetType() const;
    bool IsNeeded();
    void AddUnit(UnitInfo& unit);
    void Init();
    void BeginTurn();
    void EndTurn();
    bool IsEndTurnNeeded();
    void RemoveSelf();
    ResourceID ChooseUnitType(ResourceID unit_type, ResourceID builder_type, const Task* child);
    std::vector<ResourceID> FindFactoryTypes(ResourceID unit_type, ResourceID builder_type, const Task* child);

    void AddUnit(ResourceID unit_type);

    /* Takes a unit of the type from the list, as the order for it leaves without a build. A request that then waits for
     * nothing more tells its requester at its turn end.
     */
    void DropUnitType(ResourceID unit_type);
};

#endif /* TASKOBTAINUNITS_HPP */
