// SPDX-License-Identifier: GPL-3.0-only
// Contract-only test: Packets.h must stay lightweight (no engine headers) and
// expose the exact public signatures agreed with the observer layer.
#include "../../src-runtime/visibility/Packets.h"
#include <cstdint>
#include <cstdio>
#include <type_traits>

class Player;
class Actor;

static_assert(std::is_same_v<decltype(&bt::visibility::packets::enable), bool (*)()>);
static_assert(std::is_same_v<decltype(&bt::visibility::packets::disable), void (*)()>);
static_assert(std::is_same_v<decltype(&bt::visibility::packets::clear), void (*)()>);
static_assert(std::is_same_v<decltype(&bt::visibility::packets::setFlightHidden), void (*)(Player&, Actor&, bool)>);
static_assert(std::is_same_v<decltype(&bt::visibility::packets::forget), void (*)(std::int64_t)>);

int main() {
    std::puts("PASS: packet visibility public header contract");
    return 0;
}
