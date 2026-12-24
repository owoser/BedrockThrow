// SPDX-License-Identifier: GPL-3.0-only
#include "state/Perception.h"
#include "state/Smoke.h"
#include <array>
#include <cassert>
#include <cmath>
#include <cstdio>
#include <initializer_list>
#include <vector>

using namespace bt::smoke;

static Volume makeVolume(std::initializer_list<Voxel> cells, std::uint8_t density = 255) {
    Config cfg;
    cfg.radius = 8.f;
    cfg.height = 8.f;
    cfg.maxCells = 512;
    Volume v;
    v.id = 1;
    v.revision = 1;
    v.config = cfg;
    v.source = {.25f, .25f, .25f};
    for (auto p : cells) {
        Cell c{};
        c.voxel = p;
        c.density = density;
        c.regrowTarget = density;
        insertOrUpdate(v, c);
    }
    rebuildIndex(v);
    return v;
}

static bool near(float a, float b, float eps = 1.e-3f) { return std::abs(a - b) <= eps; }

static float singleThickness(Volume const& v, Vec3f from, Vec3f to) {
    Volume const* single = &v;
    return thickness(std::span<Volume const* const>(&single, 1), from, to);
}

int main() {
    // One effective cover volume, one identical decorative volume, one ray.
    {
        Volume cover = makeVolume({{0, 0, 0}, {1, 0, 0}});
        Volume decorative = makeVolume({{0, 0, 0}, {1, 0, 0}});
        Vec3f const from{.05f, .25f, .25f};
        Vec3f const to{.95f, .25f, .25f};
        std::array<Volume const*, 1> coverSet{&cover};
        std::array<Volume const*, 2> allSet{&cover, &decorative};
        float const coverUnion = thickness(coverSet, from, to);
        float const allUnion = thickness(allSet, from, to);
        assert(near(coverUnion, .9f));
        assert(near(allUnion, .9f));
        float const coverSum = coverUnion;
        float const allSum = coverUnion * 2.f;
        float const oldBug = bt::perception::combinedSmokeThickness(allUnion, allSum, coverSum);
        assert(near(oldBug, .45f));
        float const fixed = bt::perception::combinedSmokeThickness(coverUnion, coverSum, coverSum);
        float const load = bt::perception::combinedSmokeLoad(coverUnion, coverSum, 1.f);
        assert(near(fixed, coverUnion));
        assert(near(load, 1.f));
    }

    // Two overlapping cover volumes plus adjacent decorative smoke.
    {
        Volume coverA = makeVolume({{0, 0, 0}, {1, 0, 0}});
        Volume coverB = makeVolume({{0, 0, 0}, {1, 0, 0}});
        Volume decorative = makeVolume({{2, 0, 0}, {3, 0, 0}});
        Vec3f const from{.05f, .25f, .25f};
        Vec3f const to{1.45f, .25f, .25f};
        std::array<Volume const*, 2> coverSet{&coverA, &coverB};
        std::array<Volume const*, 3> allSet{&coverA, &coverB, &decorative};
        float const coverAThickness = singleThickness(coverA, from, to);
        float const coverBThickness = singleThickness(coverB, from, to);
        float const decorativeThickness = singleThickness(decorative, from, to);
        float const coverUnion = thickness(coverSet, from, to);
        float const allUnion = thickness(allSet, from, to);
        float const coverSum = coverAThickness + coverBThickness;
        assert(near(coverAThickness, .95f));
        assert(near(coverBThickness, .95f));
        assert(near(coverUnion, .95f));
        assert(near(decorativeThickness, .45f));
        assert(near(allUnion, 1.4f));
        assert(near(coverSum, 1.9f));
        float const fixedThickness = bt::perception::combinedSmokeThickness(coverUnion, coverSum, coverSum);
        float const fixedLoad = bt::perception::combinedSmokeLoad(coverUnion, coverSum, 1.f);
        assert(near(fixedThickness, .95f));
        assert(near(fixedLoad, .5f));
        // Using the all-volume union as numerator would overstate effective cover (.95 -> 1.4).
        assert(bt::perception::smokeOverlapFactor(allUnion, coverSum) > .7f);
        assert(near(bt::perception::smokeOverlapFactor(coverUnion, coverSum), .5f));
        assert(bt::perception::combinedSmokeThickness(allUnion, coverSum, coverSum) > fixedThickness + .3f);
    }

    // Partially overlapping cover volumes only count their own cover union.
    {
        Volume coverA = makeVolume({{0, 0, 0}, {1, 0, 0}});
        Volume coverB = makeVolume({{1, 0, 0}, {2, 0, 0}});
        Vec3f const from{.05f, .25f, .25f};
        Vec3f const to{1.45f, .25f, .25f};
        std::array<Volume const*, 2> coverSet{&coverA, &coverB};
        float const unionCover = thickness(coverSet, from, to);
        float const sum = singleThickness(coverA, from, to) +
                          singleThickness(coverB, from, to);
        assert(near(unionCover, 1.4f));
        assert(near(sum, 1.9f));
        float const combined = bt::perception::combinedSmokeThickness(unionCover, sum, sum);
        assert(near(combined, 1.4f));
        assert(combined <= unionCover + 1.e-3f);
    }

    std::puts("PASS: V-01 cover-only smoke union and perception overlap regression");
    return 0;
}
