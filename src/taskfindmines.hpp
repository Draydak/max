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

#ifndef TASKFINDMINES_HPP
#define TASKFINDMINES_HPP

#include <vector>

#include "taskabstractsearch.hpp"

class TaskFindMines : public TaskAbstractSearch {
    /* A blast site that the launcher found no way to, and the turn of the failed move.
     */
    struct SkippedSite {
        Point site;
        int32_t turn;
    };

    int32_t search_sites{0};
    int32_t search_sites_turn{-1};
    // a unit whose blasts clear suspected mine cells
    SmartPointer<UnitInfo> launcher;
    // the site that the launcher moves to fire at
    Point blast_site{-1, -1};
    std::vector<SkippedSite> skipped_sites;

    UnitInfo* FindSurveyor();
    bool IsSearchSite(Point site);
    int32_t CountSearchSites();

    static void MoveFinishedCallback(Task* task, UnitInfo* unit, char result);

    /* Whether a blast of the radius at the center hits no unit of the team and no alien unit.
     */
    bool IsBlastSafe(Point center, int32_t radius);

    /* Whether a blast of the unit at the center destroys a mine of the team's values in the cell.
     */
    bool IsMineCleared(UnitInfo& unit, Point center, Point cell);

    /* Whether the launcher skips the site, as its move there failed within the last turns.
     */
    bool IsSkipped(Point site) const;

    /* The suspected mine cell nearest to the unit that its blast clears and may hit, and that it fires at from where it
     * stands or from a cell that it reaches; false when there is none.
     */
    bool FindBlastSite(UnitInfo& unit, Point* site);

    /* Skips the blast site that the launcher found no way to for some turns and releases the launcher.
     */
    void SkipBlastSite();

    /* Takes the unit with an area attack nearest to the task's point that the task may recruit, while its blasts have
     * suspected mine cells to clear.
     */
    void RecruitLauncher();

    void ReleaseLauncher();
    bool ExecuteLauncher(UnitInfo& unit);

    /* Fires the unit at the cell and marks the suspected mine cells of the blast clear where it destroys a mine.
     */
    void Blast(UnitInfo& unit, Point site);

public:
    TaskFindMines(uint16_t team, Point point);
    ~TaskFindMines();

    std::string WriteStatusLog() const;
    uint8_t GetType() const;
    void AddUnit(UnitInfo& unit);
    void BeginTurn();
    void EndTurn();
    bool Execute(UnitInfo& unit);
    void RemoveSelf();
    void RemoveUnit(UnitInfo& unit);
    void OnUnitReleased(UnitInfo& unit);
    bool IsUnitWanted();
    bool IsVisited(UnitInfo& unit, Point point);
    void ObtainUnit();
};

#endif /* TASKFINDMINES_HPP */
