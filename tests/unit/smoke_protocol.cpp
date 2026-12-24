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
        std::copy_n(v->cells.begin() + offset, 88, wire.begin());
        assert(replica.applySnapshot(h1, std::span(wire.data(), 88)) == ApplyResult::Staged);
        assert(replica.applySnapshot(h1, std::span(wire.data(), 88)) == ApplyResult::Stale);
        assert(!replica.find(id));
        auto h0 = makeSnapshotHeader(*v, 9, 0, chunks, 512, 600);
        std::copy_n(v->cells.begin(), 512, wire.begin());
        assert(replica.applySnapshot(h0, std::span(wire.data(), 512)) == ApplyResult::Applied);
        auto* copy = replica.find(id);
        assert(copy && copy->cells.size() == 600 && copy->revision == v->revision);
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

    std::puts("PASS: smoke wire validation, chunked snapshots, revision merge, delta, event and remove");
}