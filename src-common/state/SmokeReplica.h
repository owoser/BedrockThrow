// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "protocol/SmokeWire.h"
#include "state/Smoke.h"
#include <algorithm>
#include <array>
#include <cstdint>
#include <span>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace bt::smoke {
enum class ApplyResult : std::uint8_t { Applied, Staged, Stale, WrongContext, Gap, Invalid };

class Replica {
    struct Pending {
        SnapshotHeader header{};
        std::vector<std::vector<Cell>> chunks;
        std::vector<std::uint8_t> received;
        std::uint16_t cells = 0;
    };
    std::uint32_t session_ = 0;
    std::int32_t dimension_ = 0;
    std::vector<Volume> volumes_;
    std::unordered_map<std::uint32_t, Pending> pending_;

    Volume* findMutable(std::uint32_t id) noexcept {
        auto it = std::find_if(volumes_.begin(), volumes_.end(), [&](auto const& v) { return v.id == id; });
        return it == volumes_.end() ? nullptr : &*it;
    }
    static bool sameSnapshotMeta(SnapshotHeader const& a, SnapshotHeader const& b) noexcept {
        return a.sourceEntity == b.sourceEntity && a.session == b.session && a.volumeId == b.volumeId &&
               a.revision == b.revision && a.dimension == b.dimension && a.age == b.age &&
               a.durationTicks == b.durationTicks && a.spreadTicks == b.spreadTicks && a.fadeTicks == b.fadeTicks &&
               a.maxCells == b.maxCells && a.totalCells == b.totalCells && a.chunkCount == b.chunkCount &&
               a.sourceX == b.sourceX && a.sourceY == b.sourceY && a.sourceZ == b.sourceZ &&
               a.cellSize == b.cellSize && a.radius == b.radius && a.height == b.height && a.mode == b.mode &&
               a.flags == b.flags && a.occlusionMilli == b.occlusionMilli;
    }
    static bool context(Replica const& r, std::uint32_t session, std::int32_t dimension) noexcept {
        return session && session == r.session_ && dimension == r.dimension_;
    }

public:
    void reset(std::uint32_t session, std::int32_t dimension) {
        session_ = session;
        dimension_ = dimension;
        volumes_.clear();
        pending_.clear();
    }
    void clear() {
        session_ = 0;
        dimension_ = 0;
        volumes_.clear();
        pending_.clear();
    }
    std::uint32_t session() const noexcept { return session_; }
    std::int32_t dimension() const noexcept { return dimension_; }

    ApplyResult applySnapshot(SnapshotHeader const& h, std::span<Cell const> cells) {
        if (!h.valid() || cells.size() != h.cellCount) return ApplyResult::Invalid;
        if (!context(*this, h.session, h.dimension)) return ApplyResult::WrongContext;
        Config const cfg = h.config();
        for (auto const& c : cells)
            if (c.deleted() || !validCellRecord(c, cfg)) return ApplyResult::Invalid;

        auto* current = findMutable(h.volumeId);
        if (current && h.revision <= current->revision) return ApplyResult::Stale;

        auto it = pending_.find(h.volumeId);
        if (it != pending_.end()) {
            if (it->second.header.revision > h.revision) return ApplyResult::Stale;
            if (it->second.header.revision == h.revision && !sameSnapshotMeta(it->second.header, h))
                return ApplyResult::Invalid;
            if (it->second.header.revision != h.revision) pending_.erase(it);
        }
        it = pending_.find(h.volumeId);
        if (it == pending_.end()) {
            if (h.chunkCount == 0 || h.chunkCount > 8 || h.totalCells == 0 || h.totalCells > h.maxCells)
                return ApplyResult::Invalid;
            Pending p;
            p.header = h;
            p.chunks.resize(h.chunkCount);
            p.received.assign(h.chunkCount, 0);
            it = pending_.emplace(h.volumeId, std::move(p)).first;
        }
        auto& p = it->second;
        if (p.received[h.chunkIndex]) return ApplyResult::Stale;
        p.received[h.chunkIndex] = 1;
        p.cells = static_cast<std::uint16_t>(p.cells + h.cellCount);
        p.chunks[h.chunkIndex].assign(cells.begin(), cells.end());
        if (p.cells < h.totalCells) return ApplyResult::Staged;
        if (p.cells != h.totalCells) {
            pending_.erase(it);
            return ApplyResult::Invalid;
        }

        Volume v;
        v.id = h.volumeId;
        v.session = h.session;
        v.revision = h.revision;
        v.dimension = h.dimension;
        v.mode = static_cast<Mode>(h.mode);
        v.source = h.source();
        v.sourceEntity = h.sourceEntity;
        v.age = h.age;
        v.config = cfg;
        v.tint = static_cast<std::uint8_t>((h.flags & TintMask) >> TintShift);
        v.occlusionMilli = h.occlusionMilli;
        v.hideNames = (h.flags & PvpHideName) != 0;
        v.cells.reserve(h.totalCells);
        std::unordered_set<Voxel, VoxelHash> unique;
        unique.reserve(h.totalCells * 2 + 1);
        for (std::uint16_t i = 0; i < h.chunkCount; ++i) {
            if (!p.received[i]) {
                pending_.erase(it);
                return ApplyResult::Invalid;
            }
            for (auto const& c : p.chunks[i]) {
                if (!unique.insert(c.voxel).second) {
                    pending_.erase(it);
                    return ApplyResult::Invalid;
                }
                v.cells.push_back(c);
            }
        }
        if (v.cells.size() != h.totalCells) {
            pending_.erase(it);
            return ApplyResult::Invalid;
        }
        rebuildIndex(v);
        pending_.erase(it);
        if (auto* old = findMutable(v.id)) *old = std::move(v);
        else volumes_.push_back(std::move(v));
        return ApplyResult::Applied;
    }

