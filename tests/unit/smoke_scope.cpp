// SPDX-License-Identifier: GPL-3.0-only
#include "state/Smoke.h"
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <limits>

using namespace bt::smoke;

int main() {
    Config cfg;
    cfg.cellSize = 1.f;
    cfg.radius = 1.f;
    cfg.height = 1.f;
    cfg.maxCells = 64;
    cfg.maxVolumes = MaxActiveVolumes;
    cfg.durationTicks = 100;
    cfg.spreadTicks = 0;
    cfg.fadeTicks = 0;
    assert(cfg.valid());

    World defaultRoom(cfg);
    World otherRoom(cfg);
    auto blocked = [](Voxel) { return false; };
    std::uint32_t globalId = 0;
    for (int i = 0; i < MaxActiveVolumes; ++i) {
        ++globalId;
        Vec3f source{float(i * 4), 1.25f, .25f};
        assert(defaultRoom.create(0, source, Mode::Fixed, cfg, blocked, 0, globalId) == globalId);
    }
    assert(defaultRoom.volumes().size() == MaxActiveVolumes);
    assert(defaultRoom.create(0, {128.f, 1.25f, .25f}, Mode::Fixed, cfg, blocked, 0, ++globalId) == 0);

    ++globalId;
    assert(otherRoom.create(0, {.25f, 1.25f, .25f}, Mode::Fixed, cfg, blocked, 0, globalId) == globalId);
    assert(otherRoom.volumes().size() == 1 && otherRoom.volumes().front().id == globalId);
    assert(otherRoom.create(0, {4.25f, 1.25f, .25f}, Mode::Fixed, cfg, blocked, 0, globalId) == 0);

    // Clearing/stepping one room never mutates another room's independently held IDs and state.
    defaultRoom.clearDimension(0);
    assert(defaultRoom.empty());
    assert(otherRoom.volumes().size() == 1 && otherRoom.volumes().front().active());
    otherRoom.step(1);
    assert(otherRoom.volumes().front().active());

    // Stream epochs are nonzero, monotonic within a session and never derived directly from scopeId.
    StreamState stream;
    assert(stream.observe(0, 0, 0) == 0);
    assert(stream.observe(7, 0, 5) == 1);
    assert(stream.observe(7, 0, 5) == 1);
    assert(stream.observe(7, 0, 9) == 2);
    assert(stream.observe(7, 0, 5) == 3);
    assert(stream.observe(7, -1, 5) == 4);
    stream.epoch = std::numeric_limits<std::uint32_t>::max();
    assert(stream.observe(7, -1, 12) == 1);
    assert(stream.observe(8, 0, 0) == 1);

    std::puts("PASS: per-scope worlds, explicit global IDs, room cap isolation and monotonic stream epochs");
    return 0;
}
