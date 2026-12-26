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

#ifndef TURNREACH_HPP
#define TURNREACH_HPP

#include <cstdint>
#include <memory>
#include <vector>

#include "accessmap.hpp"
#include "point.hpp"
#include "resourcetable.hpp"

class UnitInfo;

/* What the cells cost the units of each type at this moment, with the units that the team sees in the way. The map of a
 * type is made when it is first asked for.
 */
class CostMaps {
    struct CostMap {
        ResourceID unit_type;
        std::unique_ptr<AccessMap> map;
    };

    std::vector<CostMap> maps;

public:
    const AccessMap& Get(UnitInfo* unit);
};

/* The cells that a unit gets to in this turn on its real way over the map, and what it has left on each of them. An
 * aircraft flies straight.
 */
class TurnReach {
    UnitInfo* unit;
    // in quarters of a speed point, as the costs of the steps
    int32_t budget;
    std::vector<int32_t> costs;
    int32_t radius;

    void FindCosts(const AccessMap& map);

public:
    TurnReach(UnitInfo* unit, CostMaps& cost_maps);

    /* The distance in cells that no way of the unit in this turn exceeds, as paved ground costs half of its speed.
     */
    static int32_t GetLimit(const UnitInfo* unit);

    /* The distance in cells of the farthest cell that the unit gets to.
     */
    int32_t GetRadius() const;

    /* The speed left on the site, below zero where the unit does not get to in this turn.
     */
    int32_t GetSpeedLeft(Point site) const;

    /* The shots that the unit can still fire from the site in this turn.
     */
    int32_t GetShotsLeft(Point site) const;
};

#endif /* TURNREACH_HPP */
