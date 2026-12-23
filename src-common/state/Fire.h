// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "config/Rules.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <map>
#include <set>
#include <vector>

namespace bt::firezone {
// Coordinates are relative to the open voxel at impact. Face points out of the support.
// Heights are sixteenths. A full cube's upper surface belongs to the voxel above it.
struct Pos {
    int x, y, z;
    auto operator<=>(Pos const&) const = default;
    Pos step(int face) const {
        return {x + (face == 5) - (face == 4), y + (face == 1) - (face == 0), z + (face == 3) - (face == 2)};
    }
};
constexpr int ceiling = 0, floorFace = 1, falling = 6;
constexpr unsigned capacity = 256;
struct Cell {
    int8_t x, y, z;
    uint8_t face, height, delay;
    Pos pos() const { return {x, y, z}; }
    bool active(unsigned age, unsigned ceilingTicks) const {
        return age >= delay && (face != ceiling || age - delay < ceilingTicks);
    }
    bool valid() const {
        return std::abs(int(x)) <= 8 && std::abs(int(z)) <= 8 && y >= -16 && y <= 6 && face <= falling &&
               height < 16 && delay <= 20;
    }
};
static_assert(sizeof(Cell) == 6);

// sample returns -1 for water/unavailable, 0 for free space (including vegetation),
// 1..15 for a partial floor, 16 for a solid obstacle.
template <class Sample> std::vector<Cell> spread(Rules const& r, int face, Sample sample) {
    using namespace rule;
    std::vector<Cell> result;
    std::map<Pos, int> cache;
    auto tile = [&](Pos p) {
        auto [it, inserted] = cache.try_emplace(p, 0);
        if (inserted) it->second = sample(p);
        return it->second;
    };
    Pos origin{};

    if (face == ceiling) {
        if (!r[ceilingFire] || tile(origin) != 0 || tile(origin.step(1)) <= 0) return result;
        const float maxRadius = std::max(0.f, r[ceilingRadius]);
        const float ceiling2 = maxRadius * maxRadius + 1e-5f;
        const int drop = std::clamp(int(r[flowDown]), 0, 16);
        auto inside = [&](Pos p) {
            return p.y >= -drop && p.y <= 0 && std::abs(p.x) <= 8 && std::abs(p.z) <= 8 &&
                   p.x * p.x + p.z * p.z <= ceiling2;
        };
        auto supported = [&](Pos p) { return p.y == 0 && inside(p) && tile(p) == 0 && tile(p.step(1)) > 0; };
        std::set<std::pair<Pos, int>> seen;
        auto add = [&](Pos p, int f, int h, int delay) {
            if (!inside(p) || result.size() >= capacity || seen.contains({p, f})) return false;
            Cell c{int8_t(p.x), int8_t(p.y), int8_t(p.z),
                   uint8_t(f),  uint8_t(h),  uint8_t(std::clamp(delay, 0, 20))};
            if (!c.valid()) return false;
            seen.emplace(p, f);
            result.push_back(c);
            return true;
        };
        auto floor = [&](Pos p, int delay) {
            if (!inside(p)) return false;
            int h = tile(p);
            if (h < 0 || h == 16 || (!h && tile(p.step(0)) != 16)) return false;
            add(p, floorFace, h, delay);
            return true;
        };

        // A ceiling patch only grows through connected supported underside cells.
        if (!add(origin, ceiling, 0, 0)) return result;
        for (size_t i = 0; i < result.size() && result.size() < capacity; ++i) {
            Cell const c = result[i];
            if (c.face != ceiling) continue;
            const int delay = std::min(int(c.delay) + 1, 20);
            const Pos p = c.pos();
            for (int f = 2; f <= 5; ++f) {
                const Pos n = p.step(f);
                if (supported(n)) add(n, ceiling, 0, delay);
            }
        }
        const size_t ceilings = result.size();

        auto fall = [&](Pos p, int delay) {
            for (; inside(p) && result.size() < capacity; p = p.step(0), delay = std::min(delay + 1, 20)) {
                if (floor(p, delay)) return;
                if (tile(p) != 0 || !r[drip] || !add(p, falling, 0, delay)) return;
            }
        };
        auto wall = [&](Pos p, int normal, int delay) {
            for (; inside(p) && result.size() < capacity; p = p.step(0), delay = std::min(delay + 1, 20)) {
                if (tile(p) < 0) return;
                if (tile(p) > 0) {
                    if (tile(p) < 16) floor(p, delay);
                    return;
                }
                const bool attached = tile(p.step(normal ^ 1)) > 0;
                if (attached && r[wallFire]) {
                    if (!add(p, normal, 0, delay) || floor(p, delay)) return;
                } else if (r[drip]) {
                    if (!add(p, falling, 0, delay)) return;
                } else {
                    return;
                }
            }
        };

        // Keep a central drip even when the sampled ceiling is continuous, then
        // let exposed perimeter cells run down walls or drip to the floor.
        if (r[drip]) fall(origin, 1);
        for (size_t i = 0; i < ceilings && result.size() < capacity; ++i) {
            Cell const c = result[i];
            const Pos p = c.pos();
            const int delay = std::min(int(c.delay) + 1, 20);
            bool openEdge = false;
            for (int f = 2; f <= 5; ++f) {
                const Pos n = p.step(f);
                if (supported(n)) continue;
                const int t = tile(n);
                if (t == 16) {
                    if (r[wallFire]) {
                        const int normal = f ^ 1;
                        if (add(p, normal, 0, delay) && !floor(p, delay))
                            wall(p.step(0), normal, std::min(delay + 1, 20));
                    } else {
                        openEdge = true;
                    }
                } else if (t > 0) {
                    floor(n, delay);
                } else if (t == 0) {
                    openEdge = true;
                }
            }
            if (openEdge && r[drip]) fall(p, delay);
        }
        return result;
    }

    const int up = int(r[splashUp]), down = int(r[flowDown]);
    const float radius2 = r[burnRadius] * r[burnRadius];
    auto inside = [&](Pos p) { return p.y >= -down && p.y <= up && p.x * p.x + p.z * p.z <= radius2; };
    std::set<std::pair<Pos, int>> seen;
    auto add = [&](Pos p, int f, int h, int delay) {
        if (!inside(p) || result.size() >= capacity || !seen.emplace(p, f).second) return false;
        result.push_back(
            {int8_t(p.x), int8_t(p.y), int8_t(p.z), uint8_t(f), uint8_t(h), uint8_t(std::min(delay, 20))});
        return true;
    };
    auto floor = [&](Pos p, int delay) {
        if (!inside(p)) return false;
        int h = tile(p);
        if (h < 0 || h == 16 || (!h && tile(p.step(0)) != 16)) return false;
        add(p, floorFace, h, delay);
        return true;
    };
    // Only a real edge or an exposed impact face can start a stream.
    auto stream = [&](Pos p, int normal, int delay) {
        for (; inside(p) && result.size() < capacity; p = p.step(0), ++delay) {
            if (floor(p, delay)) return;
            if (tile(p) != 0) return;
            bool attached = normal >= 2 && normal <= 5 && tile(p.step(normal ^ 1)) > 0;
            if (attached && r[wallFire])
                add(p, normal, 0, delay);
            else if (r[drip])
                add(p, falling, 0, delay);
            else
                return;
        }
    };
    if (face >= 2 && face <= 5) {
        stream(origin, face, 0);
        // Splash up the struck side only. Never start from the far side of a wall.
        Pos p = origin;
        for (int i = 0; i <= up && inside(p); ++i, p = p.step(1)) {
            if (tile(p) != 0) break;
            Pos wall = p.step(face ^ 1);
            if (tile(wall) <= 0) break;
            if (r[wallFire] && i) add(p, face, 0, i);
            if (i < up && tile(p.step(1)) == 0 && floor(wall.step(1), i + 1)) break;
        }
    } else if (!floor(origin, 0) && r[drip])
        stream(origin, falling, 0);
    for (size_t i = 0; i < result.size() && result.size() < capacity; ++i) {
        Cell c = result[i];
        if (c.face != floorFace) continue;
        Pos p = c.pos();
        for (int f = 2; f <= 5; ++f) {
            auto n = p.step(f);
            int t = int(c.delay) + 1;
            if (!inside(n) || floor(n, t)) continue;
            if (tile(n) == 16) {
                if (tile(p.step(1)) == 0) floor(n.step(1), t);
            } else if (tile(n) == 0) {
                if (!floor(n.step(0), t) && r[drip]) stream(n, f, t);
            }
        }
    }
    return result;
}
} // namespace bt::firezone
