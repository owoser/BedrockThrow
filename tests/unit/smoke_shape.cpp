// SPDX-License-Identifier: GPL-3.0-only
#include "state/Smoke.h"
#include <algorithm>
#include <cassert>
#include <cmath>
#include <cstdio>
#include <map>
#include <set>
#include <unordered_set>
#include <utility>
#include <vector>

using namespace bt::smoke;

struct Metrics {
    std::size_t total = 0, active = 0;
    float radius = 0.f, maxHeight = 0.f, minHeight = 0.f, meanHeight = 0.f;
    std::size_t near = 0, middle = 0, upper = 0;
    int topKinds = 0, peakColumns = 0, columns = 0;
    float sectorSpread = 0.f;
};

static Metrics measure(Volume const& volume, Vec3f source) {
    Metrics m;
    m.total = volume.cells.size();
    std::map<std::pair<int, int>, int> tops;
    std::array<float, 8> sectorHeights{};
    m.minHeight = 1.e9f;
    float sum = 0.f;
    for (auto const& c : volume.cells) {
        if (densityAt(volume, c.voxel) == 0) continue;
        ++m.active;
        Vec3f p = cellCenter(c.voxel, volume.config.cellSize);
        float dx = p.x - source.x, dz = p.z - source.z;
        float r = std::hypot(dx, dz);
        m.radius = std::max(m.radius, r);
        int sector = int(std::floor((std::atan2(dz, dx) + 3.14159265f) / (2.f * 3.14159265f) * 8.f)) & 7;
        float top = p.y + volume.config.cellSize * .5f;
        sectorHeights[sector] = std::max(sectorHeights[sector], top);
        float bottom = p.y - volume.config.cellSize * .5f;
        m.maxHeight = std::max(m.maxHeight, top);
        m.minHeight = std::min(m.minHeight, bottom);
        sum += p.y;
        if (p.y < 2.f) ++m.near;
        else if (p.y < 3.f) ++m.middle;
        else ++m.upper;
        auto key = std::make_pair(c.voxel.x, c.voxel.z);
        auto it = tops.find(key);
        if (it == tops.end()) tops.emplace(key, c.voxel.y);
        else it->second = std::max(it->second, c.voxel.y);
    }
    m.meanHeight = m.active ? sum / float(m.active) : 0.f;
    std::set<int> distinctTops;
    int maxTop = -999999;
    for (auto const& [key, y] : tops) {
        distinctTops.insert(y);
        maxTop = std::max(maxTop, y);
    }
    for (auto const& [key, y] : tops)
        if (y == maxTop) ++m.peakColumns;
    m.columns = int(tops.size());
    m.topKinds = int(distinctTops.size());
    float lo = 1.e9f, hi = 0.f;
    for (float h : sectorHeights) {
        if (h <= 0.f) continue;
        lo = std::min(lo, h);
        hi = std::max(hi, h);
    }
    if (hi > 0.f) m.sectorSpread = hi - lo;
    return m;
}

static std::size_t denseCount(Volume const& v) {
    std::size_t n = 0;
    for (auto const& c : v.cells)
        if (c.emergeTicks == 0 && c.density > 0) ++n;
    return n;
}

