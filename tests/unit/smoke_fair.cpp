// SPDX-License-Identifier: GPL-3.0-only
#include "SmokeRender.h"
#include "state/Smoke.h"
#include "state/SmokeReplica.h"
#include <algorithm>
#include <array>
#include <cassert>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <set>
#include <span>
#include <tuple>
#include <vector>

namespace {
using namespace bt;

smoke::Volume cellCloud(std::uint32_t id, int vx, int vy, int vz, std::uint8_t density = 255) {
    smoke::Volume v;
    v.id = id;
    v.session = 7;
    v.revision = 1;
    v.dimension = 0;
    v.config.cellSize = .5f;
    v.config.radius = .5f;
    v.config.height = .5f;
    v.config.maxCells = 4096;
    v.config.durationTicks = 400;
    v.config.spreadTicks = 0;
    v.config.fadeTicks = 60;
    v.source = {float(vx) * .5f + .25f, float(vy) * .5f + .25f, float(vz) * .5f + .25f};
    smoke::Cell c{};
    c.voxel = {vx, vy, vz};
    c.density = density;
    c.regrowTarget = density;
    v.cells.push_back(c);
    smoke::rebuildIndex(v);
    return v;
}

smoke::Volume cubeCloud(std::uint32_t id, int radius = 2, std::uint8_t density = 255) {
    smoke::Volume v;
    v.id = id;
    v.session = 7;
    v.revision = 1;
    v.dimension = 0;
    v.config.cellSize = .5f;
    v.config.radius = std::max(.5f, radius * .5f);
    v.config.height = std::max(.5f, radius * .5f);
    v.config.maxCells = 4096;
    v.config.durationTicks = 400;
    v.config.spreadTicks = 0;
    v.config.fadeTicks = 60;
    v.source = {.25f, .25f, .25f};
    for (int x = -radius; x <= radius; ++x)
        for (int y = -radius; y <= radius; ++y)
            for (int z = -radius; z <= radius; ++z) {
                smoke::Cell c{};
                c.voxel = {x, y, z};
                c.density = density;
                c.regrowTarget = density;
                v.cells.push_back(c);
            }
    smoke::rebuildIndex(v);
    return v;
}

smoke::SnapshotHeader snapshotHeader(std::uint32_t session, std::int32_t dimension, std::uint32_t id,
                                     std::uint64_t sourceEntity, std::uint8_t flags = 0,
                                     std::uint16_t totalCells = 1, std::uint16_t chunkCount = 1,
                                     std::uint16_t chunkIndex = 0) {
    smoke::SnapshotHeader h{};
    h.sourceEntity = sourceEntity;
    h.session = session;
    h.volumeId = id;
    h.revision = 1;
    h.dimension = dimension;
    h.age = 0;
    h.durationTicks = 400;
    h.spreadTicks = 0;
    h.fadeTicks = 60;
    h.maxCells = 512;
    h.chunkIndex = chunkIndex;
    h.chunkCount = chunkCount;
    h.cellCount = chunkIndex + 1 < chunkCount ? smoke::SnapshotChunkCells
                                             : std::uint16_t(totalCells - chunkIndex * smoke::SnapshotChunkCells);
    h.totalCells = totalCells;
    h.sourceX = .25f;
    h.sourceY = .25f;
    h.sourceZ = .25f;
    h.cellSize = .5f;
    h.radius = .5f;
    h.height = .5f;
    h.mode = 0;
    h.flags = flags;
    return h;
}

smoke::Cell snapshotCell(int x, std::uint8_t density = 255) {
    smoke::Cell c{};
    c.voxel = {x, 0, 0};
    c.density = density;
    c.regrowTarget = density;
    return c;
}

smoke::ApplyResult applyOne(smoke::Replica& replica, std::uint32_t session, std::int32_t dimension,
                            std::uint32_t id, int x, std::uint8_t flags = 0) {
    auto h = snapshotHeader(session, dimension, id, 0, flags);
    auto cell = snapshotCell(x);
    return replica.applySnapshot(h, std::span<smoke::Cell const>(&cell, 1));
}

void fairViewDistanceAndQuality() {
    using namespace smokeview;
    assert(viewDistanceForQuality(0) == viewDistanceForQuality(1));
    assert(viewDistanceForQuality(1) == viewDistanceForQuality(2));
    assert(viewDistanceForQuality(0) >= 56.f);
    assert(budgetForQuality(0, false) == 64 && budgetForQuality(1, false) == 112 &&
           budgetForQuality(2, false) == 144 && budgetForQuality(2, true) == 64);

    std::vector<smoke::Volume> volumes;
    volumes.reserve(32);
    for (int i = 0; i < 32; ++i)
        volumes.push_back(cellCloud(std::uint32_t(i + 1), i * 4, 4, 0, 255));
    // A same-room cloud far beyond the detail range is still covered by the
    // quality-independent core layer.
    volumes.push_back(cellCloud(99, 320, 4, 0, 255));
    smoke::Vec3f eye{31.f, 2.25f, 15.25f};

    std::vector<std::tuple<std::uint32_t, std::uint8_t, int, float, float, float>> referenceCore;
    for (int q = 0; q <= 2; ++q) {
        SampleOptions opts{q, 17, 0, viewDistanceForQuality(q)};
        auto picks = sample(volumes, 0, eye, opts);
        std::set<std::uint32_t> coreVolumes;
        std::size_t coreCount = 0, detailCount = 0;
        std::vector<std::tuple<std::uint32_t, std::uint8_t, int, float, float, float>> core;
        for (auto const& s : picks) {
            if (s.core) {
                ++coreCount;
                assert(s.coverage == 1.f);
                coreVolumes.insert(s.volumeId);
                core.emplace_back(s.volumeId, s.density, int(s.form), s.at.x, s.at.y, s.at.z);
            } else {
                ++detailCount;
            }
        }
        assert(coreCount == 33 && coreVolumes.size() == 33 && detailCount == 0);
        std::sort(core.begin(), core.end());
        if (q == 0) referenceCore = core;
        else assert(core == referenceCore);

        // A real detail budget never reduces the guaranteed core set.
        opts.budget = budgetForQuality(q, false);
        auto withDetail = sample(volumes, 0, eye, opts);
        std::size_t withCore = 0, withDetailCount = 0;
        std::set<std::uint32_t> withCoreVolumes;
        for (auto const& s : withDetail) {
            if (s.core) {
                ++withCore;
                withCoreVolumes.insert(s.volumeId);
            } else {
                ++withDetailCount;
            }
        }
        assert(withCore == 33 && withCoreVolumes.size() == 33);
        assert(withDetailCount <= opts.budget);
    }
}

void coreContourHolesAndBackfill() {
    using namespace smokeview;
    auto cube = cubeCloud(50, 2);
    for (auto& cell : cube.cells) {
        if (cell.voxel.y == 1) {
            if (cell.voxel.x < 0) cell.density = 70;
            else if (cell.voxel.x > 0) cell.density = 255;
            else cell.density = 140;
            cell.regrowTarget = cell.density;
        } else {
            cell.density = cell.regrowTarget = 200;
        }
    }
    smoke::rebuildIndex(cube);
    smoke::Vec3f eye{5.f, 4.f, 5.f};
    std::vector<smoke::Volume> list{cube};
    auto picks = sample(list, 0, eye, {0, 33, 0, viewDistanceForQuality(0)});
    bool low = false, high = false;
    for (auto const& s : picks) {
        if (!s.core) continue;
        auto const* cell = cube.findCell(smoke::toVoxel(s.at, cube.config.cellSize));
        assert(cell && smoke::effectiveDensity(cube, *cell) > 0);
        low |= s.density <= 70;
        high |= s.density >= 255;
    }
    assert(low && high);

    // Held openings contribute no core anchors, while their rims/refill stay
    // represented by authoritative cells.
    auto cut = cubeCloud(51, 2);
    assert(smoke::carveRay(cut, {-3.f, .25f, .25f}, {3.f, .25f, .25f}, .46f, 12, 8) > 0);
    auto cutPicks = sample(std::span<smoke::Volume const>(&cut, 1), 0, eye,
                           {0, 35, 0, viewDistanceForQuality(0)});
    assert(!cutPicks.empty());
    for (auto const& s : cutPicks) {
        if (!s.core) continue;
        auto voxel = smoke::toVoxel(s.at, cut.config.cellSize);
        auto const* cell = cut.findCell(voxel);
        assert(cell && smoke::effectiveDensity(cut, *cell) > 0);
    }
    bool sawBackfill = false;
    for (int t = 0; t < 24 && !sawBackfill; ++t) {
        smoke::step(cut, 1);
        auto next = sample(std::span<smoke::Volume const>(&cut, 1), 0, eye,
                           {0, std::uint32_t(50 + t), 0, viewDistanceForQuality(0)});
        for (auto const& s : next) {
            if (!s.core) continue;
            auto const* cell = cut.findCell(smoke::toVoxel(s.at, cut.config.cellSize));
            if (cell && cell->regrowRemaining) sawBackfill = true;
        }
    }
    assert(sawBackfill);
}

void nearEyeSuppression() {
    using namespace smokeview;
    // Per-anchor suppression keeps the far side of an engulfing cloud; it
    // never skips the whole volume just because the eye sits in one voxel.
    auto engulf = cubeCloud(60, 3);
    std::vector<smoke::Volume> list{engulf};
    smoke::Vec3f eye{.25f, .25f, .25f};
    assert(smoke::densityAt(engulf, eye) > 0);
    for (int q = 0; q <= 2; ++q) {
        auto picks = sample(list, 0, eye, {q, 7, 64, viewDistanceForQuality(q)});
        bool hasCore = false;
        for (auto const& s : picks) {
            if (!s.core) continue;
            hasCore = true;
            assert(!coreNearEye(eye, s.at));
        }
        assert(hasCore);
        auto selected = selectEmissions(picks, eye, 7);
        std::size_t selectedNearDetail = 0;
        float farthestCore = 0.f;
        for (auto index : selected) {
            auto const& s = picks[index];
            if (s.core) {
                auto d = s.at - eye;
                farthestCore = std::max(farthestCore, std::sqrt(smoke::dot(d, d)));
            } else if (cameraCoverageScale(eye, s.at) < 1.f) {
                ++selectedNearDetail;
            }
        }
        assert(farthestCore > CoreNearEyeRadius);
        assert(selectedNearDetail <= MaxNearEyeDetailPerTick);
    }

    std::vector<Sample> synthetic;
    auto add = [&](float x, bool core) {
        Sample s;
        s.at = {x, 0.f, 0.f};
        s.density = 255;
        s.form = Form::Vortex;
        s.volumeId = 1;
        s.coverage = 100.f;
        s.core = core;
        synthetic.push_back(s);
    };
    add(0.1f, true);
    add(2.f, true);
    for (int i = 0; i < 8; ++i) add(.2f + .1f * i, false);
    auto selected = selectEmissions(synthetic, {0, 0, 0}, 9);
    std::size_t selectedCore = 0, selectedNearDetail = 0;
    for (auto index : selected) {
        auto const& s = synthetic[index];
        if (s.core) {
            ++selectedCore;
            assert(!coreNearEye({0, 0, 0}, s.at));
        } else if (cameraCoverageScale({0, 0, 0}, s.at) < 1.f) {
            ++selectedNearDetail;
        }
    }
    assert(selectedCore == 1 && selectedNearDetail <= MaxNearEyeDetailPerTick);
    assert(coreNearEye({0, 0, 0}, {.5f, 0, 0}));
}

void eyeJustInsideSmokeKeepsFarCore() {
    using namespace smokeview;
    auto cloud = cubeCloud(61, 4);
    std::vector<smoke::Volume> list{cloud};
    // The eye sits in the leftmost occupied voxel, just inside the cloud edge.
    smoke::Vec3f eye{-1.75f, .25f, .25f};
    assert(smoke::densityAt(cloud, eye) > 0);
    std::vector<std::tuple<std::uint32_t, std::uint8_t, int, float, float, float>> reference;
    for (int q = 0; q <= 2; ++q) {
        auto picks = sample(list, 0, eye, {q, 33, 0, viewDistanceForQuality(q)});
        assert(!picks.empty());
        std::vector<std::tuple<std::uint32_t, std::uint8_t, int, float, float, float>> core;
        float farthest = 0.f;
        bool farSide = false;
        for (auto const& s : picks) {
            assert(s.core);
            assert(!coreNearEye(eye, s.at));
            farSide |= s.at.x > eye.x + 2.f;
            auto delta = s.at - eye;
            farthest = std::max(farthest, std::sqrt(smoke::dot(delta, delta)));
            core.emplace_back(s.volumeId, s.density, int(s.form), s.at.x, s.at.y, s.at.z);
        }
        assert(farSide && farthest > 3.f);
        bool selectedFar = false;
        for (std::uint32_t tick = 33; tick < 40; ++tick) {
            auto selected = selectEmissions(picks, eye, tick);
            assert(!selected.empty());
            for (auto index : selected) {
                assert(picks[index].core);
                assert(!coreNearEye(eye, picks[index].at));
                selectedFar |= picks[index].at.x > eye.x + 2.f;
            }
        }
        assert(selectedFar);
        std::sort(core.begin(), core.end());
        if (q == 0) reference = core;
        else assert(core == reference);
    }
}

void coreRotationContinuity() {
    using namespace smokeview;
    auto cloud = cubeCloud(62, 4);
    std::vector<smoke::Volume> list{cloud};
    smoke::Vec3f eye{40.f, 30.f, 30.f};
    auto picks = sample(list, 0, eye, {2, 1, 0, viewDistanceForQuality(2)});
    std::size_t coreCount = 0;
    for (auto const& s : picks) coreCount += s.core ? 1 : 0;
    assert(coreCount >= 24);
    std::vector<std::vector<std::uint32_t>> emittedAt(picks.size());
    for (std::uint32_t tick = 0; tick < 15; ++tick) {
        auto selected = selectEmissions(picks, eye, tick);
        assert(!selected.empty());
        for (auto index : selected) emittedAt[index].push_back(tick);
        std::size_t selectedCore = 0;
        for (auto index : selected)
            if (picks[index].core) ++selectedCore;
        assert(selectedCore > 0 && selectedCore < coreCount);
    }
    for (std::size_t i = 0; i < picks.size(); ++i) {
        if (!picks[i].core) continue;
        auto const& ticks = emittedAt[i];
        assert(!ticks.empty());
        std::uint32_t const cadence = picks[i].form == Form::Vortex ? VortexCoreRotationTicks : CoreRotationTicks;
        assert(ticks.front() < cadence);
        for (std::size_t k = 1; k < ticks.size(); ++k)
            assert(ticks[k] - ticks[k - 1] <= cadence);
        assert(14u - ticks.back() < cadence);
        assert(ticks.back() - ticks.front() >= 6);
    }
}

void farCoreFloor() {
    using namespace smokeview;
    std::vector<smoke::Volume> volumes;
    volumes.reserve(32);
    for (int i = 0; i < 32; ++i)
        volumes.push_back(cellCloud(std::uint32_t(100 + i), 200 + i * 4, 4, 0, 255));
    smoke::Vec3f eye{0.f, 0.f, 0.f};
    std::vector<std::tuple<std::uint32_t, std::uint8_t, int, float, float, float>> reference;
    for (int q = 0; q <= 2; ++q) {
        auto picks = sample(volumes, 0, eye, {q, 21, 0, viewDistanceForQuality(q)});
        std::set<std::uint32_t> ids;
        std::vector<std::tuple<std::uint32_t, std::uint8_t, int, float, float, float>> core;
        for (auto const& s : picks) {
            assert(s.core);
            assert(s.volumeId >= 100 && s.volumeId < 132);
            auto center = smoke::cellCenter(smoke::toVoxel(s.at, .5f), .5f);
            float dx = center.x - eye.x, dz = center.z - eye.z;
            assert(dx * dx + dz * dz > 96.f * 96.f);
            ids.insert(s.volumeId);
            core.emplace_back(s.volumeId, s.density, int(s.form), s.at.x, s.at.y, s.at.z);
        }
        assert(ids.size() == 32);
        std::sort(core.begin(), core.end());
        if (q == 0) reference = core;
        else assert(core == reference);
    }
}

void wideCloudCoreCoverage() {
    using namespace smokeview;
    smoke::Volume wide;
    wide.id = 120;
    wide.session = 7;
    wide.revision = 1;
    wide.dimension = 0;
    wide.config.cellSize = .5f;
    wide.config.radius = 6.f;
    wide.config.height = 3.5f;
    wide.config.maxCells = 4096;
    wide.config.durationTicks = 400;
    wide.config.spreadTicks = 0;
    wide.config.fadeTicks = 60;
    wide.source = {0.f, 0.f, 0.f};
    for (int x = -12; x <= 11; ++x)
        for (int y = -3; y <= 3; ++y)
            for (int z = -12; z <= 11; ++z) {
                smoke::Cell c{};
                c.voxel = {x, y, z};
                c.density = x < -4 ? 60 : x > 4 ? 255 : 160;
                c.regrowTarget = c.density;
                wide.cells.push_back(c);
            }
    smoke::rebuildIndex(wide);
    std::vector<smoke::Volume> list{wide};
    smoke::Vec3f eye{140.f, 10.f, 0.f}; // >96 blocks away from the cloud
    std::vector<std::tuple<std::uint32_t, std::uint8_t, int, float, float, float>> reference;
    for (int q = 0; q <= 2; ++q) {
        auto picks = sample(list, 0, eye, {q, 41, 0, viewDistanceForQuality(q)});
        auto withBudget = sample(list, 0, eye, {q, 41, 64, viewDistanceForQuality(q)});
        std::vector<std::tuple<std::uint32_t, std::uint8_t, int, float, float, float>> core, coreWithBudget;
        float minX = 1e6f, maxX = -1e6f, minZ = 1e6f, maxZ = -1e6f;
        bool low = false, high = false;
        for (auto const& s : picks) {
            if (!s.core) continue;
            core.emplace_back(s.volumeId, s.density, int(s.form), s.at.x, s.at.y, s.at.z);
            minX = std::min(minX, s.at.x);
            maxX = std::max(maxX, s.at.x);
            minZ = std::min(minZ, s.at.z);
            maxZ = std::max(maxZ, s.at.z);
            low |= s.density <= 60;
            high |= s.density >= 255;
        }
        for (auto const& s : withBudget)
            if (s.core)
                coreWithBudget.emplace_back(s.volumeId, s.density, int(s.form), s.at.x, s.at.y, s.at.z);
        std::sort(core.begin(), core.end());
        std::sort(coreWithBudget.begin(), coreWithBudget.end());
        assert(core.size() >= 24 && core.size() <= MaxCoreSamplesPerVolume);
        assert(coreWithBudget == core);
        assert(maxX - minX >= 8.f && maxZ - minZ >= 8.f);
        assert(low && high);
        if (q == 0) reference = core;
        else assert(core == reference);
    }
}

void renderStress() {
    using namespace smokeview;
    auto boxCloud = [](std::uint32_t id, int vx, int vy, int vz) {
        smoke::Volume v;
        v.id = id;
        v.session = 7;
        v.revision = 1;
        v.dimension = 0;
        v.config.cellSize = .5f;
        v.config.radius = 8.f;
        v.config.height = 8.f;
        v.config.maxCells = 4096;
        v.config.durationTicks = 400;
        v.config.spreadTicks = 0;
        v.config.fadeTicks = 60;
        v.source = {float(vx) * .5f + 4.f, float(vy) * .5f + 4.f, float(vz) * .5f + 4.f};
        v.cells.reserve(4096);
        for (int x = 0; x < 16; ++x)
            for (int y = 0; y < 16; ++y)
                for (int z = 0; z < 16; ++z) {
                    smoke::Cell c{};
                    c.voxel = {vx + x, vy + y, vz + z};
                    c.density = 255;
                    c.regrowTarget = 255;
                    v.cells.push_back(c);
                }
        smoke::rebuildIndex(v);
        return v;
    };

    std::vector<smoke::Volume> far;
    far.reserve(32);
    for (int i = 0; i < 32; ++i)
        far.push_back(boxCloud(std::uint32_t(200 + i), 200 + (i % 8) * 40, (i / 8) * 40, 0));
    std::vector<smoke::Volume> near;
    near.reserve(32);
    for (int i = 0; i < 32; ++i)
        near.push_back(boxCloud(std::uint32_t(300 + i), 0, 0, 0));
    smoke::Vec3f farEye{0.f, 0.f, 0.f};
    smoke::Vec3f nearEye{4.f, 4.f, 4.f};

    struct BenchResult {
        double ms = 0.0;
        std::size_t picks = 0;
        std::size_t coreVolumes = 0;
        std::size_t detail = 0;
        std::size_t emitted = 0;
    };
    auto bench = [](auto const& volumes, smoke::Vec3f eye, std::uint32_t budget, int quality, int rounds) {
        BenchResult result;
        for (int round = 0; round < rounds; ++round) {
            auto start = std::chrono::steady_clock::now();
            auto picks = sample(volumes, 0, eye,
                                {quality, std::uint32_t(100 + round), budget, viewDistanceForQuality(quality)});
            auto end = std::chrono::steady_clock::now();
            result.ms += std::chrono::duration<double, std::milli>(end - start).count();
            result.picks = picks.size();
            std::set<std::uint32_t> coreIds;
            std::size_t detail = 0;
            for (auto const& s : picks) {
                if (s.core) {
                    coreIds.insert(s.volumeId);
                    assert(!coreNearEye(eye, s.at));
                } else {
                    ++detail;
                }
            }
            assert(coreIds.size() == 32);
            assert(detail <= budget);
            result.coreVolumes = coreIds.size();
            result.detail = detail;
            auto selected = selectEmissions(picks, eye, std::uint32_t(100 + round));
            std::set<std::uint32_t> emittedCore;
            for (auto index : selected) {
                if (picks[index].core) emittedCore.insert(picks[index].volumeId);
            }
            assert(emittedCore.size() == 32);
            result.emitted = selected.size();
        }
        result.ms /= double(rounds);
        return result;
    };
    auto far0 = bench(far, farEye, 0, 2, 12);
    auto near0 = bench(near, nearEye, 0, 2, 12);
    auto near144 = bench(near, nearEye, 144, 2, 6);
    std::printf("smoke fair stress far0 32x4096: %.3f ms/round, picks=%zu emitted=%zu\n", far0.ms,
                far0.picks, far0.emitted);
    std::printf("smoke fair stress near0 32x4096: %.3f ms/round, picks=%zu emitted=%zu\n", near0.ms,
                near0.picks, near0.emitted);
    std::printf("smoke fair stress near144 32x4096: %.3f ms/round, picks=%zu detail=%zu emitted=%zu\n",
                near144.ms, near144.picks, near144.detail, near144.emitted);
    assert(far0.coreVolumes == 32 && near0.coreVolumes == 32 && near144.coreVolumes == 32);
    assert(far0.detail == 0 && near0.detail == 0);
    assert(near144.detail > 0 && near144.detail <= 144);
    assert(far0.emitted < 32 * MaxCoreSamplesPerVolume / 2);
    assert(near0.emitted < 32 * MaxCoreSamplesPerVolume / 2);
    assert(near144.emitted < 32 * MaxCoreSamplesPerVolume);
    // Far basic path must stay clearly cheaper than the old full 32-cloud
    // detail pass; near 0-budget must skip detail entirely.
    assert(far0.ms < 20.0);
    assert(near0.ms < 25.0);
    assert(near144.ms < 80.0);
}

void streamEpochGate() {
    using Gate = smoke::StreamEpochGate;
    Gate gate;
    assert(gate.current == 0);
    assert(gate.observe(0) == Gate::Decision::Accept);
    assert(gate.observe(3) == Gate::Decision::Reset && gate.current == 3);
    assert(gate.observe(3) == Gate::Decision::Accept);
    assert(gate.observe(2) == Gate::Decision::Drop && gate.current == 3);
    assert(gate.observe(0) == Gate::Decision::Drop);
    assert(gate.observe(7) == Gate::Decision::Reset && gate.current == 7);
    gate.clear();
    assert(gate.current == 0 && gate.observe(0) == Gate::Decision::Accept);
    assert(gate.observe(UINT32_MAX) == Gate::Decision::Reset);
    assert(gate.observe(1) == Gate::Decision::Reset);
    assert(gate.observe(UINT32_MAX) == Gate::Decision::Drop);
    gate.clear();

    smoke::SnapshotHeader snapshot{};
    smoke::DeltaHeader delta{};
    smoke::EventHeader event{};
    smoke::RemoveHeader remove{};
    assert(snapshot.streamEpoch == 0 && delta.streamEpoch == 0 && event.streamEpoch == 0 &&
           remove.streamEpoch == 0);
    snapshot.streamEpoch = 3;
    delta.streamEpoch = 4;
    event.streamEpoch = 5;
    remove.streamEpoch = 6;
    assert(snapshot.streamEpoch == 3 && delta.streamEpoch == 4 && event.streamEpoch == 5 &&
           remove.streamEpoch == 6);

    // A new epoch in the same session/dimension resets the replica first and
    // rejects late old-epoch packets instead of reviving the previous room.
    smoke::Replica replica;
    replica.reset(7, 0);
    auto oldHeader = snapshotHeader(7, 0, 1, 0);
    oldHeader.streamEpoch = 2;
    auto oldCell = snapshotCell(0);
    assert(gate.observe(oldHeader.streamEpoch) == Gate::Decision::Reset);
    replica.reset(7, 0);
    assert(replica.applySnapshot(oldHeader, std::span<smoke::Cell const>(&oldCell, 1)) ==
           smoke::ApplyResult::Applied);
    auto newHeader = snapshotHeader(7, 0, 2, 0);
    newHeader.streamEpoch = 3;
    auto newCell = snapshotCell(4);
    assert(gate.observe(newHeader.streamEpoch) == Gate::Decision::Reset);
    replica.reset(7, 0);
    assert(replica.applySnapshot(newHeader, std::span<smoke::Cell const>(&newCell, 1)) ==
           smoke::ApplyResult::Applied);
    auto lateOld = snapshotHeader(7, 0, 3, 0);
    lateOld.streamEpoch = 2;
    if (gate.observe(lateOld.streamEpoch) != Gate::Decision::Drop) assert(false);
    assert(replica.find(3) == nullptr && replica.find(2) != nullptr && replica.find(1) == nullptr);
}

void roomCapacityAndCustomParticles() {
    using namespace smokeview;
    smoke::Replica replica;
    replica.reset(7, 0);
    for (int i = 0; i < 32; ++i)
        assert(applyOne(replica, 7, 0, std::uint32_t(i + 1), i * 2) == smoke::ApplyResult::Applied);
    assert(replica.volumes().size() == 32);
    assert(applyOne(replica, 7, 0, 33, 200) == smoke::ApplyResult::Invalid);
    assert(replica.volumes().size() == 32);

    // Completing multiple pending snapshots concurrently must not exceed the
    // 32-volume room cap either.
    smoke::Replica pendingCap;
    pendingCap.reset(7, 0);
    for (int i = 0; i < 31; ++i)
        assert(applyOne(pendingCap, 7, 0, std::uint32_t(i + 1), i) == smoke::ApplyResult::Applied);
    auto header = snapshotHeader(7, 0, 40, 0, 0, 201, 2, 0);
    std::vector<smoke::Cell> chunk0(200), chunk1(1);
    for (int i = 0; i < 200; ++i) chunk0[size_t(i)] = snapshotCell(i - 100);
    chunk1[0] = snapshotCell(101);
    auto header2 = snapshotHeader(7, 0, 41, 0, 0, 201, 2, 0);
    auto tail = snapshotHeader(7, 0, 40, 0, 0, 201, 2, 1);
    auto tail2 = snapshotHeader(7, 0, 41, 0, 0, 201, 2, 1);
    assert(header.valid() && tail.valid());
    assert(pendingCap.applySnapshot(header, chunk0) == smoke::ApplyResult::Staged);
    assert(pendingCap.applySnapshot(header2, chunk0) == smoke::ApplyResult::Staged);
    assert(pendingCap.applySnapshot(tail, chunk1) == smoke::ApplyResult::Applied);
    assert(pendingCap.applySnapshot(tail2, chunk1) == smoke::ApplyResult::Invalid);
    assert(pendingCap.volumes().size() == 32);

    // Room switch clears active and pending state and rejects old-context
    // packets. Custom-particle volumes remain authoritative for occlusion but
    // are not duplicated by the built-in seven-form sampler.
    replica.reset(8, 0);
    assert(replica.volumes().empty());
    assert(applyOne(replica, 7, 0, 1, 0) == smoke::ApplyResult::WrongContext);
    assert(applyOne(replica, 8, 0, 1, 0) == smoke::ApplyResult::Applied);
    replica.reset(8, 1);
    assert(applyOne(replica, 8, 0, 1, 0) == smoke::ApplyResult::WrongContext);
    assert(replica.volumes().empty());

    smoke::Replica mixed;
    mixed.reset(7, 0);
    auto custom = snapshotHeader(7, 0, 70, 0, smoke::CustomParticle);
    auto customCell = snapshotCell(0);
    assert(mixed.applySnapshot(custom, std::span<smoke::Cell const>(&customCell, 1)) ==
           smoke::ApplyResult::Applied);
    auto normal = snapshotHeader(7, 0, 71, 0, 0);
    auto normalCell = snapshotCell(6);
    assert(mixed.applySnapshot(normal, std::span<smoke::Cell const>(&normalCell, 1)) ==
           smoke::ApplyResult::Applied);
    assert(mixed.occluded({-.1f, .25f, .25f}, {.6f, .25f, .25f}, .25f));
    auto picks = sample(mixed.volumes(), 0, {3.f, 2.f, 3.f}, {2, 3, 64, SharedViewDistance});
    assert(!picks.empty());
    for (auto const& s : picks) assert(s.volumeId == 71);
}
} // namespace

int main() {
    fairViewDistanceAndQuality();
    farCoreFloor();
    wideCloudCoreCoverage();
    streamEpochGate();
    coreContourHolesAndBackfill();
    nearEyeSuppression();
    eyeJustInsideSmokeKeepsFarCore();
    coreRotationContinuity();
    roomCapacityAndCustomParticles();
    renderStress();
    std::puts("PASS: smoke fair core floor, shared quality distance, near-eye suppression, 32/room and room reset");
}
