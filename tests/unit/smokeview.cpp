// SPDX-License-Identifier: GPL-3.0-only
#include "state/Smoke.h"
#include "SmokeRender.h"
#include <algorithm>
#include <array>
#include <cassert>
#include <cmath>
#include <cstdio>
#include <vector>

namespace {
using namespace bt;
smoke::Volume cloud(std::uint32_t id = 1, int radiusCells = 2) {
    smoke::Volume v;
    v.id = id;
    v.session = 7;
    v.revision = 1;
    v.dimension = 0;
    v.config.cellSize = .5f;
    v.config.radius = std::max(.5f, radiusCells * .5f);
    v.config.height = std::max(.5f, radiusCells * .5f);
    v.config.maxCells = 4096;
    v.config.durationTicks = 400;
    v.config.spreadTicks = 0;
    v.config.fadeTicks = 60;
    for (int x = -radiusCells; x <= radiusCells; ++x)
        for (int y = -radiusCells; y <= radiusCells; ++y)
            for (int z = -radiusCells; z <= radiusCells; ++z) {
                smoke::Cell c;
                c.voxel = {x, y, z};
                c.density = 255;
                v.cells.push_back(c);
            }
    smoke::rebuildIndex(v);
    return v;
}
std::vector<smoke::Volume const*> pointers(std::vector<smoke::Volume> const& values) {
    std::vector<smoke::Volume const*> out;
    for (auto const& v : values) out.push_back(&v);
    return out;
}
} // namespace

int main() {
    auto one = cloud(1, 0);
    std::vector<smoke::Volume> oneList{one};
    auto ptrs = pointers(oneList);
    // One 1-block path through one full-density cell is 0.5 blocks: cell
    // length is world metres, never divided a second time by cellSize.
    auto half = smoke::thickness(ptrs, {-.1f, .25f, .25f}, {.6f, .25f, .25f});
    assert(std::abs(half - .5f) < .01f);
    auto two = cloud(2, 0);
    auto west = smoke::Cell{{-1, 0, 0}, 0, 0, 0, 0, 255, 0};
    auto east = smoke::Cell{{0, 0, 0}, 0, 0, 0, 0, 255, 0};
    two.cells = {west, east};
    smoke::rebuildIndex(two);
    std::vector<smoke::Volume> twoList{two};
    auto twoPtrs = pointers(twoList);
    auto block = smoke::thickness(twoPtrs, {-1.f, .25f, .25f}, {1.f, .25f, .25f});
    assert(std::abs(block - 1.f) < .01f);
    assert(!smoke::occluded(twoPtrs, {-2.f, .25f, .25f}, {-1.5f, .25f, .25f}, 1.f));

    // Shared carveRay is the same deterministic path used by the client
    // replica. The renderer sees effectiveDensity immediately drop to zero.
    auto carved = cloud(3, 3);
    std::vector<smoke::Cell> patches;
    assert(smoke::carveRay(carved, {-2.f, .25f, .25f}, {2.f, .25f, .25f}, .26f, 4, 4, &patches) > 0);
    std::vector<smoke::Volume> carvedList{carved};
    std::vector<smoke::Volume const*> carvedPtrs = pointers(carvedList);
    auto before = smoke::thickness(pointers(std::vector<smoke::Volume>{cloud(4, 3)}), {-2.f, .25f, .25f}, {2.f, .25f, .25f});
    auto after = smoke::thickness(carvedPtrs, {-2.f, .25f, .25f}, {2.f, .25f, .25f});
    assert(after < before - .2f);

    smokeview::SampleOptions opts;
    opts.quality = 2;
    opts.tick = 7;
    opts.budget = 192;
    auto samples = smokeview::sample(std::span<smoke::Volume const>(&carvedList.front(), carvedList.size()), 0,
                                     {8.f, 2.f, 8.f}, opts);
    assert(!samples.empty() && samples.size() <= opts.budget);
    bool surface = false, edge = false, interior = false;
    for (auto const& s : samples) {
        assert(s.volumeId == carved.id);
        auto density = smoke::densityAt(carved, s.at);
        assert(density >= 24);
        surface |= s.layer == smokeview::Layer::Surface;
        edge |= s.layer == smokeview::Layer::Edge;
        interior |= s.layer == smokeview::Layer::Interior;
    }
    assert(surface && edge && interior);

    // Low quality is surface-only and the shared budget never overruns.
    auto low = smokeview::sample(std::span<smoke::Volume const>(&carvedList.front(), carvedList.size()), 0,
                                 {8.f, 2.f, 8.f}, {0, 1, 64, 48.f});
    assert(!low.empty() && low.size() <= 64);
    for (auto const& s : low) assert(s.layer == smokeview::Layer::Surface);
    assert(smokeview::budgetForQuality(0, false) == 64 && smokeview::budgetForQuality(1, false) == 112 &&
           smokeview::budgetForQuality(2, false) == 144 && smokeview::budgetForQuality(2, true) == 64);

    // A cloud in another dimension or beyond the view distance contributes
    // no samples. An expired volume likewise has no visual instances.
    assert(smokeview::sample(std::span<smoke::Volume const>(&carvedList.front(), carvedList.size()), 1,
                             {8.f, 2.f, 8.f}, opts).empty());
    auto apart = cloud(5, 1);
    apart.source = {100, 100, 100};
    for (auto& c : apart.cells) { c.voxel.x += 200; c.voxel.y += 200; c.voxel.z += 200; }
    smoke::rebuildIndex(apart);
    std::vector<smoke::Volume> apartList{apart};
    assert(smokeview::sample(std::span<smoke::Volume const>(&apartList.front(), apartList.size()), 0, {0, 0, 0},
                             {2, 1, 144, 16.f})
               .empty());
    apart.cells.clear();
    assert(!apart.active());

    std::puts("PASS: smokeview shared DDA units, effective carve holes, layers, quality and budgets");
}



