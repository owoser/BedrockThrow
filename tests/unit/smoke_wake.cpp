// SPDX-License-Identifier: GPL-3.0-only
#include "state/Smoke.h"
#include <cassert>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <initializer_list>
#include <vector>

using namespace bt::smoke;

static Volume denseVolume(Config cfg, std::initializer_list<Voxel> positions, std::uint8_t density) {
    Volume v;
    v.id = 1;
    v.revision = 1;
    v.config = cfg;
    v.source = {.25f, .25f, .25f};
    for (auto p : positions) {
        Cell c{};
        c.voxel = p;
        c.density = density;
        c.regrowTarget = density;
        insertOrUpdate(v, c);
    }
    rebuildIndex(v);
    return v;
}

static World denseCloud(Config cfg, Vec3f source, std::uint32_t& id) {
    World world(cfg);
    id = world.create(0, source, Mode::Fixed, cfg, [](Voxel) { return false; });
    assert(id != 0);
    world.step(cfg.spreadTicks);
    [[maybe_unused]] auto ignored = world.takeChanges();
    return world;
}

static void testCarveMergeRules() {
    Config cfg;
    cfg.radius = 2.f;
    cfg.height = 2.f;
    cfg.maxCells = 256;
    cfg.spreadTicks = 20;
    cfg.fadeTicks = 20;

    // Unexpired spread cells must not be carved or activated early.
    {
        Volume v;
        v.id = 1;
        v.revision = 1;
        v.config = cfg;
        v.source = {0, 0, 0};
        Cell c{};
        c.voxel = {0, 0, 0};
        c.density = 255;
        c.regrowTarget = 255;
        c.emergeTicks = 18;
        insertOrUpdate(v, c);
        std::vector<Cell> patches;
        Cell next;
        assert(!planCarve(v, 0, 2, 2, 0, next));
        assert(!carveCell(v, 0, 2, 2, &patches, 0));
        assert(patches.empty());
        assert(v.cells[0].emergeTicks == 18 && v.cells[0].density == 255 && v.cells[0].holdTicks == 0);
    }

    // Strength is relative to the stored target and never raises a thin cloud.
    {
        Volume v = denseVolume(cfg, {{0, 0, 0}}, 100);
        std::vector<Cell> patches;
        std::uint8_t reduction = 0;
        assert(!carveCell(v, 0, 0, 8, &patches, 180));
        assert(v.cells[0].density == 100 && !v.cells[0].holdTicks && !v.cells[0].regrowRemaining);
        assert(patches.empty());
        assert(carveCellByStrength(v, 0, 0, 10, .35f, &patches, &reduction));
        assert(v.cells[0].density == 65 && v.cells[0].regrowStart == 65 && v.cells[0].regrowRemaining == 10);
        assert(reduction == 35 && patches.size() == 1);
        assert(!carveCellByStrength(v, 0, 0, 10, .35f, &patches, &reduction));
        assert(patches.size() == 1);
        step(v, 1);
        assert(densityAt(v, Voxel{0, 0, 0}) > 65 && densityAt(v, Voxel{0, 0, 0}) < 100);
        assert(!carveCellByStrength(v, 0, 0, 10, .35f, &patches, &reduction));
        step(v, 9);
        assert(densityAt(v, Voxel{0, 0, 0}) == 100);
    }

    // Detached follow tails stay detached and are never reattached by a carve.
    {
        Volume v;
        v.id = 1;
        v.revision = 1;
        v.config = cfg;
        v.source = {4, 0, 0};
        Cell c{};
        c.voxel = {0, 0, 0};
        c.density = 80;
        c.regrowTarget = 200;
        c.regrowRemaining = 4;
        c.regrowTotal = 4;
        c.flags = Detached;
        insertOrUpdate(v, c);
        std::vector<Cell> patches;
        assert(!carveCell(v, 0, 0, 2, &patches, 0));
        assert(patches.empty());
        assert(v.cells[0].flags == Detached && v.cells[0].density == 80 && v.cells[0].regrowRemaining == 4);
        assert(v.cells[0].holdTicks == 0);
    }

    // A short walk must not soften a deeper or longer bullet cavity.
    {
        Volume v = denseVolume(cfg, {{0, 0, 0}}, 255);
        std::vector<Cell> patches;
        assert(carveCell(v, 0, 12, 8, &patches, 0));
        assert(v.cells[0].holdTicks == 12 && v.cells[0].regrowTotal == 8 && v.cells[0].regrowStart == 0);
        patches.clear();
        assert(!carveCellByStrength(v, 0, 0, 10, .35f, &patches, nullptr));
        assert(v.cells[0].holdTicks == 12 && v.cells[0].regrowTotal == 8 && v.cells[0].regrowStart == 0);
        assert(v.cells[0].density == 0 && patches.empty());
        assert(carveCell(v, 0, 20, 8, &patches, 0));
        assert(v.cells[0].holdTicks == 20 && v.cells[0].regrowStart == 0);
    }

    // A bullet entering a walked channel deepens it and keeps the longer refill.
    {
        Volume v = denseVolume(cfg, {{0, 0, 0}}, 255);
        std::vector<Cell> patches;
        assert(carveCellByStrength(v, 0, 0, 10, .35f, &patches, nullptr));
        assert(v.cells[0].holdTicks == 0 && v.cells[0].regrowRemaining == 10 && v.cells[0].regrowTotal == 10);
        assert(v.cells[0].density == 166 && v.cells[0].regrowStart == 166);
        assert(carveCell(v, 0, 12, 8, &patches, 0));
        assert(v.cells[0].holdTicks == 12 && v.cells[0].regrowTotal == 10 && v.cells[0].regrowStart == 0);
        step(v, 12);
        assert(effectiveDensity(v, v.cells[0]) == 0 && v.cells[0].regrowRemaining == 10);
        step(v, 10);
        assert(densityAt(v, Voxel{0, 0, 0}) == 255);
        assert(validCellRecord(v.cells[0], cfg));
    }
}

