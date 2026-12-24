// SPDX-License-Identifier: GPL-3.0-only
#include "../../src-client/core/FireSurface.h"
#include "../../src-client/core/BlastView.h"
#include <cassert>
#include <cstdio>

using namespace bt;
using namespace bt::firezone;
using namespace bt::fireview::surface;

int main() {
    for (unsigned char face = 0; face <= 5; ++face) {
        Pos u = Pos{}.step(face >= 4 ? 3 : 5);
        Pos v = Pos{}.step(face < 2 ? 3 : 1);
        Pos uv{u.x + v.x, u.y + v.y, u.z + v.z};
        auto cell = [&](Pos p, uint8_t delay) {
            return Cell{int8_t(p.x), int8_t(p.y), int8_t(p.z), face, 0, delay};
        };
        std::vector cells{cell({}, 0), cell(u, 1), cell(v, 2), cell(uv, 3)};
        auto layout = connect(cells);
        auto paint = [&](unsigned i, unsigned age, unsigned hidden = absent, int quality = 1) {
            std::vector<Pos> result;
            if (cells[i].active(age, 4))
                join(
                    layout[i], face, quality, [&](unsigned j) { return j != hidden && cells[j].active(age, 4); },
                    [&](Pos p) { result.push_back(p); });
            return result;
        };
        assert(paint(0, 0).empty());
        assert(paint(0, 1) == std::vector{u});
        assert((paint(0, 2) == std::vector{u, v}));
        assert(paint(0, 3) == std::vector{uv});
        assert((paint(0, 3, absent, 2) == std::vector{uv, u, v}));
        assert(paint(1, 3) == std::vector{v} && paint(2, 3) == std::vector{u} && paint(3, 3).empty());
        assert((paint(0, 3, 3) == std::vector{u, v}));
        assert(paint(0, 3, 1) == std::vector{v});
        if (face == ceiling) assert(paint(0, 4).empty());
        // Renewal order from the network is unconstrained.
        std::reverse(cells.begin(), cells.end());
        layout = connect(cells);
        assert(paint(3, 3) == std::vector{uv});
    }

    // A diagonal alone, another elevation, slab height, facing or drip cannot bridge.
    std::vector<Cell> gaps{{0, 0, 0, 1, 0, 0}, {1, 0, 1, 1, 0, 0}, {1, 1, 0, 1, 0, 0},
                           {1, 0, 0, 1, 8, 0}, {0, 0, 1, 0, 0, 0}, {1, 0, 0, 6, 0, 0}};
    for (auto links : connect(gaps))
        assert(links.u == absent && links.v == absent);
    std::vector<Cell> wall{{0, 1, 0, 3, 0, 0}, {0, 0, 0, 1, 0, 2}};
    assert(connect(wall)[0].foot == 1);
    wall[1].height = 8;
    assert(connect(wall)[0].foot == absent);
    wall[1].height = 0;
    wall.push_back({0, 0, 0, 3, 0, 2});
    assert(connect(wall)[0].foot == absent);
    std::vector<Cell> many;
    for (int z = -8; z < 8; ++z)
        for (int x = -8; x < 8; ++x)
            many.push_back({int8_t(x), 0, int8_t(z), 1, 0, 0});
    auto links = connect(many);
    assert(links[238].diagonal == 255 && links[255].u == absent);

    for (unsigned seed = 0; seed < 100; ++seed) {
        assert(!due(1, 2, seed, true) && due(2, 2, seed, false) && due(23, 2, seed, true));
        unsigned count = 0;
        for (unsigned t = 3; t <= 22; ++t)
            count += due(t, 2, seed, false);
        assert(count == 2);
    }
    assert(blastview::effectiveQuality(visual::defaults, 1) == 2);
    assert(blastview::effectiveQuality(visual::defaults, 17 * 17) == 1);
    assert(blastview::effectiveQuality(visual::defaults, 33 * 33) == 0);
    Layer<int> base, seams, detail;
    for (unsigned i = 0; i < 500; ++i) {
        if (i < 60) base.add(1);
        seams.add(2);
        detail.add(3);
    }
    unsigned left = budget;
    std::vector<int> output;
    auto emit = [&](int n) { output.push_back(n); };
    base.flush(left, emit);
    seams.flush(left, emit);
    detail.flush(left, emit);
    assert(left == 0 && output.size() == 112 && output[59] == 1 && output[60] == 2 && output.back() == 2);
    std::puts("PASS: fire surface joins, delays, all six faces, gaps, support, LOD and shared budget");
}
