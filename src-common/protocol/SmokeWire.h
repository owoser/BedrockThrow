// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "state/Smoke.h"
#include <cmath>
#include <cstdint>
#include <type_traits>

namespace bt::smoke {
enum SnapshotFlags : std::uint8_t {
    FollowSource = 1,
    TintShift = 1,
    TintMask = 0x06,
    PvpHideName = 0x08,
    CustomParticle = 0x10
};
enum class DeltaOp : std::uint8_t { Source = 0, Terrain = 1 };
enum class EventKind : std::uint8_t { Ray = 0, Sphere = 1 };
enum RequestFlags : std::uint16_t { RequestAll = 1 };
enum RemoveReasons : std::uint32_t { Expired = 0, Range = 1, Shutdown = 2, Resync = 3 };

inline bool validWorldSource(float x, float y, float z) noexcept { return inWorld({x, y, z}); }

struct SnapshotHeader {
    std::uint64_t sourceEntity = 0;
    std::uint32_t session = 0, volumeId = 0, revision = 0;
    std::int32_t dimension = 0;
    std::uint32_t age = 0;
    std::uint16_t durationTicks = 0, spreadTicks = 0, fadeTicks = 0;
    std::uint16_t maxCells = 0, chunkIndex = 0, chunkCount = 0, cellCount = 0, totalCells = 0;
    float sourceX = 0, sourceY = 0, sourceZ = 0;
    float cellSize = 0, radius = 0, height = 0;
    std::uint8_t mode = 0, flags = 0;
    std::uint16_t occlusionMilli = 1000;

    Config config() const noexcept {
        Config c;
        c.cellSize = cellSize;
        c.radius = radius;
        c.height = height;
        c.maxCells = maxCells;
        c.maxVolumes = DefaultMaxVolumes;
        c.durationTicks = durationTicks;
        c.spreadTicks = spreadTicks;
        c.fadeTicks = fadeTicks;
        return c;
    }
    bool valid() const noexcept {
        if (!session || !volumeId || !revision || mode > static_cast<std::uint8_t>(Mode::Follow) ||
            (flags & ~static_cast<std::uint8_t>(FollowSource | TintMask | PvpHideName | CustomParticle)) ||
            occlusionMilli < 250 || occlusionMilli > 8000 || durationTicks == 0 || durationTicks > 1200 ||
            spreadTicks > durationTicks || fadeTicks > durationTicks || totalCells == 0 ||
            totalCells > maxCells || maxCells == 0 || maxCells > DefaultMaxCells || chunkCount == 0 ||
            chunkCount > 8 || chunkIndex >= chunkCount || age > durationTicks ||
            !validWorldSource(sourceX, sourceY, sourceZ))
            return false;
        Config const cfg = config();
        if (!cfg.valid() || chunkCount != static_cast<std::uint16_t>((totalCells + SnapshotChunkCells - 1) / SnapshotChunkCells))
            return false;
        std::uint16_t const expected = chunkIndex + 1 < chunkCount
                                           ? SnapshotChunkCells
                                           : static_cast<std::uint16_t>(totalCells - chunkIndex * SnapshotChunkCells);
        return cellCount == expected && cellCount <= SnapshotChunkCells;
    }
    Vec3f source() const noexcept { return {sourceX, sourceY, sourceZ}; }
};
static_assert(sizeof(SnapshotHeader) == 72);
static_assert(std::is_standard_layout_v<SnapshotHeader> && std::is_trivially_copyable_v<SnapshotHeader>);

struct DeltaHeader {
    std::uint64_t sourceEntity = 0;
    std::uint32_t session = 0, volumeId = 0, revision = 0;
    std::int32_t dimension = 0;
    std::uint32_t age = 0;
    float sourceX = 0, sourceY = 0, sourceZ = 0;
    std::uint16_t cellCount = 0;
    std::uint8_t op = 0, sourceChanged = 0;
    std::uint16_t maxCells = 0, reserved = 0;

    bool valid() const noexcept {
        if (!session || !volumeId || !revision || age > 1200 || maxCells == 0 || maxCells > DefaultMaxCells ||
            cellCount > DeltaPatchCells || op > static_cast<std::uint8_t>(DeltaOp::Terrain) || sourceChanged > 1 ||
            reserved || sourceChanged != (op == static_cast<std::uint8_t>(DeltaOp::Source)) ||
            !validWorldSource(sourceX, sourceY, sourceZ))
            return false;
        if (op == static_cast<std::uint8_t>(DeltaOp::Terrain) && !cellCount) return false;
        if (op == static_cast<std::uint8_t>(DeltaOp::Source) && !sourceChanged && !cellCount) return false;
        return true;
    }
};
static_assert(sizeof(DeltaHeader) == 48);
static_assert(std::is_standard_layout_v<DeltaHeader> && std::is_trivially_copyable_v<DeltaHeader>);

struct EventHeader {
    std::uint64_t sourceKey = 0, segmentKey = 0;
    std::uint32_t session = 0, volumeId = 0, revision = 0;
    std::int32_t dimension = 0;
    float ax = 0, ay = 0, az = 0;
    float bx = 0, by = 0, bz = 0;
    float radius = 0;
    std::uint16_t holdTicks = 0, regrowTicks = 0;
    std::uint8_t kind = 0, flags = 0;
    std::uint16_t reserved = 0;

    bool valid() const noexcept {
        if (!session || !volumeId || !revision || kind > static_cast<std::uint8_t>(EventKind::Sphere) || flags ||
            reserved || (!sourceKey && !segmentKey) || holdTicks > 1200 || regrowTicks > 1200 ||
            (!holdTicks && !regrowTicks) || !std::isfinite(radius) || radius < 0 || radius > 16.f ||
            !validWorldSource(ax, ay, az) || !validWorldSource(bx, by, bz))
            return false;
        if (kind == static_cast<std::uint8_t>(EventKind::Sphere) && (bx != 0 || by != 0 || bz != 0)) return false;
        return true;
    }
};
static_assert(sizeof(EventHeader) == 72);
static_assert(std::is_standard_layout_v<EventHeader> && std::is_trivially_copyable_v<EventHeader>);

struct RemoveHeader {
    std::uint32_t session = 0, volumeId = 0, revision = 0;
    std::int32_t dimension = 0;
    std::uint32_t reason = 0, reserved = 0;
    bool valid() const noexcept {
        return session && revision && reason <= Resync && !reserved && (volumeId || reason == Resync);
    }
};
static_assert(sizeof(RemoveHeader) == 24);
static_assert(std::is_standard_layout_v<RemoveHeader> && std::is_trivially_copyable_v<RemoveHeader>);

struct RequestHeader {
    std::uint32_t session = 0, requestId = 0, volumeId = 0, knownRevision = 0;
    std::int32_t dimension = 0;
    std::uint16_t flags = 0, reserved = 0;
    bool valid() const noexcept {
        return session && requestId && !reserved && !(flags & ~RequestAll) &&
               (volumeId || flags == RequestAll);
    }
};
static_assert(sizeof(RequestHeader) == 24);
static_assert(std::is_standard_layout_v<RequestHeader> && std::is_trivially_copyable_v<RequestHeader>);
} // namespace bt::smoke