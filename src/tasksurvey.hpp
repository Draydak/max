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

#ifndef TASKSURVEY_HPP
#define TASKSURVEY_HPP

#include <vector>

#include "taskabstractsearch.hpp"

class TaskSurvey : public TaskAbstractSearch {
    /* The side of the blocks that surveyors claim, so that no two head for the same block.
     */
    static constexpr int32_t ClaimBlockSize{8};

    /* The building manager plans mining stations up to this many cells from the team's buildings, so only these cells
     * are surveyed.
     */
    static constexpr int32_t MiningReach{10};

    /* No cell nearer than this many cells to the front, the team's kill zones and the enemy bases it knows, is
     * surveyed.
     */
    static constexpr int32_t FrontRange{8};

    /* The turns for which no surveyor heads for a block after a move to it was blocked.
     */
    static constexpr int32_t SkipTurns{10};

    /* The block a surveyor heads for, (-1,-1) when its last search found no cell to survey.
     */
    struct Claim {
        uint32_t unit_id;
        Point block;
    };

    /* A block that a surveyor's move was blocked on the way to, and the turn of the move.
     */
    struct SkippedBlock {
        Point block;
        int32_t turn;
    };

    /* What a search for cells to survey reads: the cells within the mining reach of the team's buildings, the middle
     * cells of its kill zones and the damage the known enemies can do to a surveyor.
     */
    struct SiteMap {
        std::vector<uint8_t> reach;
        std::vector<Point> zones;
        int16_t** damage_potential_map;
    };

    std::vector<Claim> claims;
    std::vector<SkippedBlock> skipped_blocks;
    int32_t survey_sites{0};
    int32_t survey_sites_turn{-1};

    static void MoveFinishedCallback(Task* task, UnitInfo* unit, char result);
    static Point GetBlock(Point site);
    static bool IsSkipOver(const SkippedBlock& skipped);
    static bool IsMiningSurface(Point site);
    Claim* FindClaim(UnitInfo& unit);
    bool IsClaimed(UnitInfo& unit, Point site);
    void ClaimBlock(UnitInfo& unit, Point block);
    void BlockClaim(UnitInfo& unit);
    bool IsSkipped(Point block) const;
    UnitInfo* FindSurveyor();
    void InitSiteMap(SiteMap& site_map, int16_t** damage_potential_map);
    bool IsSurveySite(const SiteMap& site_map, Point site, int32_t& front_distance);
    int32_t CountSurveySites();
    bool FindSurveySite(UnitInfo& unit, Point& site);

public:
    TaskSurvey(uint16_t team, Point point);
    ~TaskSurvey();

    uint16_t GetPriority() const;
    std::string WriteStatusLog() const;
    uint8_t GetType() const;
    bool IsUnitTransferable(UnitInfo& unit);
    bool IsUnitUsable(UnitInfo& unit);
    bool Execute(UnitInfo& unit);
    void RemoveSelf();
    void RemoveUnit(UnitInfo& unit);
    bool IsUnitWanted();
    bool IsVisited(UnitInfo& unit, Point point);
    void ObtainUnit();
};

#endif /* TASKSURVEY_HPP */