    ApplyResult applyDelta(DeltaHeader const& h, std::span<Cell const> cells) {
        if (!h.valid() || cells.size() != h.cellCount) return ApplyResult::Invalid;
        if (!context(*this, h.session, h.dimension)) return ApplyResult::WrongContext;
        Volume* current = findMutable(h.volumeId);
        if (!current) return ApplyResult::Gap;
        if (h.revision <= current->revision) return ApplyResult::Stale;
        if (h.revision != current->revision + 1) return ApplyResult::Gap;
        Volume next = *current;
        for (auto const& c : cells) {
            if (!validCellRecord(c, next.config)) return ApplyResult::Invalid;
            auto idx = next.findIndex(c.voxel);
            if (c.deleted()) {
                if (idx != InvalidIndex) eraseAt(next, idx, nullptr);
                continue;
            }
            if (insertOrUpdate(next, c) == InvalidIndex) return ApplyResult::Invalid;
        }
        if (next.cells.size() > next.config.maxCells) return ApplyResult::Invalid;
        next.age = h.age;
        next.sourceEntity = h.sourceEntity;
        if (h.op == static_cast<std::uint8_t>(DeltaOp::Source)) next.source = {h.sourceX, h.sourceY, h.sourceZ};
        next.revision = h.revision;
        rebuildIndex(next);
        *current = std::move(next);
        return ApplyResult::Applied;
    }

    ApplyResult applyEvent(EventHeader const& h) {
        if (!h.valid()) return ApplyResult::Invalid;
        if (!context(*this, h.session, h.dimension)) return ApplyResult::WrongContext;
        Volume* current = findMutable(h.volumeId);
        if (!current) return ApplyResult::Gap;
        if (h.revision <= current->revision) return ApplyResult::Stale;
        if (h.revision != current->revision + 1) return ApplyResult::Gap;
        Volume next = *current;
        if (h.kind == static_cast<std::uint8_t>(EventKind::Ray))
            (void)bt::smoke::carveRay(next, {h.ax, h.ay, h.az}, {h.bx, h.by, h.bz}, h.radius, h.holdTicks,
                                      h.regrowTicks);
        else
            (void)bt::smoke::carveSphere(next, {h.ax, h.ay, h.az}, h.radius, h.holdTicks, h.regrowTicks);
        next.revision = h.revision;
        *current = std::move(next);
        return ApplyResult::Applied;
    }

    ApplyResult applyRemove(RemoveHeader const& h) {
        if (!h.valid()) return ApplyResult::Invalid;
        if (!context(*this, h.session, h.dimension)) return ApplyResult::WrongContext;
        if (!h.volumeId) {
            bool const had = !volumes_.empty() || !pending_.empty();
            volumes_.clear();
            pending_.clear();
            return had ? ApplyResult::Applied : ApplyResult::Stale;
        }
        auto it = std::find_if(volumes_.begin(), volumes_.end(), [&](auto const& v) { return v.id == h.volumeId; });
        if (it == volumes_.end()) return ApplyResult::Stale;
        if (h.revision < it->revision) return ApplyResult::Stale;
        volumes_.erase(it);
        pending_.erase(h.volumeId);
        return ApplyResult::Applied;
    }

    void step(Tick ticks = 1) {
        for (auto& v : volumes_) bt::smoke::step(v, ticks);
        std::erase_if(volumes_, [](auto const& v) { return !v.active(); });
    }

    float thickness(Vec3f from, Vec3f to) const noexcept {
        std::vector<Volume const*> all;
        all.reserve(volumes_.size());
        for (auto const& v : volumes_)
            if (v.active()) all.push_back(&v);
        return bt::smoke::thickness(all, from, to);
    }
    bool occluded(Vec3f from, Vec3f to, float minThickness = 1.f) const noexcept {
        std::vector<Volume const*> all;
        all.reserve(volumes_.size());
        for (auto const& v : volumes_)
            if (v.active()) all.push_back(&v);
        return bt::smoke::occluded(all, from, to, minThickness);
    }
    bool active() const noexcept {
        return std::any_of(volumes_.begin(), volumes_.end(), [](auto const& v) { return v.active(); });
    }
    Volume const* find(std::uint32_t id) const noexcept {
        auto it = std::find_if(volumes_.begin(), volumes_.end(), [&](auto const& v) { return v.id == id; });
        return it == volumes_.end() ? nullptr : &*it;
    }
    std::span<Volume const> volumes() const noexcept { return volumes_; }
};
} // namespace bt::smoke