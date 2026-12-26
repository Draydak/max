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

#ifndef COMBAT_FORCE_HPP
#define COMBAT_FORCE_HPP

#include <cstdint>
#include <string>
#include <vector>

#include "resourcetable.hpp"
#include "smartpointer.hpp"
#include "unitvalues.hpp"

/* Units by type and values, and how many of them are left that no one takes on. What a unit takes on follows from what
 * both sides do in a fight: their shots, damage after armor, hits and range. What the units cost does not count.
 */
class CombatForce {
    struct Group {
        ResourceID unit_type;
        SmartPointer<UnitValues> values;
        uint32_t kind;
        int32_t count;
        int32_t left;
    };

    /* The scale of the turns.
     */
    static constexpr int32_t OneTurn{1000};

    /* One unit takes on at most what it destroys in this many turns.
     */
    static constexpr int32_t MaxTurns{4};

    std::vector<Group> groups;

    static int32_t GetKillTurns(ResourceID attacker_type, UnitValues* attacker, ResourceID target_type,
                                UnitValues* target);
    int64_t GetNeed(ResourceID unit_type, UnitValues* values, uint32_t kinds, int32_t percent, int64_t& reached) const;

public:
    /* The scale of the counts.
     */
    static constexpr int32_t OneUnit{1000};

    /* The scale of the shares.
     */
    static constexpr int32_t FullShare{1000000};

    static constexpr uint32_t AllKinds{UINT32_MAX};

    void Clear();

    /* The kind is one of the flags by which the owner of the force asks for its units.
     */
    void Add(ResourceID unit_type, UnitValues* values, uint32_t kind);

    int32_t GetCount(uint32_t kinds) const;
    int32_t GetLeft(uint32_t kinds) const;

    /* The share of the units left that one unit takes on, where the given percentage of the units that would win the
     * fight is enough.
     */
    int32_t GetShare(ResourceID unit_type, UnitValues* values, uint32_t kinds, int32_t percent) const;

    /* The shares of all units of the other force together.
     */
    int64_t GetShare(const CombatForce& units, uint32_t kinds, int32_t percent) const;

    /* Takes the shares of the other force off the units left. Those of its units that can fight the fewest go first.
     */
    void TakeOn(const CombatForce& units, uint32_t kinds, int32_t percent);

#if !defined(NDEBUG)
    std::string GetCensus() const;
#endif /* !defined(NDEBUG) */
};

#endif /* COMBAT_FORCE_HPP */
