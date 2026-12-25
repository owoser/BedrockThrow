// SPDX-License-Identifier: GPL-3.0-only
#include "state/Smoke.h"
#include "state/SmokeReplica.h"
#include "SmokeRender.h"
#include <algorithm>
#include <array>
#include <cassert>
#include <cmath>
#include <cstdio>
#include <set>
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
smoke::Volume plume() {
    smoke::Volume v;
    v.id = 12;
    v.session = 7;
    v.revision = 1;
    v.dimension = 0;
    v.source = {.25f, .25f, .25f};
    v.age = 40;
    v.config.cellSize = .5f;
    v.config.radius = 4.f;
    v.config.height = 5.f;
    v.config.maxCells = 4096;
    v.config.durationTicks = 400;
    v.config.spreadTicks = 80;
    v.config.fadeTicks = 60;
    for (int y = 0; y <= 9; ++y)
        for (int x = -8; x <= 8; ++x)
            for (int z = -8; z <= 8; ++z) {
                float dx = (x + .5f) * .5f - .25f;
                float dz = (z + .5f) * .5f - .25f;
                float r = 4.f * (.48f + .52f * (y / 9.f));
                if (dx * dx + dz * dz > r * r) continue;
                smoke::Cell c{};
                c.voxel = {x, y, z};
                c.density = 255;
                v.cells.push_back(c);
            }
    smoke::rebuildIndex(v);
    return v;
}

