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

#include "turnreach.hpp"

#include <algorithm>

#include "access.hpp"
#include "resource_manager.hpp"
#include "unitinfo.hpp"
#include "world.hpp"

const AccessMap& CostMaps::Get(UnitInfo* unit) {
    size_t index = 0;

    while (index < maps.size() && maps[index].unit_type != unit->GetUnitType()) {
        ++index;
    }

    if (index == maps.size()) {
        maps.push_back({unit->GetUnitType(), std::make_unique<AccessMap>(ResourceManager_GetActiveWorld())});
        maps.back().map->Init(unit, AccessModifier_SameClassBlocks, CAUTION_LEVEL_NONE);
    }

    return *maps[index].map;
}

TurnReach::TurnReach(UnitInfo* unit, CostMaps& cost_maps)
    : unit(unit), budget(unit->speed > 0 ? unit->speed * 4 + unit->move_fraction : 0), radius(unit->speed) {
    if (!(unit->flags & MOBILE_AIR_UNIT)) {
        FindCosts(cost_maps.Get(unit));
    }
}

int32_t TurnReach::GetLimit(const UnitInfo* unit) {
    return (unit->flags & MOBILE_AIR_UNIT) ? unit->speed : 2 * unit->speed;
}

int32_t TurnReach::GetRadius() const { return radius; }

/* What the cheapest way to each cell costs. A step costs what the cell costs that it enters, half as much again on a
 * diagonal. It needs a whole speed point to start, and it uses up the part of a point that is left, even where it needs
 * less. The cells of a cost are complete when their turn comes, as every step costs something.
 */
void TurnReach::FindCosts(const AccessMap& map) {
    const int32_t map_width = ResourceManager_MapSize.x;
    const int32_t map_height = ResourceManager_MapSize.y;
    const int32_t start = unit->grid_x * map_height + unit->grid_y;
    std::vector<std::vector<int32_t>> cells(budget + 1);
    int32_t distance = 0;

    costs.assign(map_width * map_height, INT32_MAX);
    costs[start] = 0;
    cells[0].push_back(start);

    for (int32_t cost = 0; cost <= budget; ++cost) {
        const int32_t budget_left = budget - cost;
        const int32_t fraction = cost > 0 ? budget_left % 4 : unit->move_fraction;
        const int32_t range = budget_left >= 4 ? 1 : 0;

        for (const int32_t cell : cells[cost]) {
            if (costs[cell] == cost) {
                const int32_t cell_x = cell / map_height;
                const int32_t cell_y = cell % map_height;

                distance = std::max(distance, Access_GetSquaredDistance(unit, Point(cell_x, cell_y)));

                for (int32_t x = std::max(0, cell_x - range); x <= std::min(map_width - 1, cell_x + range); ++x) {
                    for (int32_t y = std::max(0, cell_y - range); y <= std::min(map_height - 1, cell_y + range); ++y) {
                        const int32_t cell_cost = map(x, y) & 0x1F;
                        const int32_t step_cost =
                            std::max((x != cell_x && y != cell_y) ? (cell_cost * 3) / 2 : cell_cost, fraction);

                        if (cell_cost > 0 && step_cost <= budget_left && cost + step_cost < costs[x * map_height + y]) {
                            costs[x * map_height + y] = cost + step_cost;
                            cells[cost + step_cost].push_back(x * map_height + y);
                        }
                    }
                }
            }
        }
    }

    radius = 0;

    while (radius * radius < distance) {
        ++radius;
    }
}

int32_t TurnReach::GetSpeedLeft(Point site) const {
    int32_t result;

    if (unit->flags & MOBILE_AIR_UNIT) {
        result = unit->speed - (Access_GetApproximateDistance(Point(unit->grid_x, unit->grid_y), site) + 1) / 2;

    } else {
        const int32_t cost = costs[site.x * ResourceManager_MapSize.y + site.y];

        result = cost <= budget ? (budget - cost) / 4 : -1;
    }

    return result;
}

int32_t TurnReach::GetShotsLeft(Point site) const {
    UnitValues* const values = unit->GetBaseValues();
    const int32_t speed_left = GetSpeedLeft(site);
    int32_t result = 0;

    if (speed_left >= 0) {
        result = std::min<int32_t>(unit->shots, unit->ammo);

        // a unit that cannot move and fire loses its shots with its speed
        if (site != Point(unit->grid_x, unit->grid_y) && !values->GetAttribute(ATTRIB_MOVE_AND_FIRE) &&
            values->GetAttribute(ATTRIB_SPEED) > 0) {
            result = std::min(result,
                              (speed_left * values->GetAttribute(ATTRIB_ROUNDS)) / values->GetAttribute(ATTRIB_SPEED));
        }
    }

    return result;
}
