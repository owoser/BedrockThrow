// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "protocol/SmokeWire.h"
#include "state/Smoke.h"
#include <algorithm>
#include <array>
#include <cstdint>
#include <limits>
#include <map>
#include <span>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace bt::smoke {
enum class ApplyResult : std::uint8_t { Applied, Staged, Stale, WrongContext, Gap, Invalid };

class Replica {
public:
    static constexpr std::uint32_t PendingTimeoutTicks = 60;
    static constexpr std::size_t MaxPendingSnapshots = 32;
    static constexpr std::size_t MaxRetiredRanges = 256;
    static constexpr std::size_t MaxResendFloors = 64;
    static constexpr std::uint32_t ResendFloorTtl = 300;

private:
    struct Pending {
        SnapshotHeader header{};
        std::vector<std::vector<Cell>> chunks;
        std::vector<std::uint8_t> received;
        std::uint16_t cells = 0;
        std::uint64_t expires = 0;
    };
    struct ResendFloor {
        std::uint32_t revision = 0;
        std::uint64_t expires = 0;
    };
    std::uint32_t session_ = 0;
    std::int32_t dimension_ = 0;
    std::uint64_t nowTicks_ = 0;
    bool resyncRequired_ = false;
    std::vector<Volume> volumes_;
    std::unordered_map<std::uint32_t, Pending> pending_;
    std::map<std::uint32_t, std::uint32_t> retiredRanges_;
    std::uint32_t retiredBelow_ = 0;
    std::unordered_map<std::uint32_t, ResendFloor> resendFloor_;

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
    bool inTombstone(std::uint32_t id) const noexcept {
        if (id <= retiredBelow_) return true;
        auto it = retiredRanges_.upper_bound(id);
        if (it == retiredRanges_.begin()) return false;
        --it;
        return id >= it->first && id <= it->second;
    }
    bool retired(std::uint32_t id) const noexcept {
        if (find(id) || pending_.find(id) != pending_.end()) return false;
        return inTombstone(id);
    }
    void retire(std::uint32_t id) {
        if (!id || inTombstone(id)) return;
        auto it = retiredRanges_.lower_bound(id);
        std::uint32_t lo = id, hi = id;
        if (it != retiredRanges_.begin()) {
            auto previous = std::prev(it);
            if (previous->second >= id - 1) {
                lo = previous->first;
                hi = std::max(hi, previous->second);
                retiredRanges_.erase(previous);
            }
        }
        while (it != retiredRanges_.end() && (hi == std::numeric_limits<std::uint32_t>::max() || it->first <= hi + 1)) {
            hi = std::max(hi, it->second);
            it = retiredRanges_.erase(it);
        }
        retiredRanges_[lo] = hi;
        while (retiredRanges_.size() > MaxRetiredRanges) {
            auto first = retiredRanges_.begin();
            retiredBelow_ = std::max(retiredBelow_, first->second);
            retiredRanges_.erase(first);
        }
        while (!retiredRanges_.empty() && retiredRanges_.begin()->second <= retiredBelow_)
            retiredRanges_.erase(retiredRanges_.begin());
        resendFloor_.erase(id);
    }
    void invalidateSnapshot(std::uint32_t id, std::uint32_t revision) {
        resyncRequired_ = true;
        if (retired(id)) return;
        auto& floor = resendFloor_[id];
        floor.revision = std::max(floor.revision, revision);
        floor.expires = nowTicks_ + ResendFloorTtl;
        while (resendFloor_.size() > MaxResendFloors) {
            auto victim = std::min_element(resendFloor_.begin(), resendFloor_.end(),
                                           [](auto const& a, auto const& b) { return a.second.expires < b.second.expires; });
            if (victim == resendFloor_.end()) break;
            resendFloor_.erase(victim);
        }
    }
    void markApplied(std::uint32_t id, std::uint32_t revision) {
        if (auto it = resendFloor_.find(id); it != resendFloor_.end() && revision >= it->second.revision)
            resendFloor_.erase(it);
    }

public:
    void reset(std::uint32_t session, std::int32_t dimension) {
        session_ = session;
        dimension_ = dimension;
        nowTicks_ = 0;
        resyncRequired_ = false;
        volumes_.clear();
        pending_.clear();
        retiredRanges_.clear();
        retiredBelow_ = 0;
        resendFloor_.clear();
    }
    void clear() {
        session_ = 0;
        dimension_ = 0;
        nowTicks_ = 0;
        resyncRequired_ = false;
        volumes_.clear();
        pending_.clear();
        retiredRanges_.clear();
        retiredBelow_ = 0;
        resendFloor_.clear();
    }
    bool takeResync() noexcept { return std::exchange(resyncRequired_, false); }
    std::size_t pendingCount() const noexcept { return pending_.size(); }
    std::size_t retiredRangeCount() const noexcept { return retiredRanges_.size(); }
    std::size_t resendFloorCount() const noexcept { return resendFloor_.size(); }
    std::uint32_t retiredBelow() const noexcept { return retiredBelow_; }
    std::uint32_t session() const noexcept { return session_; }
    std::int32_t dimension() const noexcept { return dimension_; }