int main() {
    Config cfg;
    assert(cfg.height == 5.f && cfg.radius == 6.f && cfg.maxCells == 4096);

    // Flat ground: full effective height above the surface, then broad near-ground
    // coverage with a lobed, tapering top instead of a cylinder or pyramid.
    Volume flat;
    auto ground = [](Voxel p) { return p.y < 0; };
    assert(spawn(flat, 1, 0, {.25f, .25f, .25f}, Mode::Fixed, cfg, ground));
    assert(flat.grounded);
    auto m0 = measure(flat, {.25f, .25f, .25f});
    step(flat, 10);
    auto m10 = measure(flat, {.25f, .25f, .25f});
    step(flat, 10);
    auto m20 = measure(flat, {.25f, .25f, .25f});
    step(flat, 20);
    auto m40 = measure(flat, {.25f, .25f, .25f});
    assert(m0.active == 1 && m0.radius == 0.f);
    assert(m10.active > m0.active && m10.radius > 1.5f && m10.maxHeight > 1.f);
    assert(m20.radius > m10.radius && m20.maxHeight > m10.maxHeight);
    assert(m40.radius >= 5.75f && m40.radius <= 6.01f);
    assert(m40.maxHeight >= 4.9f && m40.maxHeight <= 5.01f);
    assert(m40.minHeight >= 0.f);
    assert(m40.active > 1800 && m40.active < cfg.maxCells);
    assert(m40.near > m40.upper && m40.upper > 0);
    assert(m40.topKinds >= 7 && m40.columns > 300);
    assert(m40.peakColumns > 1 && m40.peakColumns < m40.columns / 10);
    assert(m40.sectorSpread >= 1.f);
    std::printf("flat t0=%.2f t10=%.2f t20=%.2f t40=%.2f active=%zu height=%.2f near=%zu upper=%zu topKinds=%d spread=%.2f\n",
                m0.radius, m10.radius, m20.radius, m40.radius, m40.active, m40.maxHeight, m40.near, m40.upper,
                m40.topKinds, m40.sectorSpread);

    // Side and diagonal height profiles taper continuously from the tall core to
    // the ground edge, with wide notches and no flat top / vertical side wall.
    auto heightAt = [&](int x, int z) {
        float best = 0.f;
        for (auto const& c : flat.cells) {
            if (c.voxel.x != x || c.voxel.z != z || densityAt(flat, c.voxel) == 0) continue;
            best = std::max(best, cellCenter(c.voxel, cfg.cellSize).y + cfg.cellSize * .5f);
        }
        return best;
    };
    float const core = heightAt(0, 0);
    float const edge = heightAt(12, 0);
    assert(core >= 4.f && core <= 5.01f);
    assert(edge >= .49f && edge <= 1.01f);
    assert(core - edge >= 3.5f);
    for (int i = 1; i <= 12; ++i) {
        float side = heightAt(i, 0);
        float previous = heightAt(i - 1, 0);
        assert(side <= previous + .01f);
    }
    for (int i = 1; i <= 8; ++i) {
        float diagonal = heightAt(i, i);
        float previous = heightAt(i - 1, i - 1);
        assert(diagonal <= previous + .01f);
        assert(diagonal >= 0.f);
    }
    std::printf("profile core=%.1f side=[", core);
    for (int i = 0; i <= 12; ++i) std::printf("%s%.1f", i ? "," : "", heightAt(i, 0));
    std::printf("] diag=[");
    for (int i = 0; i <= 8; ++i) std::printf("%s%.1f", i ? "," : "", heightAt(i, i));
    std::printf("]\n");

    // A descending staircase lets smoke roll down onto lower steps.
    {
        auto stair = [](Voxel p) {
            int floor = p.x <= 0 ? 0 : -((p.x + 1) / 2);
            return p.y < floor;
        };
        Volume steps;
        assert(spawn(steps, 10, 0, {.25f, .25f, .25f}, Mode::Fixed, cfg, stair));
        step(steps, cfg.spreadTicks);
        std::size_t lowSteps = 0;
        for (auto const& c : steps.cells) {
            if (c.voxel.x > 0 && c.voxel.y < 0 && densityAt(steps, c.voxel) > 0) ++lowSteps;
        }
        assert(lowSteps > 20);
        std::printf("stairs low_cells=%zu\n", lowSteps);
    }

    // Airborne smoke keeps downward coverage and spans the configured 5 blocks.
    Volume air;
    assert(spawn(air, 2, 0, {.25f, .25f, .25f}, Mode::Fixed, cfg, [](Voxel) { return false; }));
    assert(!air.grounded && air.cells.size() < cfg.maxCells);
    int airMin = 999, airMax = -999;
    for (auto const& c : air.cells) {
        airMin = std::min(airMin, c.voxel.y);
        airMax = std::max(airMax, c.voxel.y);
    }
    assert(airMin < 0 && airMax > 0 && (airMax - airMin + 1) * cfg.cellSize <= cfg.height + .01f);
    // A far signed jump must not overflow dx*dx+dz*dz.
    assert(!insideDomain(cfg, {0.f, 0.f, 0.f}, {2147483647, 0, -2147483648}, false));
    assert(!insideDomain(cfg, {100.f, 0.f, 100.f}, {-2147483647, 0, 2147483647}, true));

    // Walls and a low ceiling block the real callback cells without changing the dome rule.
    Volume wall;
    assert(spawn(wall, 3, 0, {.25f, .25f, .25f}, Mode::Fixed, cfg,
                 [](Voxel p) { return p.y < 0 || p.x >= 6; }));
    for (auto const& c : wall.cells) assert(c.voxel.x < 6);
    step(wall, cfg.spreadTicks);
    auto wallMetrics = measure(wall, {.25f, .25f, .25f});
    assert(wallMetrics.radius > 3.f && wallMetrics.radius < 6.01f);

    Volume ceiling;
    assert(spawn(ceiling, 4, 0, {.25f, .25f, .25f}, Mode::Fixed, cfg,
                 [](Voxel p) { return p.y < 0 || p.y >= 5; }));
    for (auto const& c : ceiling.cells) assert(c.voxel.y < 5);
    step(ceiling, cfg.spreadTicks);
    auto ceilingMetrics = measure(ceiling, {.25f, .25f, .25f});
    assert(ceilingMetrics.maxHeight <= 2.51f && ceilingMetrics.radius >= 5.5f);
    std::printf("wall radius=%.2f ceiling radius=%.2f height=%.2f\n", wallMetrics.radius, ceilingMetrics.radius,
                ceilingMetrics.maxHeight);

    // M18 follow: mid-air -> ground origin already occupied, short roll, turn back,
    // and stationary calls must not rescan/rebuild the cloud.
    Config followCfg = cfg;
    followCfg.radius = 4.f;
    followCfg.height = 5.f;
    followCfg.maxCells = 2048;
    followCfg.spreadTicks = 24;
    followCfg.fadeTicks = 24;
    auto followGround = [](Voxel p) { return p.y < 0; };
    Volume follow;
    assert(spawn(follow, 5, 0, {.25f, 3.25f, .25f}, Mode::Follow, followCfg, followGround, 88));
    assert(!follow.grounded);
    {
        std::unordered_set<Voxel, VoxelHash> before;
        for (auto const& c : follow.cells) before.insert(c.voxel);
        std::size_t denseBefore = denseCount(follow);
        std::vector<Cell> patches;
        assert(moveSource(follow, {.25f, 1.25f, .25f}, followGround, 88, &patches));
        assert(follow.grounded && follow.has({0, 2, 0}));
        std::size_t newCells = 0, newInstant = 0, detachedPatches = 0;
        for (auto const& c : patches) {
            if (c.detached()) {
                ++detachedPatches;
                continue;
            }
            if (!before.contains(c.voxel)) {
                ++newCells;
                if (c.emergeTicks == 0) ++newInstant;
            }
        }
        assert(newCells > 0 && newInstant == 0);
        assert(denseCount(follow) <= denseBefore + 1);
        step(follow, followCfg.spreadTicks);
        assert(denseCount(follow) > denseBefore);
        assert(newCells > 0 && detachedPatches > 0);
    }
    // Short roll two cells into an already covered origin must add a new leading edge.
    {
        step(follow, followCfg.spreadTicks);
        std::unordered_set<Voxel, VoxelHash> before;
        for (auto const& c : follow.cells) before.insert(c.voxel);
        std::vector<Cell> patches;
        Vec3f old = follow.source;
        assert(moveSource(follow, {old.x + 1.f, old.y, old.z}, followGround, 88, &patches));
        bool added = false;
        for (auto const& c : patches)
            if (!c.detached() && !c.deleted() && !before.contains(c.voxel)) added = true;
        assert(added);
        // Turn back: detached trailing cells become attached again.
        std::vector<Cell> backPatches;
        assert(moveSource(follow, old, followGround, 88, &backPatches));
        bool reattached = false;
        for (auto const& c : backPatches)
            if (!c.detached() && !c.deleted() && before.contains(c.voxel)) reattached = true;
        assert(reattached);
        // Stationary calls are no-ops and do not touch cells.
        std::size_t const size = follow.cells.size();
        std::vector<Cell> quiet;
        assert(!moveSource(follow, old, followGround, 88, &quiet));
        assert(quiet.empty() && follow.cells.size() == size);
        // Sub-voxel movement updates the source without scanning thousands of cells/AABBs.
        Vec3f micro = old;
        micro.x += .05f;
        std::vector<Cell> microPatches;
        assert(moveSource(follow, micro, followGround, 88, &microPatches));
        assert(microPatches.empty() && follow.cells.size() == size);
    }

    // Full default budget (6 / 5 / 4096): rolling >4 blocks in mid-air must never
    // starve the live source behind detached cells or collapse to a low stub.
    {
        Volume rolling;
        auto airGround = [](Voxel p) { return p.y < 0; };
        assert(spawn(rolling, 7, 0, {.25f, 4.25f, .25f}, Mode::Follow, cfg, airGround, 90));
        float x = .25f;
        for (int i = 0; i < 12; ++i) {
            x += .5f;
            std::vector<Cell> movedPatches;
            assert(moveSource(rolling, {x, 4.25f, .25f}, airGround, 90, &movedPatches));
            assert(rolling.cells.size() <= cfg.maxCells);
            auto origin = toVoxel(rolling.source, cfg.cellSize);
            auto const* root = rolling.findCell(origin);
            assert(root && !root->detached() && root->density > 0);
            step(rolling, 1);
        }
        step(rolling, cfg.spreadTicks);
        assert(rolling.cells.size() <= cfg.maxCells);
        int attached = 0, detached = 0;
        float minY = 999.f, maxY = -999.f, maxR = 0.f;
        for (auto const& c : rolling.cells) {
            if (c.detached()) {
                ++detached;
                continue;
            }
            if (!densityAt(rolling, c.voxel)) continue;
            ++attached;
            Vec3f p = cellCenter(c.voxel, cfg.cellSize);
            minY = std::min(minY, p.y);
            maxY = std::max(maxY, p.y);
            maxR = std::max(maxR, std::hypot(p.x - rolling.source.x, p.z - rolling.source.z));
        }
        assert(attached > 1900 && attached + detached <= int(cfg.maxCells));
        assert(minY < rolling.source.y - 1.5f && maxY > rolling.source.y + 1.5f);
        assert(maxR > 5.f && maxR <= 6.01f);
        std::printf("rolling x=%.2f size=%zu attached=%d detached=%d y=[%.2f,%.2f] r=%.2f\n", x,
                    rolling.cells.size(), attached, detached, minY, maxY, maxR);
    }

    // Moving a follow source toward a wall never tunnels new cells past it.
    {
        Config fenceCfg = cfg;
        fenceCfg.radius = 4.f;
        fenceCfg.maxCells = 2048;
        Volume fenced;
        auto walled = [](Voxel p) { return p.y < 0 || p.x >= 6; };
        assert(spawn(fenced, 8, 0, {.25f, 1.25f, .25f}, Mode::Follow, fenceCfg, walled, 95));
        step(fenced, fenceCfg.spreadTicks);
        std::vector<Cell> wallPatches;
        assert(moveSource(fenced, {1.25f, 1.25f, .25f}, walled, 95, &wallPatches));
        step(fenced, fenceCfg.spreadTicks);
        for (auto const& c : fenced.cells) assert(c.voxel.x < 6);
        assert(fenced.has(toVoxel(fenced.source, fenced.config.cellSize)));
    }

    // Terrain opening refills, closing emits canonical Deleted patches.
    Config openCfg = cfg;
    openCfg.radius = 2.f;
    openCfg.height = 2.f;
    openCfg.maxCells = 512;
    Volume opened;
    auto wallOpen = [](Voxel p) { return p.y < 0 || p.x >= 1; };
    assert(spawn(opened, 6, 0, {.25f, .25f, .25f}, Mode::Fixed, openCfg, wallOpen));
    assert(!opened.has({1, 0, 0}));
    std::array<Voxel, 1> changed{Voxel{1, 0, 0}};
    std::vector<Cell> patches;
    assert(updateTerrain(opened, changed, [](Voxel p) { return p.y < 0; }, &patches) > 0);
    assert(opened.has({1, 0, 0}));
    patches.clear();
    assert(updateTerrain(opened, changed, [](Voxel) { return true; }, &patches) > 0);
    assert(!patches.empty() && patches.front().flags == Deleted && validCellRecord(patches.front(), openCfg));

    // World wrapper does not re-broadcast or re-scan stationary followers.
    World world(followCfg);
    auto followId = world.create(0, {.25f, 1.25f, .25f}, Mode::Follow, followCfg, followGround, 91);
    assert(followId != 0);
    [[maybe_unused]] auto created = world.takeChanges();
    assert(!world.moveSource(followId, {.25f, 1.25f, .25f}, followGround, 91));
    auto none = world.takeChanges();
    assert(none.empty() && world.find(followId)->revision == 1);

    // A throwing terrain callback must propagate rather than terminate inside a noexcept probe.
    {
        struct ThrowingProbe {
            mutable int calls = 0;
            bool operator()(Voxel) const {
                if (++calls > 1) throw 7;
                return false;
            }
        };
        bool caught = false;
        try {
            Volume throwing;
            (void)spawn(throwing, 9, 0, {.25f, .25f, .25f}, Mode::Fixed, cfg, ThrowingProbe{});
        } catch (int value) {
            caught = value == 7;
        }
        assert(caught);
    }

    std::puts("PASS: smoke dome shape, ground bias, walls, ceiling, follow roll/landing/reattach and opening");
}