smokeview::SampleOptions options(int q, unsigned tick) {
    return {q, tick, smokeview::budgetForQuality(q, false), smokeview::viewDistanceForQuality(q)};
}
std::size_t detailCount(std::vector<smokeview::Sample> const& picks) {
    std::size_t n = 0;
    for (auto const& sample : picks)
        if (!sample.core) ++n;
    return n;
}
float recoveringPotential(smoke::World const& world, std::uint32_t id, smoke::Vec3f eye,
                          smokeview::SampleOptions const& opts) {
    auto const* volume = world.find(id);
    if (!volume) return 0.f;
    float total = 0.f;
    for (auto const& sample : smokeview::sample(world.volumes(), 0, eye, opts)) {
        if (sample.core) continue;
        auto const* cell = volume->findCell(smoke::toVoxel(sample.at, volume->config.cellSize));
        if (cell && cell->regrowRemaining)
            total += smokeview::emissionChance(sample) * sample.coverage;
    }
    return total;
}
void visualRegression() {
    using namespace smoke;
    using namespace smokeview;
    World original;
    auto id = original.create(0, {.25f, 1.25f, .25f}, Mode::Fixed, {}, [](Voxel p) { return p.y < 2; });
    assert(id);
    original.step(100);
    auto const& v = *original.find(id);
    Vec3f eye{.25f, 3.75f, 16.f};
    auto stairs = [](Voxel p) { return p.y < 2 + std::clamp((p.x + 6) / 2, 0, 5); };
    Volume stepped;
    assert(spawn(stepped, 102, 0, {.25f, 3.75f, .25f}, Mode::Fixed, {}, stairs));
    step(stepped, 100);

    for (int q = 0; q <= 2; ++q) {
        // Every anchor stays in its source voxel, including concave faces.
        // No double stamp at a crown, even when there is spare capacity.
        std::set<Voxel> seen;
        unsigned levels = 0, quadrants = 0;
        for (auto const& s : sample({&stepped, 1}, 0, eye, options(q, 200))) {
            auto p = toVoxel(s.at, .5f);
            assert(seen.insert(p).second && !stairs(p) && densityAt(stepped, p) > 0);
            quadrants |= 1u << ((p.x >= 0) + 2 * (p.z >= 0));
            if (!stepped.has(p + Voxel{0, -1, 0})) {
                assert(s.form == Form::Root || s.form == Form::Thin);
                levels |= (p.y <= 3) ? 1u : 2u;
            }
        }
        assert(levels == 3 && quadrants == 15);

        // A real 24-cell sweep changes only interior voxels in this scene.
        // Recreate it independently for each quality and collision box.
        for (Vec3f half : {Vec3f{.3f,.9f,.3f}, Vec3f{.45f,.68f,.45f}}) {
            auto w = original;
            auto sweep = w.disturbVolume(id, {-2,2,.25f}, {2,2,.25f}, half, .75f, 35, 0, 10,
                                         WakePatchBudgetPerVolume);
            assert(sweep.changed == 24 && sweep.maxReduction == 89);
            unsigned emitted = 0;
            for (unsigned t = 0; t <= 10; ++t) {
                auto picks = sample(w.volumes(), 0, eye, options(q, t + 101));
                for (unsigned i = 0; i < picks.size(); ++i) {
                    auto const& s = picks[i];
                    if (s.form != Form::Vortex) continue;
                    assert(t < 10);
                    auto* c = w.find(id)->findCell(toVoxel(s.at, .5f));
                    assert(c);
                    if (c->regrowRemaining && shouldEmit(s, t + 101, i)) ++emitted;
                }
                w.step();
            }
            assert(emitted >= 10);

            // Partial wake regrowth must move from thin to full in the same
            // direction as the authoritative density. The old inverted gain
            // made the wake thinnest immediately before snapping back.
            auto wake = original;
            auto wakeChanged = wake.disturbVolume(id, {-2, 2, .25f}, {2, 2, .25f}, half, .75f, 35,
                                                  0, 10, smoke::WakePatchBudgetPerVolume);
            assert(wakeChanged.changed > 0);
            auto wakeOptions = options(q, 555);
            float const start = recoveringPotential(wake, id, eye, wakeOptions);
            for (int n = 0; n < 5; ++n) wake.step();
            float const middle = recoveringPotential(wake, id, eye, wakeOptions);
            for (int n = 0; n < 4; ++n) wake.step();
            float const late = recoveringPotential(wake, id, eye, wakeOptions);
            assert(start > 0.f && middle > start * 1.15f && late > middle * 1.15f);
        }

        // No stamps in the held tunnel. Mist ramps up inside it and the rim
        // persists past the first refill tick, then disappears completely.
        auto cut = v;
        assert(carveRay(cut, {.25f,3.75f,8}, {.25f,3.75f,-8}, .5f, 12, 8) > 0);
        float early = 0, late = 0;
        for (unsigned t = 0; t <= 20; ++t) {
            unsigned rim = 0;
            for (auto const& s : sample({&cut, 1}, 0, eye, options(q, 100 + t))) {
                auto* c = cut.findCell(toVoxel(s.at, .5f));
                assert(c && effectiveDensity(cut, *c) == s.density && s.density);
                rim += s.form == Form::Vortex;
                if (c->regrowRemaining) {
                    assert(t > 12 && s.form == Form::Thin);
                    if (t == 13) early += s.coverage * emissionChance(s);
                    if (t == 19) late += s.coverage * emissionChance(s);
                }
            }
            if (t <= 15) assert(rim);
            if (t == 20) assert(!rim);
            step(cut);
        }
        assert(early > 0 && late > early * 4);

        auto count = [&](std::span<Volume const> clouds) {
            std::array<unsigned, 2> totals{};
            for (unsigned t = 1; t <= 32; ++t) {
                auto picks = sample(clouds, 0, {8, 6, 24}, options(q, t));
                assert(detailCount(picks) <= options(q, t).budget);
                assert(picks.size() > detailCount(picks));
                unsigned n = 0;
                for (unsigned i = 0; i < picks.size(); ++i) {
                    if (picks[i].core || !shouldEmit(picks[i], t, i)) continue;
                    ++n;
                    ++totals[picks[i].volumeId == id ? 0 : 1];
                }
                assert(n);
            }
            return totals;
        };
        auto full = count({&v, 1})[0];
        auto previous = full;
        std::array<Volume, 2> pair{v, v};
        auto& other = pair[1];
        other.id = id + 1;
        other.source.x += 14;
        for (auto& c : other.cells) c.voxel.x += 28;
        rebuildIndex(other);
        other.boundsDirty = true;
        for (auto density : {178, 140, 89, 26, 23}) {
            for (auto& c : other.cells) c.density = c.regrowTarget = std::uint8_t(density);
            auto faint = count({&other, 1})[1];
            assert(faint > 0 && faint < previous);
            if (density == 89) assert(faint * 3 > full);
            if (density == 26) {
                auto mixed = count(pair);
                assert(mixed[0] * 10 >= full * 9 && mixed[1] > 0 && mixed[1] < mixed[0] / 3);
            }
            previous = faint;
        }
    }

    // A real held opening displaces every dense billboard within two cells,
    // including diagonal neighbours. Those cells may only emit small vortex
    // fog pushed back into their own voxel.
    auto clearanceProbe = cloud(43, 2);
    assert(carveRay(clearanceProbe, {-2.f, .25f, .25f}, {2.f, .25f, .25f}, .5f, 12, 8) > 0);
    std::vector<Voxel> held;
    for (auto const& cell : clearanceProbe.cells)
        if (cell.holdTicks) held.push_back(cell.voxel);
    assert(!held.empty());
    int displaced = 0;
    for (unsigned t = 0; t < 4; ++t) {
        for (auto const& sample :
             smokeview::sample({&clearanceProbe, 1}, 0, {8.f, 2.f, 8.f}, options(2, 700 + t))) {
            auto const at = toVoxel(sample.at, .5f);
            bool nearHole = false;
            for (auto const& hole : held) {
                int dx = at.x - hole.x, dy = at.y - hole.y, dz = at.z - hole.z;
                if (dx * dx + dy * dy + dz * dz <= 4) {
                    nearHole = true;
                    break;
                }
            }
            if (!nearHole) continue;
            // The shared basic core layer is deliberately independent of the
            // expensive clearance field; detail rim billboards are the ones
            // displaced into Vortex.
            if (sample.core) {
                assert(densityAt(clearanceProbe, at) > 0);
                continue;
            }
            assert(sample.form == Form::Vortex);
            if (sample.coverage > 0.f) ++displaced;
        }
    }
    assert(displaced > 0);

    // Both the sparse and compact-grid clearance paths must push rim sprites
    // away from the hole. Keep the opening-to-solid ratio at one so this
    // specifically exercises the dense direct-neighbour path.
    auto rimAnchor = [&](int childX) {
        auto probe = cloud(45, 0);
        probe.cells.clear();
        Cell opening{};
        opening.voxel = {0, 0, 0};
        opening.holdTicks = 12;
        opening.regrowStart = 0;
        opening.regrowTarget = 255;
        Cell solid{};
        solid.voxel = {childX, 0, 0};
        solid.density = 255;
        solid.regrowTarget = 255;
        probe.cells = {opening, solid};
        rebuildIndex(probe);
        probe.boundsDirty = true;
        auto picks = smokeview::sample({&probe, 1}, 0, {3.f, 2.f, 3.f}, {2, 77, 64, 16.f});
        Sample const* rim = nullptr;
        for (auto const& sample : picks)
            if (!sample.core && sample.form == Form::Vortex) {
                rim = &sample;
                break;
            }
        assert(rim != nullptr);
        return rim->at.x;
    };
    assert(rimAnchor(1) > .75f);
    assert(rimAnchor(-1) < -.25f);

    // A weak held wake must not become a full-strength gouge. At 5% strength
    // regrowStart is retained, so clearance weight stays below the displacement
    // threshold and normal body sampling is preserved.
    auto weakWake = original;
    assert(weakWake
               .disturbVolume(id, {-2, 2, .25f}, {2, 2, .25f}, {.3f, .9f, .3f}, .75f, 5.f, 12, 8,
                              smoke::WakePatchBudgetPerVolume)
               .changed > 0);
    bool weakVortex = false;
    for (unsigned t = 0; t < 3; ++t)
        for (auto const& sample : smokeview::sample(weakWake.volumes(), 0, eye, options(2, 800 + t)))
            weakVortex |= sample.form == Form::Vortex;
    assert(!weakVortex);

    // Camera-proximate attenuation is smooth, bounded away from zero, and
    // still yields particles for a one-cell cloud at every quality tier.
    auto const closeScale = cameraCoverageScale({0, 0, 0}, {0, 0, 0});
    auto const midScale = cameraCoverageScale({0, 0, 0}, {1, 0, 0});
    assert(closeScale > 0.f && closeScale < .1f);
    assert(midScale > closeScale && midScale < 1.f);
    assert(cameraCoverageScale({0, 0, 0}, {2, 0, 0}) == 1.f);
    auto tiny = cloud(44, 0);
    for (int q = 0; q <= 2; ++q) {
        unsigned emitted = 0;
        for (unsigned tick = 1; tick <= 200; ++tick) {
            auto picks = smokeview::sample({&tiny, 1}, 0, {.25f, .25f, .25f}, options(q, tick));
            for (std::size_t i = 0; i < picks.size(); ++i) {
                Sample emission = picks[i];
                emission.coverage *= cameraCoverageScale({.25f, .25f, .25f}, emission.at);
                emitted += shouldEmit(emission, tick, std::uint32_t(i));
            }
        }
        assert(emitted > 0);
    }

    // Distinguish a real empty cavity from a partial-density wake at the same
    // refill timer. The residual wake stays visible and a small perturbation is
    // not flattened into a transparent hole.
    auto emissionOf = [&](std::uint8_t density, std::uint8_t start) {
        auto probe = cloud(48, 0);
        auto& cell = probe.cells.front();
        cell.density = density;
        cell.regrowStart = start;
        cell.regrowTarget = 255;
        cell.regrowRemaining = 8;
        cell.regrowTotal = 10;
        auto picks = smokeview::sample({&probe, 1}, 0, {3.f, 2.f, 3.f}, {2, 901, 64, 16.f});
        float total = 0.f;
        for (auto const& s : picks)
            if (!s.core) total += emissionChance(s) * s.coverage;
        return total;
    };
    float const cavity = emissionOf(26, 0);
    float const partialStrong = emissionOf(166, 166);
    float const partialWeak = emissionOf(242, 242);
    assert(cavity > 0.f && partialStrong > cavity * 4.f);
    assert(partialWeak > partialStrong * 1.5f && partialWeak > .5f);
}

