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

#ifndef TASKSTEALTHOPERATION_HPP
#define TASKSTEALTHOPERATION_HPP

#include <vector>

#include "spottedunit.hpp"
#include "task.hpp"

enum : uint8_t {
    STEALTH_OPERATION_RECON,
    STEALTH_OPERATION_CAPTURE,
    STEALTH_OPERATION_SABOTAGE,
    STEALTH_OPERATION_STRIKE,
    STEALTH_OPERATION_STANDBY,
};

/* The supplies of a complex that a part of it cut off from the rest lacks.
 */
enum : uint8_t {
    STEALTH_LACK_POWER = 0x01,
    STEALTH_LACK_WORKERS = 0x02,
    STEALTH_LACK_RAW = 0x04,
    STEALTH_LACK_FUEL = 0x08,
    STEALTH_LACK_GOLD = 0x10,
};

/* An operation of the stealth manager: an infiltrator or a submarine that watches a post unseen, an infiltrator that
 * is called in to capture an alien derelict, an infiltrator that disables or steals one target, submarines that strike
 * one target on water in a single volley and scatter, or a personnel carrier that waits unseen for its passengers and
 * takes those aboard to their destinations.
 */
class TaskStealthOperation : public Task {
    /* A submarine of the volley, its ammunition when the volley began, the shots it fires and the cell it fires from.
     */
    struct Striker {
        SmartPointer<UnitInfo> unit;
        int32_t ammo;
        int32_t shots;
        Point site;
        bool has_moved;
    };

    uint8_t operation;
    SmartPointer<SpottedUnit> target;
    SmartList<UnitInfo> units;
    int16_t unit_requests{0};
    // a square next to the target that is being cleared for the infiltrator
    SmartPointer<Zone> zone;
    // the cell that a reconnaissance or standby unit holds this turn
    Point post{-1, -1};
    int32_t planned_turn{-1};
    int32_t volley_turn{-1};
    // the turns in a row in which a capture or a sabotage made no progress, or a strike's target was out of its rule
    int16_t blocked_turns{0};
    bool is_stalled{false};
    bool is_target_destroyed{false};
    std::vector<Striker> strikers;
    // the units whose moves failed this turn
    SmartList<UnitInfo> blocked_units;

    static void MoveFinishedCallback(Task* task, UnitInfo* unit, char result);

    /* The speed that a unit of the values with the speed and shots has left after it walks the steps and fires the
     * count of shots; -1 when it cannot fire them there.
     */
    static int32_t GetSpeedAfterShots(UnitValues* values, int32_t speed, int32_t shots, int32_t steps, int32_t count);

    /* The least speed that a unit of the values keeps after its shot to move away: half of what a shot from a
     * standstill leaves it.
     */
    static int32_t GetEscapeSpeed(UnitValues* values);

    /* The most steps that a unit of the values walks at the start of its turn to fire once and still keep its escape
     * speed; -1 when it cannot.
     */
    static int32_t GetApproachSteps(UnitValues* values);

    /* The most shots that a unit of the values with the speed and shots fires after it walks the steps and still keeps
     * its escape speed; zero when it cannot fire one.
     */
    static int32_t GetVolleyShots(UnitValues* values, int32_t speed, int32_t shots, int32_t steps);

    /* The distance from the target within which a unit of the values starts a volley, and the distance within which
     * the submarines of a strike gather first, a turn of its speed farther out.
     */
    static int32_t GetVolleyRadius(UnitValues* values);
    static int32_t GetGatherRadius(UnitValues* values);

    /* Whether the team still keeps the record of the target and the target is not the team's own.
     */
    bool IsTargetKept() const;

    /* Whether the operation has run its course: its unit is gone, or its target is lost or no longer worth it.
     */
    bool IsOver();

    /* The number of units that the operation recruits.
     */
    int32_t GetWantedUnitCount() const;

    /* Plans the turn once: the post of the unit, or the volley of a strike.
     */
    void PlanTurn();

    void RequestUnits();
    bool MoveTo(UnitInfo& unit, Point site, uint16_t minimum_distance, uint8_t caution_level);

    /* Whether the unit waits on the site unseen and out of fire at the caution level.
     */
    bool IsHidingSite(UnitInfo& unit, Point site, uint8_t caution_level);

    /* The cell within the radius of the center that the unit can stand on and reaches, out of fire at the caution
     * level and claimed by no other move of the team, nearest to the center. A cell that the team thinks no enemy sees
     * comes first, then a cell where the unit is under water. A step limit of zero or more keeps to the cells that the
     * unit reaches with that many speed points this turn. False when there is none.
     */
    bool FindSite(UnitInfo& unit, Point center, int32_t radius, int32_t step_limit, uint8_t caution_level, Point* site);

