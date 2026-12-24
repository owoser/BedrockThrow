// SPDX-License-Identifier: GPL-3.0-only
#include "state/Smoke.h"
#include <array>
#include <cassert>
#include <cmath>
#include <cstdio>
#include <span>
#include <unordered_set>

using namespace bt::smoke;

static bool near(float a, float b, float e = 1.e-3f) { return std::abs(a - b) <= e; }

static Volume denseVolume(Config cfg, std::initializer_list<Voxel> positions, std::uint8_t density = 255) {
    Volume v;
    v.id = 1;
    v.revision = 1;
    v.config = cfg;
    v.source = {0, 0, 0};
    for (auto p : positions) {
        Cell c{};
        c.voxel = p;
        c.density = density;
        insertOrUpdate(v, c);
    }
    rebuildIndex(v);
    return v;
}

int main() {
    Config cfg;
    assert(cfg.valid());
    assert(cfg.cellSize == .5f && cfg.radius == 6.f && cfg.height == 5.f);
    assert(cfg.maxCells == 4096 && cfg.maxVolumes == 8);
    assert(cfg.height == 5.f);
    assert(cfg.durationTicks == 400 && cfg.spreadTicks == 40 && cfg.fadeTicks == 60);
    auto bad = cfg;
    bad.cellSize = 0;
    assert(!bad.valid());
    bad = cfg;
    bad.spreadTicks = bad.durationTicks + 1;
    assert(!bad.valid());

    // Open diffusion stays inside the horizontal radius and vertical height.
    Volume open;
    assert(spawn(open, 1, 0, Vec3f{.25f, .25f, .25f}, Mode::Fixed, cfg, [](Voxel) { return false; }));
    assert(open.cells.size() > 1000 && open.cells.size() <= cfg.maxCells);
    auto b = bounds(open);
    assert(b.min.y == -5 && b.max.y == 4);
    bool delayed = false;
    for (auto const& c : open.cells) {
        Vec3f center = cellCenter(c.voxel, cfg.cellSize);
        float dx = center.x - .25f, dz = center.z - .25f;
        assert(dx * dx + dz * dz <= cfg.radius * cfg.radius + 1.e-3f);
        assert(validCellRecord(c, cfg));
        assert(c.emergeTicks <= cfg.spreadTicks);
        delayed |= c.emergeTicks > 0;
    }
    assert(delayed);
    assert(densityAt(open, Voxel{0, 0, 0}) == 255);
    auto delayedIt = std::find_if(open.cells.begin(), open.cells.end(), [](auto const& c) { return c.emergeTicks > 0; });
    assert(delayedIt != open.cells.end());
    Voxel delayedVoxel = delayedIt->voxel;
    assert(densityAt(open, delayedVoxel) == 0);
    step(open, cfg.spreadTicks);
    assert(densityAt(open, delayedVoxel) == 255);

    // Per-item density scaling affects spawned cells and is preserved by carve/refill.
    auto dimCfg = cfg;
    dimCfg.densityScale = .5f;
    Volume dimmed;
    assert(spawn(dimmed, 20, 0, {.25f, .25f, .25f}, Mode::Fixed, dimCfg, [](Voxel) { return false; }));
    step(dimmed, dimCfg.spreadTicks);
    assert(densityAt(dimmed, Voxel{0, 0, 0}) == 128);
    assert(carveSphere(dimmed, {.25f, .25f, .25f}, .4f, 1, 2) > 0);
    assert(densityAt(dimmed, Voxel{0, 0, 0}) == 0);
    step(dimmed, 1);
    assert(densityAt(dimmed, Voxel{0, 0, 0}) == 0);
    step(dimmed, 2);
    assert(densityAt(dimmed, Voxel{0, 0, 0}) == 128);

    // Blocked terrain seals the volume; capacity stops exactly at the budget.
    Volume sealed;
    assert(spawn(sealed, 2, 0, {0, 0, 0}, Mode::Fixed, cfg, [](Voxel p) { return p.x >= 1; }));
    assert(!sealed.cells.empty());
    for (auto const& c : sealed.cells) assert(c.voxel.x <= 0);

    auto small = cfg;
    small.maxCells = 64;
    Volume bounded;
    assert(spawn(bounded, 3, 0, {0, 0, 0}, Mode::Fixed, small, [](Voxel) { return false; }));
    assert(bounded.cells.size() == 64);
    assert(bounds(bounded).min.y < 0);

    // Lifecycle fades near the end, then expires.
    Volume timed;
    assert(spawn(timed, 4, 0, {0, 0, 0}, Mode::Fixed, cfg, [](Voxel) { return false; }));
    step(timed, cfg.durationTicks - cfg.fadeTicks);
    assert(densityAt(timed, Voxel{0, 0, 0}) == 255);
    step(timed, 1);
    assert(densityAt(timed, Voxel{0, 0, 0}) < 255);
    step(timed, cfg.fadeTicks);
    assert(!timed.active() && timed.cells.empty());

    // Terrain updates remove sealed cells and locally refill through a new opening.
    Volume terrain;
    auto wall = [](Voxel p) { return p.x == 1; };
    assert(spawn(terrain, 5, 0, {0, 0, 0}, Mode::Fixed, cfg, wall));
    assert(!terrain.findCell({1, 0, 0}));
    std::vector<Cell> patches;
    std::array changed{Voxel{1, 0, 0}};
    assert(updateTerrain(terrain, changed, [](Voxel) { return false; }, &patches) > 0);
    assert(terrain.findCell({1, 0, 0}));
    assert(bounds(terrain).min.x <= 0 && bounds(terrain).max.x >= 1);
    patches.clear();
    assert(updateTerrain(terrain, changed, [](Voxel) { return true; }, &patches) == 1);
    assert(!terrain.findCell({1, 0, 0}));
    assert(!patches.empty() && patches.front().deleted());

    // Thickness uses block lengths directly and never divides by cell size.
    auto cellsCfg = cfg;
    cellsCfg.radius = 2;
    Volume cells = denseVolume(cellsCfg, {{0, 0, 0}, {1, 0, 0}, {2, 0, 0}});
    std::array<Volume const*, 1> one{&cells};
    float t = thickness(one, {.1f, .25f, .25f}, {.9f, .25f, .25f});
    assert(near(t, .8f));
    assert(thickness(one, {.1f, .25f, .25f}, {1.4f, .25f, .25f}) > 1.f);
    assert(occluded(one, {-.2f, .25f, .25f}, {1.1f, .25f, .25f}, 1.f));
    assert(!occluded(one, {-.2f, .25f, .25f}, {.7f, .25f, .25f}, 1.f));
    assert(occluded(one, {.25f, .25f, .25f}, {.26f, .25f, .25f}, 1.f));

    // Overlapping smoke combines by transmittance and stays bounded at one.
    Volume halfA = denseVolume(cellsCfg, {{0, 0, 0}}, 128);
    Volume halfB = denseVolume(cellsCfg, {{0, 0, 0}}, 128);
    std::array<Volume const*, 2> overlapping{&halfA, &halfB};
    float overlap = thickness(overlapping, {.05f, .25f, .25f}, {.45f, .25f, .25f});
    assert(near(overlap, .30f, .01f));

    // Ray, sphere, and box carving hold density at zero and refill smoothly.
    Volume hole = denseVolume(cellsCfg, {{0, 0, 0}, {1, 0, 0}, {2, 0, 0}});
    assert(carveRay(hole, {.1f, .25f, .25f}, {1.4f, .25f, .25f}, .5f, 2, 4) >= 2);
    assert(densityAt(hole, Voxel{0, 0, 0}) == 0);
    step(hole, 1);
    assert(densityAt(hole, Voxel{0, 0, 0}) == 0);
    step(hole, 1);
    assert(densityAt(hole, Voxel{0, 0, 0}) == 0);
    step(hole, 2);
    assert(densityAt(hole, Voxel{0, 0, 0}) > 0 && densityAt(hole, Voxel{0, 0, 0}) < 255);
    step(hole, 2);
    assert(densityAt(hole, Voxel{0, 0, 0}) == 255);

    Volume sphere = denseVolume(cellsCfg, {{0, 0, 0}, {1, 0, 0}, {2, 0, 0}, {0, 1, 0}});
    assert(carveSphere(sphere, {.25f, .25f, .25f}, .55f, 1, 1) >= 1);
    assert(densityAt(sphere, Voxel{0, 0, 0}) == 0);
    Volume box = denseVolume(cellsCfg, {{0, 0, 0}, {1, 0, 0}, {2, 0, 0}});
    assert(carveBox(box, {0, 0, 0}, {.8f, .5f, .5f}, 1, 1) == 2);
    assert(densityAt(box, Voxel{0, 0, 0}) == 0 && densityAt(box, Voxel{2, 0, 0}) == 255);

    // Follow movement keeps old smoke at its world cell while the source adds new cells.
    auto followCfg = cfg;
    followCfg.radius = 1.f;
    followCfg.height = 1.f;
    followCfg.fadeTicks = 4;
    followCfg.maxCells = 128;
    Volume follow;
    assert(spawn(follow, 6, 0, {.25f, .25f, .25f}, Mode::Follow, followCfg, [](Voxel) { return false; }));
    assert(follow.findCell({0, 0, 0}));
    std::vector<Cell> movedPatches;
    assert(moveSource(follow, {4.25f, .25f, .25f}, [](Voxel) { return false; }, 42, &movedPatches));
    auto* old = follow.findCell({0, 0, 0});
    assert(old && old->detached());
    assert(!movedPatches.empty());
    assert(follow.findCell({8, 0, 0}));
    step(follow, 1);
    assert(follow.findCell({0, 0, 0}));
    step(follow, 3);
    assert(!follow.findCell({0, 0, 0}));
    assert(follow.findCell({8, 0, 0}));

    // World capacity, per-segment dedup, and expiry changes.
    World world(cfg);
    assert(world.create(0, {0, 0, 0}, Mode::Fixed, cfg, [](Voxel) { return false; }) != 0);
    world.step(cfg.spreadTicks);
    assert(world.volumes().size() == 1 && world.volumes().front().id != 0);
    auto first = world.carveRay(0, 99, 7, {-1, 0, 0}, {1, 0, 0}, .5f, 2, 2);
    assert(first > 0);
    assert(world.takeChanges().size() == 1);
    assert(world.carveRay(0, 99, 7, {-1, 0, 0}, {1, 0, 0}, .5f, 2, 2) == 0);
    world.step(3);
    assert(world.carveRay(0, 99, 7, {-1, 0, 0}, {1, 0, 0}, .5f, 2, 2) > 0);
    world.clear();
    world.reset(cfg);
    auto oneMax = cfg;
    oneMax.maxVolumes = 1;
    assert(world.create(0, {0, 0, 0}, Mode::Fixed, oneMax, [](Voxel) { return false; }) != 0);
    assert(world.create(0, {8, 0, 0}, Mode::Fixed, oneMax, [](Voxel) { return false; }) == 0);
    assert(world.create(1, {8, 0, 0}, Mode::Fixed, oneMax, [](Voxel) { return false; }) != 0);
    assert(world.active(0) && world.active(1) && !world.active(2));

    // Deleting a Detached cell must normalize the delta record to Deleted only.
    {
        auto followCfg = cfg;
        followCfg.radius = 2.f;
        followCfg.height = 2.f;
        followCfg.maxCells = 512;
        followCfg.fadeTicks = 8;
        Volume tail;
        assert(spawn(tail, 40, 0, {.25f, .25f, .25f}, Mode::Follow, followCfg, [](Voxel) { return false; }));
        std::vector<Cell> moved;
        assert(moveSource(tail, {8.25f, .25f, .25f}, [](Voxel) { return false; }, 7, &moved));
        auto detached = std::find_if(tail.cells.begin(), tail.cells.end(), [](Cell const& c) { return c.detached(); });
        assert(detached != tail.cells.end());
        Voxel old = detached->voxel;
        std::array<Voxel, 1> changed{old};
        std::vector<Cell> removed;
        assert(updateTerrain(tail, changed, [](Voxel) { return true; }, &removed) == 1);
        assert(!removed.empty());
        assert(removed.front().flags == Deleted && removed.front().deleted());
        assert(validCellRecord(removed.front(), followCfg));
    }

    // Same-tick patches for one volume fold into one final change with a stable base revision.
    {
        auto foldCfg = cfg;
        foldCfg.radius = 2.f;
        foldCfg.height = 2.f;
        foldCfg.maxCells = 512;
        World fold(foldCfg);
        auto id = fold.create(0, {0, 0, 0}, Mode::Fixed, foldCfg, [](Voxel) { return false; });
        assert(id != 0);
        fold.step(foldCfg.spreadTicks);
        [[maybe_unused]] auto created = fold.takeChanges();
        auto first = fold.carveRay(0, 11, 1, {-1, 0, 0}, {1, 0, 0}, .6f, 2, 2);
        auto second = fold.carveRay(0, 11, 2, {-1, 0, 1.5f}, {1, 0, 1.5f}, .5f, 2, 2);
        assert(first > 0 && second > 0);
        auto folded = fold.takeChanges();
        assert(folded.size() == 1);
        assert(folded.front().baseRevision == 1);
        assert(folded.front().revision == fold.find(id)->revision);
        assert(folded.front().revision > 2);
        std::unordered_set<Voxel, VoxelHash> unique;
        for (auto const& cell : folded.front().patches) assert(unique.insert(cell.voxel).second);
    }

    // Recent accepted deltas can be replayed from knownRevision without a full snapshot.
    {
        auto historyCfg = cfg;
        historyCfg.radius = 2.f;
        historyCfg.height = 2.f;
        historyCfg.maxCells = 512;
        World history(historyCfg);
        auto id = history.create(0, {0, 0, 0}, Mode::Fixed, historyCfg, [](Voxel) { return false; });
        assert(id != 0);
        history.step(historyCfg.spreadTicks);
        [[maybe_unused]] auto created = history.takeChanges();
        assert(history.carveRay(0, 21, 1, {-1, 0, 0}, {1, 0, 0}, .6f, 2, 2) > 0);
        auto first = history.takeChanges();
        assert(first.size() == 1);
        history.step(1);
        assert(history.carveRay(0, 21, 2, {-1, 0, 1.5f}, {1, 0, 1.5f}, .5f, 2, 2) > 0);
        auto second = history.takeChanges();
        assert(second.size() == 1);
        std::vector<Change> chain;
        assert(history.replay(id, 1, chain));
        assert(chain.size() == 2);
        assert(chain[0].baseRevision == 1 && chain[0].revision == first[0].revision);
        assert(chain[1].baseRevision == chain[0].revision && chain[1].revision == second[0].revision);
        assert(!history.empty());
        history.clear();
        assert(history.empty());
    }

    std::puts("PASS: smoke defaults, diffusion, terrain, thickness, overlap, carving, follow and world limits");
}