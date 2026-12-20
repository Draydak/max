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

/* Whether the order on top is a power switch that has not run yet.
 */
static bool OrderGate_IsSwitchPending(const UnitInfo* const unit) noexcept {
    return (unit->GetOrder() == ORDER_POWER_ON || unit->GetOrder() == ORDER_POWER_OFF) &&
           unit->GetOrderState() == ORDER_STATE_INIT;
}

/* Whether the order on top is the full cancel of a build list that has not run yet.
 */
static bool OrderGate_IsCancelPending(const UnitInfo* const unit) noexcept {
    return unit->GetOrder() == ORDER_CANCEL_BUILD && unit->GetOrderState() == ORDER_STATE_BUILD_CANCEL;
}

/* Whether the order on top is a move that has not set out: it waits for its path or for its first step.
 */
static bool OrderGate_IsMoveBeforeSetOut(const UnitInfo* const unit) noexcept {
    const UnitOrderStateType state = unit->GetOrderState();

    return unit->HasMoveOrder() &&
           (state == ORDER_STATE_INIT || state == ORDER_STATE_NEW_ORDER || state == ORDER_STATE_MOVE_INIT ||
            state == ORDER_STATE_MOVE_GETTING_PATH || state == ORDER_STATE_ISSUING_PATH);
}

/* Whether the sequence on top gives way to a command: a take-off, a power switch or a full cancel that has not run.
 */
static bool OrderGate_IsSequenceOpen(const UnitInfo* const unit) noexcept {
    return unit->GetOrder() == ORDER_TAKE_OFF || OrderGate_IsSwitchPending(unit) || OrderGate_IsCancelPending(unit);
}

/* Whether the player gives the unit orders: in a phase that takes a command, the order on top decides which. A held
 * unit is chosen for its holder's activation, which the holder takes.
 */
static bool OrderGate_TakesPlayerOrders(const UnitInfo* const unit) noexcept {
    bool result;

    if (unit->IsDisabled()) {
        result = false;

    } else {
        switch (OrderGate_GetPhase(unit)) {
            case ORDER_PHASE_REST:
            case ORDER_PHASE_WORK:
            case ORDER_PHASE_HELD: {
                result = true;
            } break;

            case ORDER_PHASE_SEQUENCE: {
                result = OrderGate_IsSequenceOpen(unit);
            } break;

            default: {
                result = false;
            } break;
        }
    }

    return result;
}

bool OrderGate_Admit(const UnitInfo* unit, OrderIssuer issuer, uint16_t team) noexcept {
    bool result;

    if (unit->team != team) {
        result = false;

    } else if (issuer == ORDER_ISSUER_PLAYER) {
        result = OrderGate_TakesPlayerOrders(unit);

    } else if (issuer == ORDER_ISSUER_REACTION_FIRE) {
        result = OrderGate_AdmitRequest(unit, ORDER_REQUEST_REACTION, ORDER_FIRE, ORDER_STATE_INIT);

    } else {
        result = false;
    }

    return result;
}

OrderPhase OrderGate_GetPhase(const UnitInfo* const unit) noexcept {
    const UnitOrderType order = unit->GetOrder();
    const UnitOrderStateType state = unit->GetOrderState();
    OrderPhase result;

    if (order == ORDER_EXPLODE || state == ORDER_STATE_DESTROY) {
        result = ORDER_PHASE_DYING;

    } else if (unit->IsHeldByDisable()) {
        result = ORDER_PHASE_DISABLED;

    } else {
        switch (order) {
            case ORDER_AWAIT: {
                result = ORDER_PHASE_REST;
            } break;

            case ORDER_IDLE: {
                result = ORDER_PHASE_HELD;
            } break;

            case ORDER_MOVE:
            case ORDER_MOVE_TO_UNIT:
            case ORDER_MOVE_TO_ATTACK: {
                if (state == ORDER_STATE_ELEVATE || state == ORDER_STATE_LOWER) {
                    result = ORDER_PHASE_SEQUENCE;

                } else if (state == ORDER_STATE_EXECUTING_ORDER && order != ORDER_MOVE_TO_ATTACK) {
                    // a stopped move rests, a pursuit in this state chases its enemy
                    result = ORDER_PHASE_REST;

                } else {
                    result = ORDER_PHASE_WORK;
                }
            } break;

            case ORDER_BUILD: {
                if (state == ORDER_STATE_UNIT_READY) {
                    result = ORDER_PHASE_REST;

                } else if (state == ORDER_STATE_BUILD_CANCEL || state == ORDER_STATE_BUILD_ABORT) {
                    result = ORDER_PHASE_SEQUENCE;

                } else {
                    result = ORDER_PHASE_WORK;
                }
            } break;

            case ORDER_CLEAR: {
                result = ORDER_PHASE_WORK;
            } break;

            default: {
                result = ORDER_PHASE_SEQUENCE;
            } break;
        }
    }

    return result;
}

/* Whether the order sets or clears a flag of the unit while its order on top goes on: a power switch or sentry.
 */
static bool OrderGate_IsPostureOrder(const UnitOrderType order) noexcept {
    return order == ORDER_POWER_ON || order == ORDER_POWER_OFF || order == ORDER_SENTRY;
}

