// SPDX-License-Identifier: GPL-3.0-only
#include "state/Fire.h"
#include "state/FirePrefs.h"
#include <cassert>
#include <cstdio>
using namespace bt;
using namespace bt::firezone;
static bool has(std::vector<Cell> const& a, Pos p, int f = 1) {
    return std::any_of(a.begin(), a.end(), [&](Cell c) { return c.pos() == p && c.face == f; });
}
int main() {
    Rules r;
    auto flat = [](Pos p) { return p.y < 0 ? 16 : 0; };
    auto plain = spread(r, 1, flat);
    assert(plain.size() == 49);
    assert(has(plain, {0, 0, 0}));
    auto dry = spread(r, 1, [](Pos p) { return p.x == 1 ? -1 : p.y < 0 ? 16 : 0; });
    assert(!has(dry, {2, 0, 0}));
    auto slab = spread(r, 1, [](Pos p) { return p.y < 0 ? 16 : p.y == 0 && p.x == 0 ? 8 : 0; });
    assert(slab.front().height == 8 && has(slab, {1, 0, 0}));
    for (int height : {6, 10, 20}) {
        auto top =
            spread(r, 1, [&](Pos p) { return p.y < -height || (p.x == 0 && p.z == 0 && p.y < 0) ? 16 : 0; });
        assert(has(top, {0, 0, 0}) && has(top, {0, -1, 1}, 3));
        assert(has(top, {0, -height, 1}) == (height <= 8));
        auto side =
            spread(r, 2, [&](Pos p) { return p.y < -height || (p.x == 0 && p.z == 1 && p.y <= 1) ? 16 : 0; });
        assert(has(side, {0, 0, 0}, 2) && has(side, {0, 2, 1}));
        for (auto c : side)
            assert(c.valid() && c.y >= -8 && c.y <= 2);
    }
    auto wall = [](Pos p) { return p.z == 1 || p.y < -4 ? 16 : 0; };
    auto side = spread(r, 2, wall);
    assert(has(side, {0, 0, 0}, 2) && has(side, {0, -4, 0}));
    for (auto c : side)
        assert(c.z < 1);
    auto roof = spread(r, 0, [](Pos p) { return p.y == 1 || p.y == -4 ? 16 : 0; });
    assert(has(roof, {0, 0, 0}, 0) && has(roof, {0, -3, 0}));
    assert(!roof.front().active(16));
    for (auto c : roof)
        assert(c.y <= 0 && c.y >= -3);
    r[rule::drip] = 0;
    auto noDrip = spread(r, 1, [](Pos p) { return p.y < -5 || (p.y == -1 && !p.x && !p.z) ? 16 : 0; });
    assert(noDrip.size() == 1);
    r[rule::wallFire] = 0;
    assert(spread(r, 2, wall).empty());
    r = {};
    r[rule::burnRadius] = 8;
    r[rule::flowDown] = 16;
    auto max = spread(r, 1, [](Pos p) { return p.y < -16 || (p.y == -1 && p.x % 2 == 0) ? 16 : 0; });
    assert(max.size() <= capacity);
    for (auto c : max)
        assert(c.valid());
    assert(visual::brightness(visual::defaults) == 15 && visual::quality(visual::defaults) == 2);
    std::puts("PASS: floor, water barrier, slab, pillars 6/10/20, upper lip, sealed wall, ceiling, drip switches, "
              "budget");
}