    /* Moves the unit to a cell out of enemy sight within its speed, or away from danger; false when it stays.
     */
    bool Hide(UnitInfo& unit);

    /* The cell of the unit's post: near a lost contact while the team searches, at the edge of a kill zone, near the
     * nearest enemy base, otherwise at the nearest cell not searched. A personnel carrier waits near the team's
     * nearest infiltrator, otherwise near the team's nearest base.
     */
    bool FindPost(UnitInfo& unit, Point* site);

    /* Has the stealth manager start a sabotage of the infiltrator; false when it starts none.
     */
    bool StartSabotage(UnitInfo& unit);

    bool ExecutePost(UnitInfo& unit);

    /* Takes the passenger of the carrier whose destination is nearest there and sets it down; false when no passenger
     * has a destination yet.
     */
    bool Deliver(UnitInfo& unit);

    bool ExecuteSabotage(UnitInfo& unit);

    /* Has a square next to the target cleared that a unit of the team awaiting orders takes and nothing else blocks.
     * Other infiltrators are left alone, they may be after targets of their own.
     */
    void ClearSiteToSabotage(UnitInfo& unit);

    bool ExecuteStrike(UnitInfo& unit);
    Striker* FindStriker(UnitInfo& unit);

    /* Plans the volley when the submarines that fire this turn and still move away afterwards destroy the target; true
     * when the volley is on.
     */
    bool PlanVolley();

    /* The cell within range of the target that the unit reaches with the fewest steps, fires from and still keeps its
     * escape speed, other than the claimed sites, and the shots that it fires there.
     */
    bool FindFiringSite(UnitInfo& unit, const std::vector<Point>& claimed_sites, Point* site, int32_t* shots);

    /* Whether every submarine that the strike wants has joined and lies within its gathering radius of the target,
     * while the target is one to strike.
     */
    bool IsGathered();

    /* Moves the unit to its gathering radius of the target until the submarines have gathered, then near the target,
     * unseen and out of reaction fire, where a volley can start next turn.
     */
    bool Stage(UnitInfo& unit);

public:
    /* The buildings that the loss of a connector cuts off from a supply that they need and that only the rest of the
     * complex makes, their build turns and the supplies that they lack.
     */
    struct Cut {
        int32_t buildings{0};
        int32_t turns{0};
        uint8_t lacks{0};
    };

    TaskStealthOperation(Task* manager, uint8_t operation, SpottedUnit* target);
    ~TaskStealthOperation();

    /* Whether the unit fires only in the volley of a strike, whatever task it serves, as a shot gives it away: a
     * submarine or a personnel carrier. Infiltrators act on their own.
     */
    static bool HoldsFire(UnitInfo* unit);

    /* The shots that each submarine of the team fires in a volley: those that it fires after its whole approach and
     * still keeps its escape speed, at least one.
     */
    static int32_t GetStrikerShots(uint16_t team);

    /* The submarines of the team whose shots destroy the target in one volley, zero when submarines cannot fire at
     * the target.
     */
    static int32_t GetVolleySize(uint16_t team, const SpottedUnit& target);

    /* The submarines that a strike of the team against the target takes: those of its volley and a quarter more as
     * spares, rounded up, so that one that cannot reach its cell or is found on its way leaves no target alive. Zero
     * when submarines cannot fire at the target or its volley takes more than a few.
     */
    static int32_t GetStrikeSize(uint16_t team, const SpottedUnit& target);

    /* Whether submarines of the team strike the target: an enemy ship, or a building on water, that few submarines
     * destroy in one volley and that no other enemy able to fight or detect submarines can reach after the volley. A
     * connector counts only where its loss cuts buildings off from a supply. A unit that also moves on land leaves the
     * water before the volley.
     */
    static bool IsStrikeTarget(uint16_t team, const SpottedUnit& target);

    /* What the loss of the connector cuts off, as far as the records of the team show its complex.
     */
    static Cut GetConnectorCut(uint16_t team, const SpottedUnit& connector);

    uint8_t GetOperation() const;
    SpottedUnit* GetTarget() const;
    SmartList<UnitInfo>& GetUnits();

    /* Whether the capture or the sabotage gives up as its unit found no way to the target, or no safe cell next to it,
     * in two turns in a row, or the strike as its target was out of the strike rule in two turns in a row.
     */
    bool IsBlocked() const;

    bool IsUnitTransferable(UnitInfo& unit);
    int32_t GetCautionLevel(UnitInfo& unit);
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
    void RemoveUnit(UnitInfo& unit);
    void EventUnitDestroyed(UnitInfo& unit);
    void EventUnitUnloaded(UnitInfo& unit1, UnitInfo& unit2);
    void EventZoneCleared(Zone* zone, bool status);
};

#endif /* TASKSTEALTHOPERATION_HPP */
