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

#ifndef KILLZONEMAP_HPP
#define KILLZONEMAP_HPP

#include <cstdint>
#include <vector>

#include "enums.hpp"
#include "point.hpp"

/* Where a team saw units of every team lost in combat, in materials by the lost unit's team and domain, per block of
 * cells. The losses decay each turn. Not saved: after a load the map starts empty.
 */
class KillZoneMap {
    static constexpr int32_t BlockSize{4};
    static constexpr int32_t DomainCount{3};
    static constexpr int32_t TeamCount{PLAYER_TEAM_MAX};
    static constexpr int32_t DecayDivisor{8};

    int32_t blocks_x{0};
    int32_t blocks_y{0};
    int32_t decay_turn{-1};
    std::vector<int32_t> losses;
    std::vector<int32_t> totals;
    std::vector<int32_t> loss_turns;

    int32_t GetBlock(Point site) const;
    bool IsKillZoneBlock(int32_t block_x, int32_t block_y) const;

public:
    /* A block where this many materials are lost is a kill zone.
     */
    static constexpr int32_t ZoneLoss{8};

    void Reset();

    /* Notes a loss of the team's unit of the domain, MOBILE_LAND_UNIT, MOBILE_SEA_UNIT or MOBILE_AIR_UNIT.
     */
    void AddLoss(Point site, uint16_t team, uint32_t domain, int32_t value, int32_t turn);

    /* Takes an eighth of every loss away, once per turn.
     */
    void Decay(int32_t turn);

    /* The losses of the domains in the blocks within the range of the site, without the excluded team's.
     */
    int32_t GetLoss(Point site, int32_t range, uint32_t domains, uint16_t excluded_team) const;

    /* The losses of every team in the domains in the blocks within the range of the site.
     */
    int32_t GetLoss(Point site, int32_t range, uint32_t domains) const;

    /* The losses of every team and domain in the blocks within the range of the site.
     */
    int32_t GetLoss(Point site, int32_t range) const;

    bool IsKillZone(Point site) const;

    /* The middle cells of the kill zones.
     */
    std::vector<Point> GetZones() const;

    /* The turn of the newest loss in the kill zones next to the site's block, -1 when the site is in a kill zone or
     * not next to one.
     */
    int32_t GetEdgeTurn(Point site) const;
};

#endif /* KILLZONEMAP_HPP */
