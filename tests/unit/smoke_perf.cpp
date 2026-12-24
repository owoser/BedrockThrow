// SPDX-License-Identifier: GPL-3.0-only
#include "protocol/SmokeWire.h"
#include "state/Smoke.h"
#include <array>
#include <chrono>
#include <cstdio>
#include <vector>

using namespace bt::smoke;
using Clock = std::chrono::steady_clock;

static World makeWorld(Config& cfg) {
    cfg.cellSize = .5f;
    cfg.radius = 12.f;
    cfg.height = 12.f;
    cfg.maxCells = 4096;
    cfg.maxVolumes = 8;
    cfg.durationTicks = 1200;
    cfg.spreadTicks = 40;
    cfg.fadeTicks = 60;
    World world(cfg);
    for (int i = 0; i < 8; ++i)
        world.create(0, {.25f, .25f, .25f}, Mode::Fixed, cfg, [](Voxel) { return false; }, std::uint64_t(i + 1));
    return world;
}

template <class Fn>
static double micros(int iterations, Fn&& fn) {
    auto start = Clock::now();
    for (int i = 0; i < iterations; ++i) fn(i);
    auto stop = Clock::now();
    return std::chrono::duration<double, std::micro>(stop - start).count() / iterations;
}

int main() {
    Config cfg;
    std::uint64_t checksum = 0;

    auto world = makeWorld(cfg);
    if (world.volumes().size() != 8) return 2;
    for (auto const& v : world.volumes())
        if (v.cells.size() != 4096) return 3;

    constexpr int iterations = 400;
    double const stepUs = micros(iterations, [&](int) { world.step(1); });

    double const queryUs = micros(iterations, [&](int) {
        for (int i = 0; i < 64; ++i) {
            float z = float(i % 8);
            checksum += std::uint64_t(world.thickness(0, {-1.f, .25f, z + .25f}, {12.f, .25f, z + .25f}) * 1000.f);
        }
    });

    bool sealed = false;
    std::array<Voxel, 1> changed{Voxel{0, 0, 0}};
    double const terrainUs = micros(iterations, [&](int) {
        sealed = !sealed;
        world.updateTerrain(0, changed, [&](Voxel) { return sealed; });
    });

    // Payload-level snapshot cost for eight full volumes, 21 chunks of 200 cells.
    std::array<Cell, SnapshotChunkCells> packetCells{};
    double const snapshotUs = micros(200, [&](int) {
        for (auto const& volume : world.volumes()) {
            for (std::size_t offset = 0; offset < volume.cells.size(); offset += SnapshotChunkCells) {
                std::size_t const count = std::min<std::size_t>(SnapshotChunkCells, volume.cells.size() - offset);
                std::copy_n(volume.cells.begin() + offset, count, packetCells.begin());
                checksum += packetCells[count - 1].density;
            }
        }
    });
    std::array<WireCell, SnapshotChunkCells> wireCells{};
    double const packUs = micros(200, [&](int) {
        for (auto const& volume : world.volumes()) {
            for (std::size_t offset = 0; offset < volume.cells.size(); offset += SnapshotChunkCells) {
                std::size_t const count = std::min<std::size_t>(SnapshotChunkCells, volume.cells.size() - offset);
                for (std::size_t i = 0; i < count; ++i)
                    wireCells[i] = packCell(volume.cells[offset + i]);
                checksum += wireCells[count - 1].bytes.back();
            }
        }
    });

    // Common incremental sync path, 64 patched cells for each of eight volumes.
    std::array<Cell, DeltaPatchCells> deltaCells{};
    double const deltaUs = micros(1000, [&](int) {
        for (auto const& volume : world.volumes()) {
            auto n = std::min<std::size_t>(DeltaPatchCells, volume.cells.size());
            std::copy_n(volume.cells.begin(), n, deltaCells.begin());
            checksum += deltaCells[n - 1].density;
        }
    });

    // Worst-case walking disturbance budget across eight active volumes.
    World wakeWorld = makeWorld(cfg);
    wakeWorld.step(cfg.spreadTicks);
    [[maybe_unused]] auto warm = wakeWorld.takeChanges();
    std::uint64_t wakeChanges = 0;
    std::uint64_t wakeMaxDeltaBytes = 0;
    std::uint64_t wakeMaxVolumePatches = 0;
    Vec3f const half{.3f, .9f, .3f};
    double const wakeUs = micros(200, [&](int i) {
        float const x = -6.f + float(i % 20) * .6f;
        float const z = -6.f + float((i / 20) % 10) * 1.2f;
        Vec3f const a{x, .25f, z};
        Vec3f const b{x + .25f, .25f, z};
        std::size_t remaining = WakePatchBudgetTotal;
        for (auto const& volume : wakeWorld.volumes()) {
            if (!remaining) break;
            std::size_t const budget = std::min(WakePatchBudgetPerVolume, remaining);
            auto result = wakeWorld.disturbVolume(volume.id, a, b, half, .75f, 35.f, 0, 10, budget);
            remaining -= std::min(remaining, result.changed);
        }
        auto changes = wakeWorld.takeChanges();
        std::size_t bytes = 0;
        for (auto const& change : changes) {
            wakeChanges += change.patches.size();
            wakeMaxVolumePatches = std::max<std::uint64_t>(wakeMaxVolumePatches, change.patches.size());
            bytes += 56u + change.patches.size() * 20u;
            checksum += change.patches.empty() ? 0 : change.patches.back().density;
        }
        wakeMaxDeltaBytes = std::max(wakeMaxDeltaBytes, static_cast<std::uint64_t>(bytes));
    });

    double const tickUs = stepUs + queryUs + terrainUs + deltaUs + wakeUs;
    constexpr std::size_t fullChunks = (DefaultMaxCells + SnapshotChunkCells - 1) / SnapshotChunkCells;
    constexpr std::size_t snapshotBytes = 8u * (sizeof(SnapshotHeader) + DefaultMaxCells * sizeof(WireCell)) +
                                          8u * (fullChunks - 1) * sizeof(SnapshotHeader);
    std::printf("step8_us=%.3f\nquery64_us=%.3f\nterrain8_us=%.3f\nsnapshot_copy8_us=%.3f\nsnapshot_pack8_us=%.3f\ndelta8_us=%.3f\nwake_us=%.3f\nhot_tick_us=%.3f\nchunks_per_volume=%zu\nsnapshot_bytes_8=%zu\nwake_changes=%llu\nwake_max_volume_patches=%llu\nwake_max_delta_bytes=%llu\nchecksum=%llu\n",
                stepUs, queryUs, terrainUs, snapshotUs, packUs, deltaUs, wakeUs, tickUs, fullChunks, snapshotBytes,
                static_cast<unsigned long long>(wakeChanges),
                static_cast<unsigned long long>(wakeMaxVolumePatches),
                static_cast<unsigned long long>(wakeMaxDeltaBytes),
                static_cast<unsigned long long>(checksum));
    return tickUs <= 1000.0 ? 0 : 1;
}