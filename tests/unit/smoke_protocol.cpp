// SPDX-License-Identifier: GPL-3.0-only
#include "state/SmokeReplica.h"
#include <array>
#include <cassert>
#include <cmath>
#include <cstdio>
#include <span>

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

int main() {
    Config small;
    small.maxCells = 600;
    std::uint32_t id = 0;
    {
        World source(small);
        id = source.create(0, {.25f, .25f, .25f}, Mode::Follow, small, [](Voxel) { return false; }, 77);
        assert(id != 0);
        Volume const* v = source.find(id);
        assert(v && v->cells.size() == 600);
        std::uint16_t const chunks = static_cast<std::uint16_t>((v->cells.size() + 511) / 512);
        assert(chunks == 2);
        Replica replica;
        replica.reset(9, 0);
        std::array<Cell, SnapshotChunkCells> wire{};
        std::uint32_t offset = 512;
        auto h1 = makeSnapshotHeader(*v, 9, 1, chunks, 88, 600);
        h1.flags |= CustomParticle;
        std::copy_n(v->cells.begin() + offset, 88, wire.begin());
        assert(replica.applySnapshot(h1, std::span(wire.data(), 88)) == ApplyResult::Staged);
        assert(replica.applySnapshot(h1, std::span(wire.data(), 88)) == ApplyResult::Stale);
        assert(!replica.find(id));
        auto h0 = makeSnapshotHeader(*v, 9, 0, chunks, 512, 600);
        h0.flags |= CustomParticle;
        std::copy_n(v->cells.begin(), 512, wire.begin());
        assert(replica.applySnapshot(h0, std::span(wire.data(), 512)) == ApplyResult::Applied);
        auto* copy = replica.find(id);
        assert(copy && copy->cells.size() == 600 && copy->revision == v->revision && copy->customParticle);
        auto badFlag = h0;
        badFlag.flags |= 0x20;
        assert(!badFlag.valid());
        assert(std::abs(replica.thickness(v->source, {2.f, .25f, .25f}) -
                        source.thickness(0, v->source, {2.f, .25f, .25f})) < 1.e-4f);

        auto wrong = h0;
        wrong.session = 10;
        assert(replica.applySnapshot(wrong, std::span(wire.data(), 512)) == ApplyResult::WrongContext);
        auto invalid = h0;
        invalid.chunkCount = 0;
        assert(!invalid.valid());
        assert(replica.applySnapshot(invalid, std::span(wire.data(), 512)) == ApplyResult::Invalid);

        // Delta revisions must be strictly adjacent.
        Voxel target = copy->cells.front().voxel;
        DeltaHeader delta;
        delta.sourceEntity = 77;
        delta.session = 9;
        delta.volumeId = id;
        delta.dimension = 0;
        delta.age = v->age;
        delta.sourceX = v->source.x;
        delta.sourceY = v->source.y;
        delta.sourceZ = v->source.z;
        delta.maxCells = 600;
        delta.op = static_cast<std::uint8_t>(DeltaOp::Terrain);
        delta.sourceChanged = 0;
        delta.cellCount = 1;
        delta.revision = copy->revision + 2;
        auto edited = copy->cells.front();
        edited.density = 10;
        wire[0] = edited;
        assert(replica.applyDelta(delta, std::span(wire.data(), 1)) == ApplyResult::Gap);
        delta.revision = copy->revision + 1;
        assert(replica.applyDelta(delta, std::span(wire.data(), 1)) == ApplyResult::Applied);
        assert(replica.find(id)->revision == delta.revision);
        assert(replica.applyDelta(delta, std::span(wire.data(), 1)) == ApplyResult::Stale);

        // Source changes carry the same revision and preserve authoritative geometry.
        DeltaHeader move;
        move.sourceEntity = 78;
        move.session = 9;
        move.volumeId = id;
        move.dimension = 0;
        move.age = v->age;
        move.sourceX = .25f;
        move.sourceY = .25f;
        move.sourceZ = .25f;
        move.maxCells = 600;
        move.op = static_cast<std::uint8_t>(DeltaOp::Source);
        move.sourceChanged = 1;
        move.cellCount = 0;
        move.revision = delta.revision + 1;
        assert(replica.applyDelta(move, std::span<Cell const>()) == ApplyResult::Applied);
        assert(replica.find(id)->sourceEntity == 78);
        assert(replica.find(id)->cells.size() == 600);

        // Delete patches remove cells and invalid records are rejected before mutation.
        auto deleted = replica.find(id)->cells.back();
        deleted.flags = Deleted;
        deleted.density = 0;
        deleted.emergeTicks = deleted.holdTicks = deleted.regrowRemaining = deleted.regrowTotal = 0;
        deleted.regrowStart = deleted.regrowTarget = 0;
        DeltaHeader removeCell = move;
        removeCell.op = static_cast<std::uint8_t>(DeltaOp::Terrain);
        removeCell.sourceChanged = 0;
        removeCell.cellCount = 1;
        removeCell.revision = move.revision + 1;
        wire[0] = deleted;
        assert(replica.applyDelta(removeCell, std::span(wire.data(), 1)) == ApplyResult::Applied);
        assert(replica.find(id)->cells.size() == 599);

        // Accepted ray/sphere events advance exactly one revision.
        EventHeader event;
        event.sourceKey = 42;
        event.segmentKey = 3;
        event.session = 9;
        event.volumeId = id;
        event.revision = removeCell.revision + 2;
        event.dimension = 0;
        event.ax = .25f;
        event.ay = .25f;
        event.az = .25f;
        event.radius = .8f;
        event.holdTicks = 2;
        event.regrowTicks = 2;
        event.kind = static_cast<std::uint8_t>(EventKind::Sphere);
        assert(replica.applyEvent(event) == ApplyResult::Gap);
        event.revision = removeCell.revision + 1;
        assert(replica.applyEvent(event) == ApplyResult::Applied);
        assert(replica.applyEvent(event) == ApplyResult::Stale);
        auto invalidEvent = event;
        invalidEvent.bx = 1;
        assert(!invalidEvent.valid());

        // Remove is session scoped and ignores older revisions.
        RemoveHeader removal;
        removal.session = 9;
        removal.volumeId = id;
        removal.dimension = 0;
        removal.reason = 2;
        removal.revision = 0;
        assert(replica.applyRemove(removal) == ApplyResult::Invalid);
        removal.revision = event.revision + 1;
        assert(replica.applyRemove(removal) == ApplyResult::Applied);
        assert(!replica.find(id) && !replica.active());
        assert(replica.applyRemove(removal) == ApplyResult::Stale);
    }

    // Structural validation rejects overbound fields before network buffers are trusted.
    SnapshotHeader snap{};
    assert(!snap.valid());
    DeltaHeader delta{};
    delta.session = 1;
    delta.volumeId = 1;
    delta.revision = 1;
    delta.age = 1;
    delta.maxCells = 4096;
    delta.op = static_cast<std::uint8_t>(DeltaOp::Source);
    delta.sourceChanged = 1;
    delta.cellCount = DeltaPatchCells + 1;
    assert(!delta.valid());
    EventHeader event{};
    event.session = event.volumeId = event.revision = 1;
    event.radius = 1;
    event.holdTicks = 1;
    assert(!event.valid());
    RequestHeader request{};
    request.session = 1;
    request.requestId = 2;
    request.flags = RequestAll;
    assert(request.valid());
    request.volumeId = 3;
    request.flags = 2;
    assert(!request.valid());

    // Invalid duplicate cells cannot commit a snapshot.
    Replica reject;
    reject.reset(5, 0);
    Config cfg;
    auto h = SnapshotHeader{};
    h.session = 5;
    h.volumeId = 8;
    h.revision = 1;
    h.dimension = 0;
    h.durationTicks = 400;
    h.spreadTicks = 40;
    h.fadeTicks = 60;
    h.maxCells = 4096;
    h.chunkCount = 1;
    h.cellCount = 2;
    h.totalCells = 2;
    h.cellSize = .5f;
    h.radius = 6;
    h.height = 3.5f;
    Cell cell{};
    cell.voxel = {0, 0, 0};
    cell.density = 255;
    std::array<Cell, 2> duplicate{cell, cell};
    assert(reject.applySnapshot(h, std::span(duplicate)) == ApplyResult::Invalid);
    assert(!reject.find(8));

    // Partial snapshots time out, flag resync, and allow a retransmitted same-revision snapshot.
    {
        Config c;
        c.maxCells = 600;
        World world(c);
        auto id = world.create(0, {.25f, .25f, .25f}, Mode::Fixed, c, [](Voxel) { return false; });
        Volume const* source = world.find(id);
        assert(source && source->cells.size() == 600);
        auto h0 = makeSnapshotHeader(*source, 21, 0, 2, 512, 600);
        auto h1 = makeSnapshotHeader(*source, 21, 1, 2, 88, 600);
        std::array<Cell, SnapshotChunkCells> data{};
        std::copy_n(source->cells.begin(), 512, data.begin());

        Replica timeout;
        timeout.reset(21, 0);
        assert(timeout.applySnapshot(h0, std::span(data.data(), 512)) == ApplyResult::Staged);
        assert(timeout.pendingCount() == 1 && !timeout.takeResync());
        timeout.step(Replica::PendingTimeoutTicks - 1);
        assert(timeout.pendingCount() == 1 && !timeout.takeResync());
        timeout.step(1);
        assert(timeout.pendingCount() == 0 && timeout.takeResync() && !timeout.takeResync());
        assert(timeout.applySnapshot(h0, std::span(data.data(), 512)) == ApplyResult::Staged);
        std::copy_n(source->cells.begin() + 512, 88, data.begin());
        assert(timeout.applySnapshot(h1, std::span(data.data(), 88)) == ApplyResult::Applied);
        assert(timeout.find(id) && timeout.find(id)->cells.size() == 600);
        std::copy_n(source->cells.begin(), 512, data.begin());
        assert(timeout.applySnapshot(h0, std::span(data.data(), 512)) == ApplyResult::Stale);
    }

    // Remove clears an incomplete snapshot even without a current volume, and blocks old replay.
    {
        Config c;
        c.maxCells = 600;
        World world(c);
        auto id = world.create(0, {.25f, .25f, .25f}, Mode::Fixed, c, [](Voxel) { return false; });
        Volume const* source = world.find(id);
        assert(source);
        auto h0 = makeSnapshotHeader(*source, 22, 0, 2, 512, 600);
        auto h1 = makeSnapshotHeader(*source, 22, 1, 2, 88, 600);
        std::array<Cell, SnapshotChunkCells> data{};
        std::copy_n(source->cells.begin(), 512, data.begin());

        Replica cancelled;
        cancelled.reset(22, 0);
        assert(cancelled.applySnapshot(h0, std::span(data.data(), 512)) == ApplyResult::Staged);
        RemoveHeader remove;
        remove.session = 22;
        remove.volumeId = id;
        remove.dimension = 0;
        remove.reason = 2;
        remove.revision = 1;
        assert(cancelled.applyRemove(remove) == ApplyResult::Applied);
        assert(cancelled.pendingCount() == 0 && !cancelled.find(id));
        assert(cancelled.applySnapshot(h1, std::span(data.data(), 88)) == ApplyResult::Stale);
        DeltaHeader oldDelta{};
        oldDelta.sourceEntity = 0;
        oldDelta.session = 22;
        oldDelta.volumeId = id;
        oldDelta.revision = 1;
        oldDelta.dimension = 0;
        oldDelta.maxCells = 600;
        oldDelta.op = static_cast<std::uint8_t>(DeltaOp::Source);
        oldDelta.sourceChanged = 1;
        assert(cancelled.applyDelta(oldDelta, std::span<Cell const>()) == ApplyResult::Stale);

        auto h0new = makeSnapshotHeader(*source, 22, 0, 2, 512, 600);
        auto h1new = makeSnapshotHeader(*source, 22, 1, 2, 88, 600);
        h0new.revision = h1new.revision = 2;
        assert(cancelled.applySnapshot(h0new, std::span(data.data(), 512)) == ApplyResult::Staged);
        std::copy_n(source->cells.begin() + 512, 88, data.begin());
        assert(cancelled.applySnapshot(h1new, std::span(data.data(), 88)) == ApplyResult::Applied);
    }

    // Resync clear-all removes partial state and permits the replacement revision set.
    {
        Config c;
        c.maxCells = 600;
        World world(c);
        auto id = world.create(0, {.25f, .25f, .25f}, Mode::Fixed, c, [](Voxel) { return false; });
        Volume const* source = world.find(id);
        assert(source);
        auto h0 = makeSnapshotHeader(*source, 25, 0, 2, 512, 600);
        auto h1 = makeSnapshotHeader(*source, 25, 1, 2, 88, 600);
        std::array<Cell, SnapshotChunkCells> data{};
        std::copy_n(source->cells.begin(), 512, data.begin());
        Replica cleared;
        cleared.reset(25, 0);
        assert(cleared.applySnapshot(h0, std::span(data.data(), 512)) == ApplyResult::Staged);
        RemoveHeader all;
        all.session = 25;
        all.volumeId = 0;
        all.dimension = 0;
        all.reason = Resync;
        all.revision = 1;
        assert(cleared.applyRemove(all) == ApplyResult::Applied);
        assert(cleared.pendingCount() == 0 && !cleared.find(id));
        assert(cleared.applySnapshot(h0, std::span(data.data(), 512)) == ApplyResult::Staged);
        std::copy_n(source->cells.begin() + 512, 88, data.begin());
        assert(cleared.applySnapshot(h1, std::span(data.data(), 88)) == ApplyResult::Applied);
    }

    // Pending storage is bounded; evicting a partial snapshot requests a resync.
    {
        Replica bounded;
        bounded.reset(23, 0);
        std::array<Cell, SnapshotChunkCells> cells{};
        for (std::size_t i = 0; i < cells.size(); ++i) {
            cells[i].voxel = {static_cast<std::int32_t>(i / 32), 0, static_cast<std::int32_t>(i % 32)};
            cells[i].density = 255;
            cells[i].regrowTarget = 255;
        }
        SnapshotHeader base{};
        base.session = 23;
        base.revision = 1;
        base.dimension = 0;
        base.durationTicks = 400;
        base.spreadTicks = 40;
        base.fadeTicks = 60;
        base.maxCells = 600;
        base.chunkCount = 2;
        base.chunkIndex = 0;
        base.cellCount = 512;
        base.totalCells = 513;
        base.cellSize = .5f;
        base.radius = 6;
        base.height = 3.5f;
        for (std::uint32_t id = 1; id <= Replica::MaxPendingSnapshots + 1; ++id) {
            auto h = base;
            h.volumeId = id;
            assert(bounded.applySnapshot(h, std::span(cells.data(), 512)) == ApplyResult::Staged);
        }
        assert(bounded.pendingCount() == Replica::MaxPendingSnapshots);
        assert(bounded.takeResync());
    }

    // Older snapshots cannot overtake or replay over a newer pending/committed volume.
    {
        Config c;
        c.maxCells = 600;
        World world(c);
        auto id = world.create(0, {.25f, .25f, .25f}, Mode::Fixed, c, [](Voxel) { return false; });
        Volume const* source = world.find(id);
        assert(source);
        auto a0 = makeSnapshotHeader(*source, 24, 0, 2, 512, 600);
        auto a1 = makeSnapshotHeader(*source, 24, 1, 2, 88, 600);
        std::array<Cell, SnapshotChunkCells> data{};
        std::copy_n(source->cells.begin(), 512, data.begin());
        Replica order;
        order.reset(24, 0);
        assert(order.applySnapshot(a0, std::span(data.data(), 512)) == ApplyResult::Staged);
        std::copy_n(source->cells.begin() + 512, 88, data.begin());
        assert(order.applySnapshot(a1, std::span(data.data(), 88)) == ApplyResult::Applied);
        auto pending = makeSnapshotHeader(*source, 24, 0, 2, 512, 600);
        pending.revision = 3;
        std::copy_n(source->cells.begin(), 512, data.begin());
        assert(order.applySnapshot(pending, std::span(data.data(), 512)) == ApplyResult::Staged);
        auto stale = makeSnapshotHeader(*source, 24, 0, 2, 512, 600);
        stale.revision = 2;
        assert(order.applySnapshot(stale, std::span(data.data(), 512)) == ApplyResult::Stale);
        order.step(Replica::PendingTimeoutTicks);
        assert(order.takeResync());
    }

    std::puts("PASS: smoke wire validation, chunked snapshots, revision merge, delta, event and remove");
}