static void testSweepGeometryAndBudget() {
    Config cfg;
    cfg.cellSize = .5f;
    cfg.radius = 6.f;
    cfg.height = 5.f;
    cfg.maxCells = 4096;
    cfg.maxVolumes = 8;
    cfg.spreadTicks = 20;
    cfg.fadeTicks = 60;
    cfg.durationTicks = 1200;
    std::uint32_t id = 0;
    auto world = denseCloud(cfg, {.25f, 1.25f, .25f}, id);
    Volume const* first = world.find(id);
    assert(first && first->active());
    std::uint32_t const initialRevision = first->revision;

    // A sweep outside the cloud does no work and records no revision.
    auto miss = world.disturbVolume(id, {20, 1.25f, 20}, {21, 1.25f, 20}, {.3f, .9f, .3f}, .75f, 35.f, 0,
                                    10, WakePatchBudgetPerVolume);
    assert(miss.changed == 0 && !miss.maxReduction);
    assert(world.find(id)->revision == initialRevision);
    assert(world.takeChanges().empty());

    // One walking tick is capped at 24 actual cell writes, not 64 or a full snapshot.
    Vec3f const prev{-1.5f, 1.25f, .25f};
    Vec3f const cur{1.5f, 1.25f, .25f};
    Vec3f const half{.3f, .9f, .3f};
    auto walk = world.disturbVolume(id, prev, cur, half, .75f, 35.f, 0, 10, WakePatchBudgetPerVolume);
    assert(walk.changed == WakePatchBudgetPerVolume);
    assert(walk.budgetExhausted);
    assert(walk.maxReduction == 89);
    auto walked = world.takeChanges();
    assert(walked.size() == 1);
    assert(walked.front().patches.size() == WakePatchBudgetPerVolume);
    assert(walked.front().patches.size() <= DeltaPatchCells);
    assert(walked.front().baseRevision == initialRevision);
    assert(walked.front().revision == world.find(id)->revision);
    Vec3f const extent{.75f, .9f, .75f};
    for (auto const& patch : walked.front().patches) {
        assert(patch.emergeTicks == 0);
        assert(patch.density == 166 && patch.regrowRemaining == 10 && patch.regrowTotal == 10);
        assert(validCellRecord(patch, cfg));
        assert(sweptBoxOverlapsCell(prev, cur, extent, patch.voxel, cfg.cellSize));
    }
    std::size_t const delta24Bytes = 56u + walked.front().patches.size() * 20u;
    assert(delta24Bytes == 536u);

    // Simulated short walk stays incremental on every tick.
    for (int tick = 0; tick < 6; ++tick) {
        float const x = 2.5f + .25f * float(tick);
        [[maybe_unused]] auto r = world.disturbVolume(id, {x, 1.25f, -3.25f}, {x + .25f, 1.25f, -3.25f},
                                                      half, .75f, 35.f, 0, 10, WakePatchBudgetPerVolume);
        auto tickChange = world.takeChanges();
        if (!tickChange.empty()) {
            assert(tickChange.size() == 1);
            assert(tickChange.front().patches.size() <= WakePatchBudgetPerVolume);
            assert(tickChange.front().patches.size() <= DeltaPatchCells);
        }
        world.step(1);
    }

    // A small covered sweep is fully idempotent and recovers without duplicate patches.
    {
        Config smallCfg = cfg;
        smallCfg.radius = 1.f;
        smallCfg.height = 1.f;
        smallCfg.maxCells = 128;
        smallCfg.spreadTicks = 10;
        std::uint32_t smallId = 0;
        auto small = denseCloud(smallCfg, {.25f, 1.25f, .25f}, smallId);
        Vec3f const p0{.25f, 1.25f, .25f};
        Vec3f const p1{.5f, 1.25f, .25f};
        auto firstSweep = small.disturbVolume(smallId, p0, p1, half, .25f, 35.f, 0, 10, 64);
        assert(firstSweep.changed > 0 && firstSweep.changed < 64);
        std::uint32_t const rev = small.find(smallId)->revision;
        auto repeatSameTick = small.disturbVolume(smallId, p0, p1, half, .25f, 35.f, 0, 10, 64);
        assert(repeatSameTick.changed == 0 && small.find(smallId)->revision == rev);
        auto firstChange = small.takeChanges();
        assert(firstChange.size() == 1 && firstChange.front().patches.size() == firstSweep.changed);
        Cell const& watched = firstChange.front().patches.front();
        small.step(1);
        auto repeatNextTick = small.disturbVolume(smallId, p0, p1, half, .25f, 35.f, 0, 10, 64);
        assert(repeatNextTick.changed == 0 && small.takeChanges().empty());
        assert(small.find(smallId)->revision == rev);
        std::size_t const recovered = small.stepRecovered(9);
        assert(recovered == firstSweep.changed);
        assert(densityAt(*small.find(smallId), watched.voxel) == 255);
    }

    constexpr std::size_t fullChunks = (DefaultMaxCells + SnapshotChunkCells - 1) / SnapshotChunkCells;
    constexpr std::size_t fullSnapshotBytes = fullChunks * 72u + DefaultMaxCells * 20u;
    constexpr std::size_t delta64Bytes = 56u + DeltaPatchCells * 20u;
    static_assert(fullChunks == 21);
    static_assert(fullSnapshotBytes == 83432);
    static_assert(delta64Bytes == 1336);
    std::printf("wake budget: per_volume=%zu total=%zu delta24=%zuB delta64=%zuB snapshot=%zuB "
                "per_view_24=%zuB/s max_delta=%zuB/s\n",
                WakePatchBudgetPerVolume, WakePatchBudgetTotal, delta24Bytes, delta64Bytes, fullSnapshotBytes,
                delta24Bytes * 20u, delta64Bytes * 20u);
}