void clearanceStressRegression() {
    using namespace smoke;
    std::vector<Volume> volumes;
    volumes.reserve(4);
    for (int n = 0; n < 4; ++n) {
        Volume v;
        v.id = std::uint32_t(60 + n);
        v.revision = 1;
        v.dimension = 0;
        v.config.cellSize = .5f;
        v.config.radius = 4.f;
        v.config.height = 4.f;
        v.config.maxCells = 4096;
        v.config.durationTicks = 400;
        v.config.spreadTicks = 0;
        v.config.fadeTicks = 60;
        int ox = (n % 2) * 18, oy = (n / 2) * 18;
        v.cells.reserve(4096);
        for (int x = 0; x < 16; ++x)
            for (int y = 0; y < 16; ++y)
                for (int z = 0; z < 16; ++z) {
                    Cell cell{};
                    cell.voxel = {ox + x, oy + y, z};
                    cell.density = 255;
                    cell.regrowTarget = 255;
                    if (((x * 7 + y * 5 + z * 3) & 1) == 0) {
                        cell.regrowTotal = 10;
                        cell.regrowRemaining = 5;
                        cell.regrowStart = 166;
                        cell.density = 211;
                    }
                    v.cells.push_back(cell);
                }
        rebuildIndex(v);
        volumes.push_back(std::move(v));
    }
    for (unsigned tick = 1; tick <= 12; ++tick) {
        smokeview::SampleOptions opts{2, tick, 144, 56.f};
        auto samples = smokeview::sample(volumes, 0, {26.f, 26.f, 34.f}, opts);
        assert(!samples.empty() && detailCount(samples) <= opts.budget);
        assert(samples.size() > detailCount(samples));
        for (auto& volume : volumes) step(volume, 1);
    }
}
} // namespace

