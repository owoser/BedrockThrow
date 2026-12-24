// SPDX-License-Identifier: GPL-3.0-only
#include "state/SmokeReplica.h"
#include <algorithm>
#include <array>
#include <cassert>
#include <cmath>
#include <cstdio>
#include <span>
#include <unordered_map>
#include <vector>

using namespace bt::smoke;

static SnapshotHeader makeSnapshotHeader(Volume const& v, std::uint32_t session, std::uint16_t chunk,
                                         std::uint16_t chunks, std::uint16_t count, std::uint16_t total) {
    SnapshotHeader h;
    h.sourceEntity = v.sourceEntity;
    h.session = session;
    h.volumeId = v.id;
    h.revision = v.revision;
    h.dimension = v.dimension;
    h.age = v.age;
    h.durationTicks = v.config.durationTicks;
    h.spreadTicks = v.config.spreadTicks;
    h.fadeTicks = v.config.fadeTicks;
    h.maxCells = v.config.maxCells;
    h.chunkIndex = chunk;
    h.chunkCount = chunks;
    h.cellCount = count;
    h.totalCells = total;
    h.sourceX = v.source.x;
    h.sourceY = v.source.y;
    h.sourceZ = v.source.z;
    h.cellSize = v.config.cellSize;
    h.radius = v.config.radius;
    h.height = v.config.height;
    h.mode = static_cast<std::uint8_t>(v.mode);
    h.flags = v.mode == Mode::Follow ? FollowSource : 0;
    return h;
}

static DeltaHeader makeDelta(Change const& change, std::uint32_t session, std::uint16_t maxCells) {
    DeltaHeader h;
    h.sourceEntity = change.sourceEntity;
    h.session = session;
    h.volumeId = change.volumeId;
    h.revision = change.revision;
    h.baseRevision = change.baseRevision;
    h.dimension = change.dimension;
    h.age = change.age;
    h.sourceX = change.source.x;
    h.sourceY = change.source.y;
    h.sourceZ = change.source.z;
    h.cellCount = static_cast<std::uint16_t>(change.patches.size());
    h.op = static_cast<std::uint8_t>(change.sourceChanged ? DeltaOp::Source : DeltaOp::Terrain);
    h.sourceChanged = change.sourceChanged ? 1 : 0;
    h.maxCells = maxCells;
    return h;
}

static bool sameCell(Cell const& a, Cell const& b) {
    return a.voxel == b.voxel && a.emergeTicks == b.emergeTicks && a.holdTicks == b.holdTicks &&
           a.regrowRemaining == b.regrowRemaining && a.regrowTotal == b.regrowTotal && a.density == b.density &&
           a.flags == b.flags && a.regrowStart == b.regrowStart && a.regrowTarget == b.regrowTarget;
}

static void assertSameVolume(Volume const& a, Volume const& b) {
    assert(a.id == b.id && a.revision == b.revision && a.age == b.age && a.source == b.source);
    assert(a.cells.size() == b.cells.size());
    std::unordered_map<Voxel, Cell, VoxelHash> expected;
    expected.reserve(b.cells.size() * 2 + 1);
    for (auto const& cell : b.cells) expected.emplace(cell.voxel, cell);
    for (auto const& cell : a.cells) {
        auto it = expected.find(cell.voxel);
        assert(it != expected.end());
        assert(sameCell(cell, it->second));
    }
}

static DeltaHeader singleCellDelta(Volume const& v, std::uint32_t session, std::uint32_t revision,
                                   std::uint32_t baseRevision) {
    DeltaHeader h;
    h.sourceEntity = v.sourceEntity;
    h.session = session;
    h.volumeId = v.id;
    h.revision = revision;
    h.baseRevision = baseRevision;
    h.dimension = v.dimension;
    h.age = v.age;
    h.sourceX = v.source.x;
    h.sourceY = v.source.y;
    h.sourceZ = v.source.z;
    h.cellCount = 1;
    h.op = static_cast<std::uint8_t>(DeltaOp::Terrain);
    h.maxCells = v.config.maxCells;
    return h;
}

