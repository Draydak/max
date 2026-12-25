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

#ifndef REACHMAP_HPP
#define REACHMAP_HPP

#include <cstdint>
#include <vector>

#include "gnw.h"
#include "point.hpp"
#include "resourcetable.hpp"

class UnitInfo;

/* The cells that a team's units of one type get to without a stop in danger, as the map was when this was made. The
 * open cells form regions, and the units reach the regions that they stand in or beside, those in danger the nearest
 * ones. Units that transports carry reach every open cell. While the team has no unit of the type on the map, every
 * region counts as reached, as the next one may come from anywhere.
 */
class ReachMap {
    uint16_t team;
    ResourceID unit_type;
    std::vector<int32_t> regions;
    std::vector<uint8_t> reached_regions;

    int32_t GetRegion(Point site) const;
    void MarkRegions(UnitInfo& unit, std::vector<uint8_t>& region_marks) const;
    void AddBuildSites();

public:
    ReachMap(uint16_t team, ResourceID unit_type);

    ResourceID GetUnitType() const;

    /* Whether one of the team's units of the type reaches the site.
     */
    bool IsReached(Point site) const;

    /* Whether the unit reaches the site from where it stands now.
     */
    bool IsReached(UnitInfo& unit, Point site) const;

    /* Clears the marks of the cells that the unit does not reach, without a unit those that none of the team's units of
     * the type reaches.
     */
    void ClearUnreachedCells(std::vector<uint8_t>& cells, UnitInfo* unit) const;
};

/* The groups of cells between which the units of a type get on their own way, whatever the danger, as the map was when
 * this was made. Units that can move are no obstacles.
 */
class WayMap {
    ResourceID unit_type;
    std::vector<int32_t> groups;

public:
    WayMap(uint16_t team, ResourceID unit_type);

    ResourceID GetUnitType() const;

    /* The groups of the cells within the range of the site.
     */
    std::vector<int32_t> GetGroups(Point site, int32_t range) const;

    /* Whether a unit that stands within the bounds, or leaves a building there, gets to one of the groups.
     */
    bool IsBeside(const Rect& bounds, const std::vector<int32_t>& site_groups) const;
};

/* Numbers the groups of touching marked cells from 0, -1 for the other cells, and returns how many there are.
 */
int32_t ReachMap_FindGroups(const std::vector<uint8_t>& cells, std::vector<int32_t>& groups);

#endif /* REACHMAP_HPP */