static void testMultiEntityPerVolumeBudget() {
    Config cfg;
    cfg.cellSize = .5f;
    cfg.radius = 6.f;
    cfg.height = 5.f;
    cfg.maxCells = 4096;
    cfg.maxVolumes = 8;
    cfg.spreadTicks = 20;
    cfg.fadeTicks = 60;
    cfg.durationTicks = 1200;
    std::uint32_t id = 0;
    auto world = denseCloud(cfg, {.25f, 1.25f, .25f}, id);
    Vec3f const half{.2f, .4f, .2f};
    float const lanes[] = {-2.f, 0.f, 2.f};
    WakeBudget budget;
    budget.begin(100);
    std::size_t total = 0;
    std::size_t perActor[3]{};
    int movingActors = 0;
    for (int i = 0; i < 3; ++i) {
        std::size_t const available = budget.available(id);
        if (!available) continue;
        Vec3f const from{.05f, 1.25f, lanes[i]};
        Vec3f const to{.15f, 1.25f, lanes[i]};
        auto result = world.disturbVolume(id, from, to, half, .25f, 35.f, 0, 10, available);
        budget.consume(id, result.changed);
        perActor[i] = result.changed;
        total += result.changed;
        if (result.changed) ++movingActors;
    }
    assert(movingActors >= 2);
    assert(total == WakePatchBudgetPerVolume);
    assert(budget.volumeUsed(id) == total);
    assert(budget.totalUsed() == total);
    assert(budget.available(id) == 0);

    auto combined = world.takeChanges();
    assert(combined.size() == 1);
    assert(combined.front().patches.size() == total);
    assert(combined.front().patches.size() <= WakePatchBudgetPerVolume);
    for (auto const& patch : combined.front().patches) {
        float const z = cellCenter(patch.voxel, cfg.cellSize).z;
        bool inLane = false;
        for (float lane : lanes)
            if (std::abs(z - lane) <= .55f) inLane = true;
        assert(inLane);
    }

    // A fourth non-overlapping sweep in the same tick gets no allowance for this volume.
    assert(budget.available(id) == 0);
    Vec3f const extraFrom{.05f, 1.25f, -4.f};
    Vec3f const extraTo{.15f, 1.25f, -4.f};

    // The next tick restores a fresh per-volume allowance.
    budget.begin(101);
    assert(budget.available(id) == WakePatchBudgetPerVolume);
    auto nextTick = world.disturbVolume(id, extraFrom, extraTo, half, .25f, 35.f, 0, 10,
                                        budget.available(id));
    budget.consume(id, nextTick.changed);
    assert(nextTick.changed > 0);
    assert(budget.volumeUsed(id) <= WakePatchBudgetPerVolume);

    // The global ceiling remains 64 when several distinct volumes share one tick.
    budget.begin(102);
    budget.consume(1, 24);
    budget.consume(2, 24);
    assert(budget.available(3) == 16);
    budget.consume(3, budget.available(3));
    assert(budget.volumeUsed(1) == 24 && budget.volumeUsed(2) == 24 && budget.volumeUsed(3) == 16);
    assert(budget.totalUsed() == WakePatchBudgetTotal);
    assert(budget.available(1) == 0 && budget.available(4) == 0);
    std::printf("multi-entity same-cloud lanes: actor1=%zu actor2=%zu actor3=%zu total=%zu bytes=%zu\n",
                perActor[0], perActor[1], perActor[2], total, 56u + total * 20u);
}

int main() {
    testCarveMergeRules();
    testSweepGeometryAndBudget();
    testMultiEntityPerVolumeBudget();
    std::puts("PASS: smoke wake guards, merge priority, swept volume, incremental budgets and recovery");
    return 0;
}