    ApplyResult applySnapshot(SnapshotHeader const& h, std::span<Cell const> cells) {
        if (!h.valid() || cells.size() != h.cellCount) return ApplyResult::Invalid;
        if (!context(*this, h.session, h.dimension)) return ApplyResult::WrongContext;
        Config const cfg = h.config();
        for (auto const& c : cells)
            if (c.deleted() || !validCellRecord(c, cfg)) return ApplyResult::Invalid;
        if (retired(h.volumeId)) return ApplyResult::Stale;

        auto* current = findMutable(h.volumeId);
        if (current && h.revision <= current->revision) return ApplyResult::Stale;
        if (auto floor = resendFloor_.find(h.volumeId);
            floor != resendFloor_.end() && h.revision < floor->second.revision)
            return ApplyResult::Stale;

        auto it = pending_.find(h.volumeId);
        if (it != pending_.end()) {
            auto const prior = it->second.header.revision;
            if (h.revision < prior) return ApplyResult::Stale;
            if (h.revision == prior && !sameSnapshotMeta(it->second.header, h)) return ApplyResult::Invalid;
            if (h.revision > prior) pending_.erase(it);
        }
        it = pending_.find(h.volumeId);
        if (it == pending_.end()) {
            if (h.chunkCount == 0 || h.chunkCount > MaxSnapshotChunks || h.totalCells == 0 ||
                h.totalCells > h.maxCells || (!current && volumes_.size() >= MaxActiveVolumes))
                return ApplyResult::Invalid;
            while (pending_.size() >= MaxPendingSnapshots) {
                auto victim = std::min_element(pending_.begin(), pending_.end(), [](auto const& a, auto const& b) {
                    return a.second.expires < b.second.expires;
                });
                if (victim == pending_.end()) break;
                invalidateSnapshot(victim->first, victim->second.header.revision);
                pending_.erase(victim);
            }
            Pending p;
            p.header = h;
            p.chunks.resize(h.chunkCount);
            p.received.assign(h.chunkCount, 0);
            p.expires = nowTicks_ + PendingTimeoutTicks;
            it = pending_.emplace(h.volumeId, std::move(p)).first;
        }
        auto& p = it->second;
        if (p.received[h.chunkIndex]) return ApplyResult::Stale;
        p.received[h.chunkIndex] = 1;
        p.cells = static_cast<std::uint16_t>(p.cells + h.cellCount);
        p.chunks[h.chunkIndex].assign(cells.begin(), cells.end());
        p.expires = nowTicks_ + PendingTimeoutTicks;
        if (p.cells < h.totalCells) return ApplyResult::Staged;
        if (p.cells != h.totalCells) {
            invalidateSnapshot(h.volumeId, h.revision);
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
        v.customParticle = (h.flags & CustomParticle) != 0;
        v.cells.reserve(h.totalCells);
        std::unordered_set<Voxel, VoxelHash> unique;
        unique.reserve(h.totalCells * 2 + 1);
        for (std::uint16_t i = 0; i < h.chunkCount; ++i) {
            if (!p.received[i]) {
                invalidateSnapshot(h.volumeId, h.revision);
                pending_.erase(it);
                return ApplyResult::Invalid;
            }
            for (auto const& c : p.chunks[i]) {
                if (!unique.insert(c.voxel).second) {
                    invalidateSnapshot(h.volumeId, h.revision);
                    pending_.erase(it);
                    return ApplyResult::Invalid;
                }
                v.cells.push_back(c);
            }
        }
        if (v.cells.size() != h.totalCells) {
            invalidateSnapshot(h.volumeId, h.revision);
            pending_.erase(it);
            return ApplyResult::Invalid;
        }
        // Several snapshots can be assembled concurrently. Re-check the room
        // cap at completion so pending chunks cannot push the replica past 32
        // active volumes.
        if (!findMutable(v.id) && volumes_.size() >= MaxActiveVolumes) {
            pending_.erase(it);
            return ApplyResult::Invalid;
        }
        rebuildIndex(v);
        pending_.erase(it);
        markApplied(v.id, v.revision);
        if (auto* old = findMutable(v.id)) *old = std::move(v);
        else volumes_.push_back(std::move(v));
        return ApplyResult::Applied;
    }

    ApplyResult applyDelta(DeltaHeader const& h, std::span<Cell const> cells) {
        if (!h.valid() || cells.size() != h.cellCount) return ApplyResult::Invalid;
        if (!context(*this, h.session, h.dimension)) return ApplyResult::WrongContext;
        if (retired(h.volumeId)) return ApplyResult::Stale;
        if (auto floor = resendFloor_.find(h.volumeId);
            floor != resendFloor_.end() && h.revision < floor->second.revision)
            return ApplyResult::Stale;
        Volume* current = findMutable(h.volumeId);
        if (!current) return ApplyResult::Gap;
        if (h.revision <= current->revision) return ApplyResult::Stale;
        if (auto pending = pending_.find(h.volumeId);
            pending != pending_.end() && h.revision <= pending->second.header.revision)
            return ApplyResult::Stale;
        if (h.baseRevision) {
            if (h.baseRevision != current->revision) return ApplyResult::Gap;
        } else if (h.revision != current->revision + 1) {
            return ApplyResult::Gap;
        }
        if (h.age > current->config.durationTicks) return ApplyResult::Invalid;
        Volume next = *current;
        if (h.age > next.age) bt::smoke::step(next, h.age - next.age);
        std::uint32_t const ahead = next.age > h.age ? next.age - h.age : 0;
        next.sourceEntity = h.sourceEntity;
        for (auto cell : cells) {
            if (!validCellRecord(cell, next.config)) return ApplyResult::Invalid;
            auto idx = next.findIndex(cell.voxel);
            if (cell.deleted()) {
                if (idx != InvalidIndex) eraseAt(next, idx, nullptr);
                continue;
            }
            if (ahead && !stepCell(cell, ahead)) {
                if (idx != InvalidIndex) eraseAt(next, idx, nullptr);
                continue;
            }
            if (idx != InvalidIndex) next.cells[idx] = cell;
            else if (insertOrUpdate(next, cell) == InvalidIndex) return ApplyResult::Invalid;
        }
        if (next.cells.size() > next.config.maxCells) return ApplyResult::Invalid;
        next.age = std::max(next.age, h.age);
        if (h.op == static_cast<std::uint8_t>(DeltaOp::Source)) next.source = {h.sourceX, h.sourceY, h.sourceZ};
        next.revision = h.revision;
        if (next.cells.empty() || next.age >= next.config.durationTicks) {
            retire(h.volumeId);
            std::erase_if(volumes_, [&](auto const& v) { return v.id == h.volumeId; });
            markApplied(h.volumeId, h.revision);
            return ApplyResult::Applied;
        }
        rebuildIndex(next);
        *current = std::move(next);
        markApplied(h.volumeId, h.revision);
        return ApplyResult::Applied;
    }

    ApplyResult applyEvent(EventHeader const& h) {
        if (!h.valid()) return ApplyResult::Invalid;
        if (!context(*this, h.session, h.dimension)) return ApplyResult::WrongContext;
        if (retired(h.volumeId)) return ApplyResult::Stale;
        if (auto floor = resendFloor_.find(h.volumeId);
            floor != resendFloor_.end() && h.revision < floor->second.revision)
            return ApplyResult::Stale;
        Volume* current = findMutable(h.volumeId);
        if (!current) return ApplyResult::Gap;
        if (h.revision <= current->revision) return ApplyResult::Stale;
        if (auto pending = pending_.find(h.volumeId);
            pending != pending_.end() && h.revision <= pending->second.header.revision)
            return ApplyResult::Stale;
        if (h.revision != current->revision + 1) return ApplyResult::Gap;
        Volume next = *current;
        if (h.kind == static_cast<std::uint8_t>(EventKind::Ray))
            (void)bt::smoke::carveRay(next, {h.ax, h.ay, h.az}, {h.bx, h.by, h.bz}, h.radius, h.holdTicks,
                                      h.regrowTicks);
        else
            (void)bt::smoke::carveSphere(next, {h.ax, h.ay, h.az}, h.radius, h.holdTicks, h.regrowTicks);
        next.revision = h.revision;
        *current = std::move(next);
        markApplied(h.volumeId, h.revision);
        return ApplyResult::Applied;
    }

    ApplyResult applyRemove(RemoveHeader const& h) {
        if (!h.valid()) return ApplyResult::Invalid;
        if (!context(*this, h.session, h.dimension)) return ApplyResult::WrongContext;
        if (!h.volumeId) {
            bool const had = !volumes_.empty() || !pending_.empty() || !retiredRanges_.empty() || retiredBelow_ ||
                             !resendFloor_.empty();
            volumes_.clear();
            pending_.clear();
            retiredRanges_.clear();
            retiredBelow_ = 0;
            resendFloor_.clear();
            return had ? ApplyResult::Applied : ApplyResult::Stale;
        }
        if (retired(h.volumeId)) return ApplyResult::Stale;
        auto it = std::find_if(volumes_.begin(), volumes_.end(), [&](auto const& v) { return v.id == h.volumeId; });
        auto pending = pending_.find(h.volumeId);
        if (it != volumes_.end() && h.revision <= it->revision) return ApplyResult::Stale;
        if (pending != pending_.end() && h.revision < pending->second.header.revision) return ApplyResult::Stale;
        if (it != volumes_.end()) volumes_.erase(it);
        if (pending != pending_.end()) pending_.erase(pending);
        retire(h.volumeId);
        return ApplyResult::Applied;
    }

    void step(Tick ticks = 1) {
        if (!ticks) return;
        nowTicks_ += ticks;
        bool expired = false;
        for (auto it = pending_.begin(); it != pending_.end();) {
            if (it->second.expires <= nowTicks_) {
                invalidateSnapshot(it->first, it->second.header.revision);
                it = pending_.erase(it);
                expired = true;
            } else {
                ++it;
            }
        }
        if (expired) resyncRequired_ = true;
        for (auto& volume : volumes_) bt::smoke::step(volume, ticks);
        for (auto it = volumes_.begin(); it != volumes_.end();) {
            if (!it->active()) {
                retire(it->id);
                it = volumes_.erase(it);
            } else {
                ++it;
            }
        }
        std::erase_if(resendFloor_, [&](auto const& entry) { return entry.second.expires <= nowTicks_; });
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