int main() {
    static_assert(sizeof(WireCell) == 20);
    static_assert(SnapshotPacketBytes == 4072 && SnapshotPacketBytes <= 4096);
    static_assert(DeltaPacketBytes <= 4096);
    static_assert(SnapshotChunkCells == 200);
    static_assert(MaxSnapshotChunks >= (DefaultMaxCells + SnapshotChunkCells - 1) / SnapshotChunkCells);
    static_assert(MaxInboxPackets >=
                  static_cast<std::size_t>(MaxActiveVolumes) *
                      ((DefaultMaxCells + SnapshotChunkCells - 1) / SnapshotChunkCells));
    static_assert(MaxInboxPackets >= static_cast<std::size_t>(DefaultMaxVolumes) * MaxSnapshotChunks);
    assert(MaxInboxPackets == 1024);

    // Packed cells preserve authoritative coordinates, timers, density and flags.
    {
        Config cfg;
        cfg.cellSize = .125f;
        cfg.spreadTicks = 1200;
        cfg.durationTicks = 1200;
        cfg.fadeTicks = 1200;
        Cell cell;
        cell.voxel = {200000000, -30000, -190000000};
        cell.emergeTicks = 1200;
        cell.holdTicks = 999;
        cell.regrowRemaining = 777;
        cell.regrowTotal = 1200;
        cell.density = 201;
        cell.flags = Detached;
        cell.regrowStart = 17;
        cell.regrowTarget = 201;
        assert(validCellRecord(cell, cfg));
        auto roundTrip = unpackCell(packCell(cell));
        assert(sameCell(cell, roundTrip));
        cell.flags = Deleted;
        cell.density = cell.emergeTicks = cell.holdTicks = cell.regrowRemaining = cell.regrowTotal = 0;
        cell.regrowStart = cell.regrowTarget = 0;
        assert(validCellRecord(cell, cfg));
        assert(sameCell(cell, unpackCell(packCell(cell))));
    }

    Config small;
    small.maxCells = 600;
    std::uint32_t id = 0;
    {
        World source(small);
        id = source.create(0, {.25f, .25f, .25f}, Mode::Follow, small, [](Voxel) { return false; }, 77);
        assert(id != 0);
        Volume const* v = source.find(id);
        assert(v && v->cells.size() == 600);
        std::uint16_t const chunks = static_cast<std::uint16_t>(
            (v->cells.size() + SnapshotChunkCells - 1) / SnapshotChunkCells);
        assert(chunks == 3);
        Replica replica;
        replica.reset(9, 0);
        std::array<Cell, SnapshotChunkCells> wire{};
        auto h2 = makeSnapshotHeader(*v, 9, 2, chunks, 200, 600);
        h2.flags |= CustomParticle;
        std::copy_n(v->cells.begin() + 400, 200, wire.begin());
        assert(replica.applySnapshot(h2, std::span(wire.data(), 200)) == ApplyResult::Staged);
        assert(replica.applySnapshot(h2, std::span(wire.data(), 200)) == ApplyResult::Stale);
        assert(!replica.find(id));
        auto h0 = makeSnapshotHeader(*v, 9, 0, chunks, 200, 600);
        h0.flags |= CustomParticle;
        std::copy_n(v->cells.begin(), 200, wire.begin());
        assert(replica.applySnapshot(h0, std::span(wire.data(), 200)) == ApplyResult::Staged);
        auto h1 = makeSnapshotHeader(*v, 9, 1, chunks, 200, 600);
        h1.flags |= CustomParticle;
        std::copy_n(v->cells.begin() + 200, 200, wire.begin());
        assert(replica.applySnapshot(h1, std::span(wire.data(), 200)) == ApplyResult::Applied);
        auto* copy = replica.find(id);
        assert(copy && copy->cells.size() == 600 && copy->revision == v->revision && copy->customParticle);
        auto badFlag = h0;
        badFlag.flags |= 0x20;
        assert(!badFlag.valid());
        assert(std::abs(replica.thickness(v->source, {2.f, .25f, .25f}) -
                        source.thickness(0, v->source, {2.f, .25f, .25f})) < 1.e-4f);

        auto wrong = h0;
        wrong.session = 10;
        assert(replica.applySnapshot(wrong, std::span(wire.data(), 200)) == ApplyResult::WrongContext);
        auto invalid = h0;
        invalid.chunkCount = 0;
        assert(!invalid.valid());

        DeltaHeader delta = singleCellDelta(*copy, 9, copy->revision + 1, copy->revision);
        auto edited = copy->cells.front();
        edited.density = 10;
        wire[0] = edited;
        assert(replica.applyDelta(delta, std::span(wire.data(), 1)) == ApplyResult::Applied);
        assert(replica.find(id)->revision == delta.revision);
        assert(replica.applyDelta(delta, std::span(wire.data(), 1)) == ApplyResult::Stale);

        std::uint32_t const base = replica.find(id)->revision;
        DeltaHeader folded = singleCellDelta(*copy, 9, base + 2, base);
        edited = replica.find(id)->cells.front();
        edited.density = 22;
        wire[0] = edited;
        assert(folded.valid());
        assert(replica.applyDelta(folded, std::span(wire.data(), 1)) == ApplyResult::Applied);
        assert(replica.find(id)->revision == base + 2);

        auto wrongBase = folded;
        wrongBase.baseRevision = base;
        wrongBase.revision = base + 4;
        assert(replica.applyDelta(wrongBase, std::span(wire.data(), 1)) == ApplyResult::Gap);

        DeltaHeader move;
        move.sourceEntity = 78;
        move.session = 9;
        move.volumeId = id;
        move.revision = replica.find(id)->revision + 1;
        move.baseRevision = replica.find(id)->revision;
        move.dimension = 0;
        move.age = v->age;
        move.sourceX = .25f;
        move.sourceY = .25f;
        move.sourceZ = .25f;
        move.maxCells = 600;
        move.op = static_cast<std::uint8_t>(DeltaOp::Source);
        move.sourceChanged = 1;
        assert(move.valid());
        assert(replica.applyDelta(move, std::span<Cell const>()) == ApplyResult::Applied);
        assert(replica.find(id)->sourceEntity == 78 && replica.find(id)->cells.size() == 600);

        auto deleted = replica.find(id)->cells.back();
        deleted.flags = Deleted;
        deleted.density = 0;
        deleted.emergeTicks = deleted.holdTicks = deleted.regrowRemaining = deleted.regrowTotal = 0;
        deleted.regrowStart = deleted.regrowTarget = 0;
        DeltaHeader removeCell = singleCellDelta(*copy, 9, move.revision + 1, move.revision);
        wire[0] = deleted;
        assert(validCellRecord(deleted, copy->config));
        assert(replica.applyDelta(removeCell, std::span(wire.data(), 1)) == ApplyResult::Applied);
        assert(replica.find(id)->cells.size() == 599);
    }

    // Detached cell -> normalized Deleted patch through World -> Replica.
    {
        Config cfg;
        cfg.radius = 2.f;
        cfg.height = 1.f;
        cfg.maxCells = 128;
        cfg.fadeTicks = 10;
        Volume v;
        assert(spawn(v, 50, 0, {.25f, .25f, .25f}, Mode::Follow, cfg, [](Voxel) { return false; }));
        std::vector<Cell> moved;
        assert(moveSource(v, {4.25f, .25f, .25f}, [](Voxel) { return false; }, 3, &moved));
        auto detached = std::find_if(v.cells.begin(), v.cells.end(), [](Cell const& c) { return c.detached(); });
        assert(detached != v.cells.end());
        v.id = 50;
        v.revision = 1;
        auto h = makeSnapshotHeader(v, 33, 0, 1, static_cast<std::uint16_t>(v.cells.size()),
                                    static_cast<std::uint16_t>(v.cells.size()));
        Replica replica;
        replica.reset(33, 0);
        assert(replica.applySnapshot(h, v.cells) == ApplyResult::Applied);
        auto originalSize = replica.find(50)->cells.size();
        std::array<Voxel, 1> changed{detached->voxel};
        std::vector<Cell> removed;
        assert(updateTerrain(v, changed, [](Voxel) { return true; }, &removed) == 1);
        assert(removed.size() == 1 && removed.front().flags == Deleted);
        DeltaHeader d = singleCellDelta(v, 33, 2, 1);
        assert(replica.applyDelta(d, removed) == ApplyResult::Applied);
        assert(replica.find(50)->cells.size() + 1 == originalSize);
    }

    // Replica age alignment: later and delayed deltas converge on the authoritative cell state.
    {
        Config cfg;
        cfg.radius = 2.f;
        cfg.height = 2.f;
        cfg.maxCells = 512;
        cfg.spreadTicks = 20;
        cfg.fadeTicks = 20;
        World source(cfg);
        auto id = source.create(0, {.25f, .25f, .25f}, Mode::Fixed, cfg, [](Voxel) { return false; });
        assert(id != 0);
        Volume const* initial = source.find(id);
        auto h = makeSnapshotHeader(*initial, 41, 0, 1, static_cast<std::uint16_t>(initial->cells.size()),
                                    static_cast<std::uint16_t>(initial->cells.size()));

        Replica lagging;
        lagging.reset(41, 0);
        assert(lagging.applySnapshot(h, initial->cells) == ApplyResult::Applied);
        lagging.step(2);
        source.step(5);
        assert(source.carveRayVolume(id, {-1.f, .25f, .25f}, {1.f, .25f, .25f}, .6f, 2, 2) > 0);
        auto changes = source.takeChanges();
        assert(changes.size() == 1 && changes.front().patches.size() <= DeltaPatchCells);
        auto delta = makeDelta(changes.front(), 41, 512);
        assert(delta.valid());
        assert(lagging.applyDelta(delta, changes.front().patches) == ApplyResult::Applied);
        assertSameVolume(*lagging.find(id), *source.find(id));

        World delayedSource(cfg);
        auto delayedId = delayedSource.create(0, {.25f, .25f, .25f}, Mode::Fixed, cfg, [](Voxel) { return false; });
        Volume const* delayedInitial = delayedSource.find(delayedId);
        auto delayedHeader = makeSnapshotHeader(*delayedInitial, 42, 0, 1,
                                                static_cast<std::uint16_t>(delayedInitial->cells.size()),
                                                static_cast<std::uint16_t>(delayedInitial->cells.size()));
        Replica ahead;
        ahead.reset(42, 0);
        assert(ahead.applySnapshot(delayedHeader, delayedInitial->cells) == ApplyResult::Applied);
        ahead.step(5);
        delayedSource.step(3);
        assert(delayedSource.carveRayVolume(delayedId, {-1.f, .25f, .25f}, {1.f, .25f, .25f}, .6f, 2, 2) > 0);
        auto delayedChanges = delayedSource.takeChanges();
        auto delayedDelta = makeDelta(delayedChanges.front(), 42, 512);
        assert(ahead.applyDelta(delayedDelta, delayedChanges.front().patches) == ApplyResult::Applied);
        delayedSource.step(2);
        assertSameVolume(*ahead.find(delayedId), *delayedSource.find(delayedId));
    }

    // Tombstones stay bounded while continuing to reject retired IDs.
    {
        Replica retired;
        retired.reset(51, 0);
        Volume templateVolume;
        templateVolume.id = 1;
        templateVolume.revision = 1;
        templateVolume.config.maxCells = 256;
        templateVolume.config.cellSize = .5f;
        templateVolume.config.radius = .5f;
        templateVolume.config.height = .5f;
        Cell cell{};
        cell.voxel = {0, 0, 0};
        cell.density = 255;
        auto applyAndRemove = [&](std::uint32_t id) {
            templateVolume.id = id;
            auto h = makeSnapshotHeader(templateVolume, 51, 0, 1, 1, 1);
            assert(retired.applySnapshot(h, std::span<Cell const>(&cell, 1)) == ApplyResult::Applied);
            RemoveHeader remove;
            remove.session = 51;
            remove.volumeId = id;
            remove.revision = 2;
            remove.dimension = 0;
            remove.reason = Expired;
            assert(retired.applyRemove(remove) == ApplyResult::Applied);
            auto stale = h;
            stale.revision = 3;
            assert(retired.applySnapshot(stale, std::span<Cell const>(&cell, 1)) == ApplyResult::Stale);
        };
        for (std::uint32_t id = 1; id <= 128; ++id) applyAndRemove(id);
        assert(retired.retiredRangeCount() == 1);
        for (std::uint32_t i = 0; i < Replica::MaxRetiredRanges + 24; ++i)
            applyAndRemove(2000u + i * 2u);
        assert(retired.retiredRangeCount() <= Replica::MaxRetiredRanges);
        assert(retired.retiredBelow() > 0);

        // A live low ID remains updateable even after an old tombstone range is reclaimed.
        Replica liveLow;
        liveLow.reset(53, 0);
        Volume low;
        low.id = 1;
        low.revision = 1;
        low.config.maxCells = 256;
        low.config.cellSize = .5f;
        low.config.radius = .5f;
        low.config.height = .5f;
        Cell lowCell{};
        lowCell.density = 200;
        auto lowSnapshot = makeSnapshotHeader(low, 53, 0, 1, 1, 1);
        assert(liveLow.applySnapshot(lowSnapshot, std::span<Cell const>(&lowCell, 1)) == ApplyResult::Applied);
        for (std::uint32_t i = 0; i < Replica::MaxRetiredRanges + 20; ++i) {
            low.id = 3000u + i * 2u;
            low.revision = 1;
            auto h = makeSnapshotHeader(low, 53, 0, 1, 1, 1);
            assert(liveLow.applySnapshot(h, std::span<Cell const>(&lowCell, 1)) == ApplyResult::Applied);
            RemoveHeader remove;
            remove.session = 53;
            remove.volumeId = low.id;
            remove.revision = 2;
            remove.dimension = 0;
            remove.reason = Expired;
            assert(liveLow.applyRemove(remove) == ApplyResult::Applied);
        }
        assert(liveLow.retiredBelow() > 1);
        auto lowDelta = singleCellDelta(*liveLow.find(1), 53, 2, 1);
        lowCell.density = 120;
        assert(liveLow.applyDelta(lowDelta, std::span<Cell const>(&lowCell, 1)) == ApplyResult::Applied);
        assert(liveLow.find(1) && liveLow.find(1)->revision == 2);
    }

    // Pending snapshots and resend floors remain bounded under invalidation pressure.
    {
        Replica bounded;
        bounded.reset(52, 0);
        std::array<Cell, SnapshotChunkCells> chunk{};
        for (std::size_t i = 0; i < chunk.size(); ++i) {
            chunk[i].voxel = {static_cast<std::int32_t>(i / 20), static_cast<std::int32_t>(i % 20), 0};
            chunk[i].density = 255;
            chunk[i].regrowTarget = 255;
        }
        SnapshotHeader base{};
        base.session = 52;
        base.revision = 1;
        base.dimension = 0;
        base.durationTicks = 400;
        base.spreadTicks = 40;
        base.fadeTicks = 60;
        base.maxCells = 512;
        base.chunkCount = 2;
        base.chunkIndex = 0;
        base.cellCount = SnapshotChunkCells;
        base.totalCells = 300;
        base.cellSize = .5f;
        base.radius = 6;
        base.height = 5;
        for (std::uint32_t id = 1; id <= 72; ++id) {
            auto h = base;
            h.volumeId = id;
            assert(bounded.applySnapshot(h, chunk) == ApplyResult::Staged);
        }
        assert(bounded.pendingCount() == Replica::MaxPendingSnapshots);
        assert(bounded.resendFloorCount() <= Replica::MaxResendFloors);
        assert(bounded.takeResync());
    }

    // The client supports the full 32-volume protocol ceiling.
    {
        Replica all;
        all.reset(61, 0);
        Volume v;
        v.revision = 1;
        v.config.maxCells = 256;
        v.config.cellSize = .5f;
        v.config.radius = .5f;
        v.config.height = .5f;
        Cell cell{};
        cell.density = 255;
        for (std::uint32_t id = 1; id <= MaxActiveVolumes; ++id) {
            v.id = id;
            auto h = makeSnapshotHeader(v, 61, 0, 1, 1, 1);
            assert(all.applySnapshot(h, std::span<Cell const>(&cell, 1)) == ApplyResult::Applied);
        }
        assert(all.volumes().size() == MaxActiveVolumes);
        v.id = MaxActiveVolumes + 1;
        auto extra = makeSnapshotHeader(v, 61, 0, 1, 1, 1);
        assert(all.applySnapshot(extra, std::span<Cell const>(&cell, 1)) == ApplyResult::Invalid);
    }

    std::puts("PASS: compact smoke wire, chunk assembly, folded deltas, age alignment and bounded tombstones");
}
