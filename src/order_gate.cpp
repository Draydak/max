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

#include "order_gate.hpp"

#include "unitinfo.hpp"

/* Whether the unit is in an order or state that takes no order of a player.
 */
static bool OrderGate_IsBusyForPlayer(const UnitInfo* unit) noexcept {
    bool result;

    if (unit->HasMoveOrder() && unit->GetOrderState() != ORDER_STATE_EXECUTING_ORDER) {
        result = true;

    } else if (unit->GetOrderState() == ORDER_STATE_DESTROY) {
        result = true;

    } else {
        switch (unit->GetOrder()) {
            case ORDER_FIRE:
            case ORDER_EXPLODE:
            case ORDER_DISABLE:
            case ORDER_AWAIT_DISABLE_UNIT:
            case ORDER_AWAIT_STEAL_UNIT:
            case ORDER_LOAD:
            case ORDER_AWAIT_SCALING: {
                result = true;
            } break;

            default: {
                result = false;
            } break;
        }
    }

    return result;
}

/* Whether the unit is in an order or state that takes no reaction fire.
 */
static bool OrderGate_IsBusyForReactionFire(const UnitInfo* unit) noexcept {
    bool result;

    if (unit->GetOrder() == ORDER_IDLE || unit->GetOrder() == ORDER_DISABLE) {
        result = true;

    } else if (unit->HasMoveOrder() && unit->GetOrderState() != ORDER_STATE_EXECUTING_ORDER) {
        result = true;

    } else if (unit->IsInSequence()) {
        result = true;

    } else {
        result = unit->GetOrderState() == ORDER_STATE_EXPLODE;
    }

    return result;
}

bool OrderGate_Admit(const UnitInfo* unit, OrderIssuer issuer, uint16_t team) noexcept {
    bool result;

    if (unit->team != team) {
        result = false;

    } else if (issuer == ORDER_ISSUER_PLAYER) {
        result = !OrderGate_IsBusyForPlayer(unit);

    } else if (issuer == ORDER_ISSUER_REACTION_FIRE) {
        result = !OrderGate_IsBusyForReactionFire(unit);

    } else {
        result = false;
    }

    return result;
}
