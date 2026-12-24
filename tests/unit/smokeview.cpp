// SPDX-License-Identifier: GPL-3.0-only
#include "state/Smoke.h"
#include "state/SmokeReplica.h"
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

    // Tint flags are part of the authoritative snapshot and must survive the
    // replica into every sampled layer; never hard-code a white sample.
    for (int tint = 0; tint < 4; ++tint) {
        smoke::Replica rep;
        rep.reset(7, 0);
        smoke::SnapshotHeader h{};
        h.session = 7;
        h.volumeId = uint32_t(20 + tint);
        h.revision = 1;
        h.dimension = 0;
        h.age = 0;
        h.durationTicks = 400;
        h.spreadTicks = 0;
        h.fadeTicks = 60;
        h.maxCells = 512;
        h.chunkIndex = 0;
        h.chunkCount = 1;
        h.cellCount = 1;
        h.totalCells = 1;
        h.sourceX = 0; h.sourceY = 0; h.sourceZ = 0;
        h.cellSize = .5f; h.radius = .5f; h.height = .5f;
        h.mode = 0;
        h.flags = std::uint8_t((tint & 3) << smoke::TintShift);
        smoke::Cell one{};
        one.voxel = {0, 0, 0};
        one.density = 255;
        assert(h.valid() && smoke::validCellRecord(one, h.config()));
        assert(rep.applySnapshot(h, std::span<smoke::Cell const>(&one, 1)) == smoke::ApplyResult::Applied);
        assert(rep.volumes().size() == 1 && rep.volumes()[0].tint == tint);
        auto colored = smokeview::sample(rep.volumes(), 0, {3.f, 2.f, 3.f}, {2, 1, 64, 16.f});
        assert(!colored.empty());
        for (auto const& s : colored) {
            assert(s.tint == tint && s.volumeId == h.volumeId);
        }
    }

    // A pack-authored blue smoke particle owns the visual layer. Its snapshot
    // carries CustomParticle (even with tint=0), so no generic white cloud may
    // be sampled over it; the replica still keeps voxels and occlusion, while
    // a neighboring built-in smoke still renders normally.
    smoke::Replica mixed;
    mixed.reset(7, 0);
    auto header = [&](std::uint32_t id, std::uint8_t flags, float x) {
        smoke::SnapshotHeader h{};
        h.session = 7;
        h.volumeId = id;
        h.revision = 1;
        h.dimension = 0;
        h.age = 0;
        h.durationTicks = 400;
        h.spreadTicks = 0;
        h.fadeTicks = 60;
        h.maxCells = 512;
        h.chunkIndex = 0;
        h.chunkCount = 1;
        h.cellCount = 1;
        h.totalCells = 1;
        h.sourceX = x;
        h.sourceY = 0;
        h.sourceZ = 0;
        h.cellSize = .5f;
        h.radius = .5f;
        h.height = .5f;
        h.mode = 0;
        h.flags = flags;
        return h;
    };
    smoke::Cell blueCell{};
    blueCell.voxel = {0, 0, 0};
    blueCell.density = 255;
    auto blueHeader = header(30, smoke::CustomParticle, 0.f);
    assert(blueHeader.valid());
    assert(mixed.applySnapshot(blueHeader, std::span<smoke::Cell const>(&blueCell, 1)) ==
           smoke::ApplyResult::Applied);
    smoke::Cell redCell{};
    redCell.voxel = {6, 0, 0};
    redCell.density = 255;
    auto redHeader = header(31, std::uint8_t(1u << smoke::TintShift), 3.f);
    assert(redHeader.valid());
    assert(mixed.applySnapshot(redHeader, std::span<smoke::Cell const>(&redCell, 1)) ==
           smoke::ApplyResult::Applied);
    bool sawCustom = false, sawBuiltIn = false;
    for (auto const& v : mixed.volumes()) {
        if (v.id == 30) sawCustom = v.customParticle;
        if (v.id == 31) sawBuiltIn = !v.customParticle;
    }
    assert(sawCustom && sawBuiltIn);
    assert(mixed.thickness({-.1f, .25f, .25f}, {.6f, .25f, .25f}) > .4f);
    auto blended = smokeview::sample(mixed.volumes(), 0, {3.f, 2.f, 3.f}, {2, 3, 128, 16.f});
    assert(!blended.empty());
    for (auto const& s : blended) {
        assert(s.volumeId == 31 && s.tint == 1);
    }
    // The custom blue smoke alone produces no generic particle samples even
    // though its tint would otherwise select the built-in white family.
    smoke::Replica onlyBlue;
    onlyBlue.reset(7, 0);
    assert(onlyBlue.applySnapshot(blueHeader, std::span<smoke::Cell const>(&blueCell, 1)) ==
           smoke::ApplyResult::Applied);
    assert(smokeview::sample(onlyBlue.volumes(), 0, {3.f, 2.f, 3.f}, {2, 3, 128, 16.f}).empty());
    assert(onlyBlue.occluded({-.1f, .25f, .25f}, {.6f, .25f, .25f}, .25f));
    // Incomplete chunk assemblies must expire in step() and ask the client to
    // resynchronise; SmokeView consumes takeResync() on the same tick.
    smoke::Replica timeout;
    timeout.reset(7, 0);
    smoke::SnapshotHeader partial{};
    partial.session = 7;
    partial.volumeId = 99;
    partial.revision = 1;
    partial.dimension = 0;
    partial.durationTicks = 400;
    partial.spreadTicks = 0;
    partial.fadeTicks = 60;
    partial.maxCells = 1024;
    partial.chunkIndex = 0;
    partial.chunkCount = 2;
    partial.cellCount = 512;
    partial.totalCells = 600;
    partial.cellSize = .5f;
    partial.radius = .5f;
    partial.height = .5f;
    partial.mode = 0;
    partial.flags = smoke::FollowSource;
    std::vector<smoke::Cell> partialCells(512);
    for (int i = 0; i < 512; ++i) {
        partialCells[size_t(i)].voxel = {i % 16, (i / 16) % 16, i / 256};
        partialCells[size_t(i)].density = 255;
    }
    assert(partial.valid());
    assert(timeout.applySnapshot(partial, partialCells) == smoke::ApplyResult::Staged);
    assert(timeout.pendingCount() == 1 && !timeout.takeResync());
    timeout.step(smoke::Replica::PendingTimeoutTicks - 1);
    assert(timeout.pendingCount() == 1 && !timeout.takeResync());
    timeout.step(1);
    assert(timeout.pendingCount() == 0 && timeout.takeResync() && !timeout.takeResync());

    std::puts("PASS: smokeview shared DDA units, effective carve holes, layers, tint flags, timeout resync, quality and budgets");
}