/* A build in progress takes only its own stop, a factory's also a new build list and an upgrade, a site selection
 * its start; a clearing takes only its own stop. Every other work takes any command.
 */
static bool OrderGate_AdmitCommandAtWork(const UnitInfo* const unit, const UnitOrderType order,
                                         const UnitOrderStateType state) noexcept {
    const bool is_stop = order == ORDER_BUILD && state == ORDER_STATE_BUILD_CANCEL;
    bool result;

    if (OrderGate_IsPostureOrder(order)) {
        result = true;

    } else if (unit->GetOrder() == ORDER_BUILD) {
        if (unit->GetOrderState() == ORDER_STATE_SELECT_SITE) {
            result = order == ORDER_BUILD;

        } else if (unit->flags & STATIONARY) {
            result = order == ORDER_BUILD || order == ORDER_CANCEL_BUILD || order == ORDER_UPGRADE;

        } else {
            result = is_stop;
        }

    } else if (unit->GetOrder() == ORDER_CLEAR) {
        result = is_stop;

    } else {
        result = true;
    }

    return result;
}

/* A command: at rest any, but a build that holds its product takes only its activation and a posture; at work by the
 * work; in a sequence none, but a take-off gives way to the command, a power switch that has not run to a newer switch
 * and a full cancel that has not run to a new build; disabled, held or dying none.
 */
static bool OrderGate_AdmitCommand(const UnitInfo* const unit, const OrderPhase phase, const UnitOrderType order,
                                   const UnitOrderStateType state) noexcept {
    bool result;

    switch (phase) {
        case ORDER_PHASE_REST: {
            result = unit->GetOrder() != ORDER_BUILD || order == ORDER_ACTIVATE || OrderGate_IsPostureOrder(order);
        } break;

        case ORDER_PHASE_WORK: {
            result = OrderGate_AdmitCommandAtWork(unit, order, state);
        } break;

        case ORDER_PHASE_SEQUENCE: {
            result = unit->GetOrder() == ORDER_TAKE_OFF ||
                     (OrderGate_IsSwitchPending(unit) && (order == ORDER_POWER_ON || order == ORDER_POWER_OFF)) ||
                     (OrderGate_IsCancelPending(unit) && order == ORDER_BUILD && state == ORDER_STATE_INIT);
        } break;

        default: {
            result = false;
        } break;
    }

    return result;
}

/* The economy: power switches in every phase but disabled and dying, the start of a starved build at rest, and the
 * stop of a factory's build that its complex cannot feed.
 */
static bool OrderGate_AdmitEconomy(const UnitInfo* const unit, const OrderPhase phase, const UnitOrderType order,
                                   const UnitOrderStateType state) noexcept {
    bool result;

    switch (phase) {
        case ORDER_PHASE_REST: {
            result = true;
        } break;

        case ORDER_PHASE_WORK: {
            result = OrderGate_IsPostureOrder(order) ||
                     (unit->GetOrder() == ORDER_BUILD && order == ORDER_BUILD && state == ORDER_STATE_BUILD_ABORT);
        } break;

        case ORDER_PHASE_SEQUENCE:
        case ORDER_PHASE_HELD: {
            result = OrderGate_IsPostureOrder(order);
        } break;

        default: {
            result = false;
        } break;
    }

    return result;
}

bool OrderGate_AdmitRequest(const UnitInfo* const unit, const OrderRequest request, const UnitOrderType order,
                            const UnitOrderStateType state) noexcept {
    const OrderPhase phase = OrderGate_GetPhase(unit);
    bool result;

    switch (request) {
        case ORDER_REQUEST_COMMAND: {
            result = OrderGate_AdmitCommand(unit, phase, order, state);
        } break;

        case ORDER_REQUEST_REACTION: {
            // a move between two steps takes no reaction fire, a pursuit and stationary work do
            result = phase == ORDER_PHASE_REST ||
                     (phase == ORDER_PHASE_WORK &&
                      !(unit->HasMoveOrder() && unit->GetOrderState() != ORDER_STATE_EXECUTING_ORDER));
        } break;

        case ORDER_REQUEST_DEATH: {
            result = phase != ORDER_PHASE_DYING;
        } break;

        case ORDER_REQUEST_HOLD: {
            // a holder takes in a waiting unit, not a build that holds its product, and a power switch that has not run
            // waits beneath the hold
            result = (phase == ORDER_PHASE_REST && unit->GetOrder() != ORDER_BUILD) ||
                     (phase == ORDER_PHASE_SEQUENCE && OrderGate_IsSwitchPending(unit));
        } break;

        case ORDER_REQUEST_PARTNER: {
            // a hidden unit also steps aside from a move that has not set out
            result = phase == ORDER_PHASE_REST ||
                     (phase == ORDER_PHASE_WORK && order == ORDER_MOVE && OrderGate_IsMoveBeforeSetOut(unit));
        } break;

        case ORDER_REQUEST_ECONOMY: {
            result = OrderGate_AdmitEconomy(unit, phase, order, state);
        } break;

        case ORDER_REQUEST_STEP: {
            result = true;
        } break;

        default: {
            result = false;
        } break;
    }

    return result;
}
