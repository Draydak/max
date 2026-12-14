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

#ifndef ORDER_GATE_HPP
#define ORDER_GATE_HPP

/* The order system's admission of orders. It reads only simulation state, so every machine answers alike.
 */

#include <cstdint>

class UnitInfo;

/* The issuers of orders that the order gate tells apart.
 */
enum OrderIssuer : uint8_t {
    ORDER_ISSUER_PLAYER,
    ORDER_ISSUER_REACTION_FIRE,
};

/* Whether the unit takes an order of the issuer, who acts for the team.
 */
[[nodiscard]] bool OrderGate_Admit(const UnitInfo* unit, OrderIssuer issuer, uint16_t team) noexcept;

#endif /* ORDER_GATE_HPP */