int main() {
    visualRegression();
    clearanceStressRegression();
    static_assert(smoke::SnapshotPacketBytes <= 4096);
    static_assert(smoke::MaxSnapshotChunks >= (smoke::DefaultMaxCells + smoke::SnapshotChunkCells - 1) /
                                                   smoke::SnapshotChunkCells);
    assert(smoke::MaxInboxPackets >= smoke::MaxActiveVolumes * 21);
    assert(smoke::MaxInboxPackets >= smoke::DefaultMaxVolumes * smoke::MaxSnapshotChunks);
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
    assert(!samples.empty() && detailCount(samples) <= opts.budget);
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
    assert(!low.empty() && detailCount(low) <= 64);
    for (auto const& s : low)
        if (!s.core) assert(s.layer == smokeview::Layer::Surface);
    assert(smokeview::budgetForQuality(0, false) == 64 && smokeview::budgetForQuality(1, false) == 112 &&
           smokeview::budgetForQuality(2, false) == 144 && smokeview::budgetForQuality(2, true) == 64);

    // A tall upward plume must cover its full height with dense base puffs,
    // staggered crown clusters and interior parallax. The top is a thickness
    // band, not a single flat face plane.
    auto tall = plume();
    std::vector<smoke::Volume> tallList{tall};
    auto tallSolid = smokeview::sample(tallList, 0, {4.5f, 2.f, 4.5f}, {2, 1, 144, 56.f});
    assert(detailCount(tallSolid) == 144);
    int baseCount = 0, topCount = 0, tallSurface = 0, tallEdge = 0, tallInterior = 0;
    float minY = 1e6f, maxY = -1e6f, topMinY = 1e6f, topMaxY = -1e6f;
    std::array<bool, 128> yBins{};
    std::array<int, 12> crownBins{};
    for (auto const& s : tallSolid) {
        assert(smoke::densityAt(tall, s.at) >= 24);
        minY = std::min(minY, s.at.y);
        maxY = std::max(maxY, s.at.y);
        if (s.at.y < 1.5f) ++baseCount;
        if (s.at.y >= 4.5f) {
            ++topCount;
            topMinY = std::min(topMinY, s.at.y);
            topMaxY = std::max(topMaxY, s.at.y);
        }
        int bin = std::clamp(int(s.at.y * 16.f), 0, 127);
        yBins[size_t(bin)] = true;
        if (s.layer == smokeview::Layer::Surface) ++tallSurface;
        if (s.layer == smokeview::Layer::Edge) {
            ++tallEdge;
            float a = std::atan2(s.at.z - .25f, s.at.x - .25f);
            auto bin = int((a + 3.14159265359f) / 6.28318530718f * 12.f) % 12;
            ++crownBins[size_t((bin + 12) % 12)];
        }
        if (s.layer == smokeview::Layer::Interior) ++tallInterior;
    }
    int nonEmptyBins = 0;
    for (bool present : yBins) nonEmptyBins += present;
    assert(maxY - minY > 3.5f && baseCount > 20 && topCount > 20 && nonEmptyBins >= 12);
    assert(tallSurface >= 60 && tallEdge >= 30 && tallInterior >= 16);
    assert(topMaxY - topMinY > .12f);
    int crownPeak = 0, crownFloor = 1 << 30, emptySectors = 0;
    for (int n : crownBins) {
        crownPeak = std::max(crownPeak, n);
        if (n == 0) ++emptySectors;
        else crownFloor = std::min(crownFloor, n);
    }
    assert(emptySectors > 0 || crownPeak >= crownFloor * 2);

    auto tallLow = smokeview::sample(tallList, 0, {4.5f, 2.f, 4.5f}, {0, 1, 64, 32.f});
    assert(detailCount(tallLow) == 64);
    int lowBase = 0, lowTop = 0;
    float lowMinY = 1e6f, lowMaxY = -1e6f;
    for (auto const& s : tallLow) {
        if (!s.core) assert(s.layer == smokeview::Layer::Surface);
        lowMinY = std::min(lowMinY, s.at.y);
        lowMaxY = std::max(lowMaxY, s.at.y);
        if (s.at.y < 1.5f) ++lowBase;
        if (s.at.y >= 4.5f) ++lowTop;
    }
    assert(lowMaxY - lowMinY > 3.0f && lowBase > 10 && lowTop > 4);

    // Anchors move within their occupied voxel over time. This breaks static
    // stamped sheets while keeping every sample inside the authoritative cell.
    auto single = cloud(21, 0);
    single.source = {.25f, .25f, .25f};
    std::vector<smoke::Volume> singleList{single};
    auto beforeSamples = smokeview::sample(singleList, 0, {3.f, 2.f, 3.f}, {2, 1, 64, 16.f});
    auto afterSamples = smokeview::sample(singleList, 0, {3.f, 2.f, 3.f}, {2, 7, 64, 16.f});
    assert(!beforeSamples.empty() && beforeSamples.size() == afterSamples.size());
    bool moved = false;
    for (size_t i = 0; i < beforeSamples.size(); ++i) {
        assert(smoke::densityAt(single, beforeSamples[i].at) >= 24);
        assert(smoke::densityAt(single, afterSamples[i].at) >= 24);
        auto delta = beforeSamples[i].at - afterSamples[i].at;
        float distance = std::sqrt(smoke::dot(delta, delta));
        assert(distance <= .5f);
        moved |= distance > .01f;
    }
    assert(moved);

    // A cloud in another dimension contributes no samples. Detail is bounded
    // by view distance, while the quality-independent core layer still covers
    // a same-room cloud far beyond the detail range. An expired volume has no
    // visual instances.
    assert(smokeview::sample(std::span<smoke::Volume const>(&carvedList.front(), carvedList.size()), 1,
                             {8.f, 2.f, 8.f}, opts).empty());
    auto apart = cloud(5, 1);
    apart.source = {100, 100, 100};
    for (auto& c : apart.cells) { c.voxel.x += 200; c.voxel.y += 200; c.voxel.z += 200; }
    smoke::rebuildIndex(apart);
    std::vector<smoke::Volume> apartList{apart};
    auto farPicks = smokeview::sample(std::span<smoke::Volume const>(&apartList.front(), apartList.size()), 0,
                                      {0, 0, 0}, {2, 1, 144, 16.f});
    assert(!farPicks.empty());
    for (auto const& s : farPicks) assert(s.core);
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
    partial.chunkCount = 3;
    partial.cellCount = smoke::SnapshotChunkCells;
    partial.totalCells = 600;
    partial.cellSize = .5f;
    partial.radius = .5f;
    partial.height = .5f;
    partial.mode = 0;
    partial.flags = smoke::FollowSource;
    std::vector<smoke::Cell> partialCells(smoke::SnapshotChunkCells);
    for (int i = 0; i < smoke::SnapshotChunkCells; ++i) {
        partialCells[size_t(i)].voxel = {i % 20, (i / 20) % 20, 0};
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
