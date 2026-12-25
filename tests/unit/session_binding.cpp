// SPDX-License-Identifier: GPL-3.0-only
#define BT_UNIT_TEST
#include "protocol/Hello.h"
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <unordered_set>

int main() {
    auto first = bt::boundSessionId(7, 11);
    assert(first != 0);
    assert(bt::boundSessionId(7, 11) == first);
    std::unordered_set<std::uint32_t> used{first};
    auto second = bt::allocateSessionId(7, 11, [&](std::uint32_t value) { return used.count(value) != 0; });
    assert(second != 0 && second != first);
    used.insert(second);
    auto third = bt::allocateSessionId(7, 11, [&](std::uint32_t value) { return used.count(value) != 0; });
    assert(third != 0 && third != first && third != second);
    assert(bt::allocateSessionId(7, 11, [](std::uint32_t) { return false; }) == first);

    static_assert(bt::hello_protocol::Generation == 3);
    std::array<unsigned char, bt::hello_protocol::WireSize> greeting{'B', 'T', 3, 0};
    assert(bt::hello_protocol::valid(greeting, bt::hello_protocol::Greeting));
    assert(!bt::hello_protocol::valid(greeting, bt::hello_protocol::Ack));
    auto oldGeneration = greeting;
    oldGeneration[2] = 2;
    assert(!bt::hello_protocol::valid(oldGeneration, bt::hello_protocol::Greeting));
    std::puts("PASS: bound session allocation and Hello generation validation");
    return 0;
}
