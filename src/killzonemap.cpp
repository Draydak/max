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

#include "killzonemap.hpp"

#include <algorithm>

#include "resource_manager.hpp"

static constexpr uint32_t KillZoneMap_DomainFlags[] = {MOBILE_LAND_UNIT, MOBILE_SEA_UNIT, MOBILE_AIR_UNIT};

void KillZoneMap::Reset() {
    blocks_x = 0;
    blocks_y = 0;
    decay_turn = -1;
    losses.clear();
    totals.clear();
    loss_turns.clear();
}

int32_t KillZoneMap::GetBlock(Point site) const { return (site.x / BlockSize) * blocks_y + site.y / BlockSize; }

bool KillZoneMap::IsKillZoneBlock(int32_t block_x, int32_t block_y) const {
    return block_x >= 0 && block_x < blocks_x && block_y >= 0 && block_y < blocks_y &&
           totals[block_x * blocks_y + block_y] >= ZoneLoss;
}

void KillZoneMap::AddLoss(Point site, uint16_t team, uint32_t domain, int32_t value, int32_t turn) {
    if (totals.empty()) {
        blocks_x = (ResourceManager_MapSize.x + BlockSize - 1) / BlockSize;
        blocks_y = (ResourceManager_MapSize.y + BlockSize - 1) / BlockSize;

        losses.assign(blocks_x * blocks_y * TeamCount * DomainCount, 0);
        totals.assign(blocks_x * blocks_y, 0);
        loss_turns.assign(blocks_x * blocks_y, -1);
    }

    for (int32_t index = 0; index < DomainCount; ++index) {
        if (domain == KillZoneMap_DomainFlags[index] && team < TeamCount && value > 0) {
            const int32_t block = GetBlock(site);

            losses[(block * TeamCount + team) * DomainCount + index] += value;
            totals[block] += value;
            loss_turns[block] = turn;
        }
    }
}

void KillZoneMap::Decay(int32_t turn) {
    if (decay_turn != turn) {
        decay_turn = turn;

        for (size_t block = 0; block < totals.size(); ++block) {
            if (totals[block] > 0) {
                int32_t total = 0;

                for (int32_t index = 0; index < TeamCount * DomainCount; ++index) {
                    int32_t& loss = losses[block * TeamCount * DomainCount + index];

                    loss -= (loss + DecayDivisor - 1) / DecayDivisor;
                    total += loss;
                }

                totals[block] = total;
            }
        }
    }
}

int32_t KillZoneMap::GetLoss(Point site, int32_t range, uint32_t domains, uint16_t excluded_team) const {
    int32_t result = 0;

    if (!totals.empty()) {
        const int32_t first_x = std::max(0, site.x - range) / BlockSize;
        const int32_t first_y = std::max(0, site.y - range) / BlockSize;
        const int32_t last_x = std::min(blocks_x - 1, (site.x + range) / BlockSize);
        const int32_t last_y = std::min(blocks_y - 1, (site.y + range) / BlockSize);

        for (int32_t block_x = first_x; block_x <= last_x; ++block_x) {
            for (int32_t block_y = first_y; block_y <= last_y; ++block_y) {
                const int32_t block = block_x * blocks_y + block_y;

                if (totals[block] > 0) {
                    for (int32_t team = 0; team < TeamCount; ++team) {
                        if (team != excluded_team) {
                            for (int32_t index = 0; index < DomainCount; ++index) {
                                if (domains & KillZoneMap_DomainFlags[index]) {
                                    result += losses[(block * TeamCount + team) * DomainCount + index];
                                }
                            }
                        }
                    }
                }
            }
        }
    }

    return result;
}

int32_t KillZoneMap::GetLoss(Point site, int32_t range, uint32_t domains) const {
    return GetLoss(site, range, domains, TeamCount);
}

int32_t KillZoneMap::GetLoss(Point site, int32_t range) const {
    int32_t result = 0;

    if (!totals.empty()) {
        const int32_t first_x = std::max(0, site.x - range) / BlockSize;
        const int32_t first_y = std::max(0, site.y - range) / BlockSize;
        const int32_t last_x = std::min(blocks_x - 1, (site.x + range) / BlockSize);
        const int32_t last_y = std::min(blocks_y - 1, (site.y + range) / BlockSize);

        for (int32_t block_x = first_x; block_x <= last_x; ++block_x) {
            for (int32_t block_y = first_y; block_y <= last_y; ++block_y) {
                result += totals[block_x * blocks_y + block_y];
            }
        }
    }

    return result;
}

bool KillZoneMap::IsKillZone(Point site) const {
    return !totals.empty() && IsKillZoneBlock(site.x / BlockSize, site.y / BlockSize);
}

std::vector<Point> KillZoneMap::GetZones() const {
    std::vector<Point> zones;

    for (int32_t block_x = 0; block_x < blocks_x; ++block_x) {
        for (int32_t block_y = 0; block_y < blocks_y; ++block_y) {
            if (IsKillZoneBlock(block_x, block_y)) {
                zones.push_back(Point(std::min(block_x * BlockSize + BlockSize / 2, ResourceManager_MapSize.x - 1),
                                      std::min(block_y * BlockSize + BlockSize / 2, ResourceManager_MapSize.y - 1)));
            }
        }
    }

    return zones;
}

int32_t KillZoneMap::GetEdgeTurn(Point site) const {
    const int32_t block_x = site.x / BlockSize;
    const int32_t block_y = site.y / BlockSize;
    int32_t result = -1;

    if (!totals.empty() && !IsKillZoneBlock(block_x, block_y)) {
        for (int32_t x = block_x - 1; x <= block_x + 1; ++x) {
            for (int32_t y = block_y - 1; y <= block_y + 1; ++y) {
                if (IsKillZoneBlock(x, y)) {
                    result = std::max(result, loss_turns[x * blocks_y + y]);
                }
            }
        }
    }

    return result;
}
