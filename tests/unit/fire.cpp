// SPDX-License-Identifier: GPL-3.0-only
#include "state/Fire.h"
#include "state/FirePrefs.h"
#include <cassert>
#include <cstdio>
#include <set>
using namespace bt;
using namespace bt::firezone;
static bool has(std::vector<Cell> const& a, Pos p, int f = 1) {
    return std::any_of(a.begin(), a.end(), [&](Cell c) { return c.pos() == p && c.face == f; });
}
static size_t count(std::vector<Cell> const& a, int face) {
    return std::count_if(a.begin(), a.end(), [&](Cell c) { return c.face == face; });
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
    const unsigned roofTicks = r.ticks(rule::ceilingLife);
    assert(has(roof, {0, 0, 0}, 0) && has(roof, {0, -3, 0}));
    assert(roof.front().active(16, roofTicks));
    assert(!roof.front().active(roofTicks, roofTicks));
    for (auto c : roof)
        assert(c.y <= 0 && c.y >= -3);
    r[rule::drip] = 0;
    auto noDrip = spread(r, 1, [](Pos p) { return p.y < -5 || (p.y == -1 && !p.x && !p.z) ? 16 : 0; });
    assert(noDrip.size() == 1);
    r[rule::wallFire] = 0;
    assert(spread(r, 2, wall).empty());

    Rules c;
    c[rule::ceilingFire] = 1;
    c[rule::ceilingRadius] = 2;
    c[rule::ceilingLife] = 4;
    c[rule::ceilingLight] = 1;
    c[rule::wallFire] = 1;
    c[rule::drip] = 1;
    c[rule::flowDown] = 8;
    c[rule::water] = 1;
    auto flatCeiling = [](Pos p) { return p.y == 1 || p.y == -4 ? 16 : 0; };
    auto ceilingArea = spread(c, firezone::ceiling, flatCeiling);
    assert(count(ceilingArea, firezone::ceiling) == 13);
    assert(has(ceilingArea, {0, 0, 0}, firezone::ceiling) && has(ceilingArea, {2, 0, 0}, firezone::ceiling));
    assert(has(ceilingArea, {1, 0, 1}, firezone::ceiling) && !has(ceilingArea, {2, 0, 1}, firezone::ceiling));
    assert(has(ceilingArea, {0, 0, 0}, falling) && has(ceilingArea, {0, -3, 0}, floorFace));
    for (auto cell : ceilingArea) {
        assert(cell.valid());
        assert(cell.y <= 0 && cell.y >= -3);
        assert(std::abs(cell.x) <= 2 && std::abs(cell.z) <= 2);
    }

    c[rule::ceilingRadius] = 1;
    auto tight = spread(c, ceiling, flatCeiling);
    assert(count(tight, firezone::ceiling) == 5 && !has(tight, {1, 0, 1}, firezone::ceiling));
    c[rule::ceilingRadius] = 2;

    // Spread follows cardinal adjacency; diagonal or gapped islands stay cold.
    auto islands = [](Pos p) {
        if (p.y == 1) return ((!p.x && !p.z) || (p.x == 2 && !p.z) || (p.x == 1 && p.z == 1)) ? 16 : 0;
        return p.y == -4 ? 16 : 0;
    };
    auto connected = spread(c, firezone::ceiling, islands);
    assert(count(connected, firezone::ceiling) == 1 && !has(connected, {2, 0, 0}, firezone::ceiling));
    assert(!has(connected, {1, 0, 1}, firezone::ceiling));

    auto walled = [](Pos p) {
        if (p.x == 1 && p.y <= 0) return 16;
        return p.y == 1 || p.y == -4 ? 16 : 0;
    };
    auto wallSide = spread(c, firezone::ceiling, walled);
    assert(has(wallSide, {0, 0, 0}, firezone::ceiling));
    assert(has(wallSide, {0, 0, 0}, 4) && has(wallSide, {0, -2, 0}, 4));
    assert(has(wallSide, {0, -3, 0}, floorFace));
    for (auto cell : wallSide)
        assert(cell.x <= 0);

    // Landing fire never climbs a one-block ledge into the layer above.
    auto ledge = [](Pos p) {
        if (p.y == 1) return p.x <= 0 ? 16 : 0;
        if (p.y <= -4) return 16;
        return p.x == 1 && p.y == -3 ? 16 : 0;
    };
    auto blocked = spread(c, firezone::ceiling, ledge);
    assert(has(blocked, {0, -3, 0}, floorFace) && !has(blocked, {1, -2, 0}, floorFace));

    auto noWall = c;
    noWall[rule::wallFire] = 0;
    auto dryWall = spread(noWall, firezone::ceiling, walled);
    assert(
        std::none_of(dryWall.begin(), dryWall.end(), [](Cell cell) { return cell.face >= 2 && cell.face <= 5; }));
    auto noDripRule = c;
    noDripRule[rule::drip] = 0;
    auto dryDrip = spread(noDripRule, firezone::ceiling, walled);
    assert(has(dryDrip, {0, 0, 0}, 4) && count(dryDrip, falling) == 0);

    assert(spread(c, firezone::ceiling, [](Pos p) { return p.y == 1 ? -1 : p.y == -4 ? 16 : 0; }).empty());
    auto wet = [](Pos p) {
        if ((p.x == 1 && p.y == 0) || (p.x == 0 && p.y == -1)) return -1;
        return p.y == 1 || p.y == -4 ? 16 : 0;
    };
    auto wetCeiling = spread(c, firezone::ceiling, wet);
    for (auto cell : wetCeiling)
        assert(!(cell.face == firezone::ceiling && cell.x >= 1));
    assert(!has(wetCeiling, {0, -1, 0}, falling) && !has(wetCeiling, {0, -3, 0}, floorFace));

    Rules wide = c;
    wide[rule::ceilingRadius] = 4;
    wide[rule::flowDown] = 16;
    auto max = spread(wide, firezone::ceiling, [](Pos p) { return p.y == 1 || p.y <= -17 ? 16 : 0; });
    assert(max.size() == capacity);
    std::set<std::pair<Pos, int>> unique;
    for (auto cell : max) {
        assert(cell.valid());
        assert(unique.emplace(cell.pos(), cell.face).second);
    }

    Cell ceilCell{0, 0, 0, firezone::ceiling, 0, 4};
    assert(!ceilCell.active(3, 80) && ceilCell.active(4, 80) && ceilCell.active(83, 80));
    assert(!ceilCell.active(84, 80) && !ceilCell.active(4, 0));
    auto floorCell = ceilCell;
    floorCell.face = floorFace;
    assert(floorCell.active(500, 0));

    r = {};
    r[rule::burnRadius] = 8;
    r[rule::flowDown] = 16;
    auto maxFloor = spread(r, 1, [](Pos p) { return p.y < -16 || (p.y == -1 && p.x % 2 == 0) ? 16 : 0; });
    assert(maxFloor.size() <= capacity);
    for (auto cell : maxFloor)
        assert(cell.valid());
    assert(visual::brightness(visual::defaults) == 15 && visual::quality(visual::defaults) == 2);
    std::puts(
        "PASS: floor, water, slab, pillars, wall, ceiling adjacency/radius/side/drip/water/budget, switches");
}
