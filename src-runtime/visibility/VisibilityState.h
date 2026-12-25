// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "Occlusion.h"
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <unordered_map>
#include <utility>
#include <vector>

namespace bt::visibility {
struct PairKey {
    std::int64_t viewer = 0;
    std::int64_t target = 0;
    friend bool operator==(PairKey const&, PairKey const&) = default;
};

struct PairKeyHash {
    std::size_t operator()(PairKey const& key) const noexcept {
        std::uint64_t h = static_cast<std::uint64_t>(key.viewer) * 0x9e3779b97f4a7c15ull;
        h ^= static_cast<std::uint64_t>(key.target) * 0xc2b2ae3d27d4eb4full;
        h ^= h >> 29;
        h *= 0xbf58476d1ce4e5b9ull;
        h ^= h >> 32;
        return static_cast<std::size_t>(h);
    }
};

struct PairState {
    bool hidden = false;
    bool outlineHidden = false;
    std::uint8_t confirm = 0;
    int dimension = 0;
    std::uint64_t scope = 0;
    Point lastPosition{};
    bool hasPosition = false;
};

struct Update {
    bool entityChanged = false;
    bool entityHidden = false;
    bool outlineChanged = false;
    bool outlineHidden = false;
};

// Two consecutive authoritative ticks confirm a full occlusion before any hide
// packet is sent. Recovery is immediate on the first unoccluded sample.
inline constexpr std::uint8_t ConfirmTicks = 2;
// A larger per-tick jump invalidates state and forces fresh confirmation.
inline constexpr float TeleportDistance = 4.f;

class StateModel {
    std::unordered_map<PairKey, PairState, PairKeyHash> pairs_;

    static Update transition(bool oldEntity, bool newEntity, bool oldOutline, bool newOutline) noexcept {
        Update out;
        out.entityChanged = oldEntity != newEntity;
        out.entityHidden = newEntity;
        out.outlineChanged = oldOutline != newOutline;
        out.outlineHidden = newOutline;
        return out;
    }

  public:
    void clear() noexcept { pairs_.clear(); }
    std::size_t size() const noexcept { return pairs_.size(); }

    std::size_t hiddenCount() const noexcept {
        std::size_t count = 0;
        for (auto const& entry : pairs_)
            if (entry.second.hidden) ++count;
        return count;
    }

    bool hidden(std::int64_t viewer, std::int64_t target) const noexcept {
        auto it = pairs_.find(PairKey{viewer, target});
        return it != pairs_.end() && it->second.hidden;
    }

    bool outlineHidden(std::int64_t viewer, std::int64_t target) const noexcept {
        auto it = pairs_.find(PairKey{viewer, target});
        return it != pairs_.end() && it->second.outlineHidden;
    }

    PairState const* state(std::int64_t viewer, std::int64_t target) const noexcept {
        auto it = pairs_.find(PairKey{viewer, target});
        return it == pairs_.end() ? nullptr : &it->second;
    }

    bool erasePair(std::int64_t viewer, std::int64_t target, bool* wasHidden = nullptr,
                   bool* wasOutlineHidden = nullptr) noexcept {
        auto it = pairs_.find(PairKey{viewer, target});
        if (it == pairs_.end()) return false;
        if (wasHidden) *wasHidden = it->second.hidden;
        if (wasOutlineHidden) *wasOutlineHidden = it->second.outlineHidden;
        pairs_.erase(it);
        return true;
    }

    // Records one observed pair. Entity hiding and outline hiding stay
    // independent: each follows fullyOccluded plus its own rule toggle.
    Update observe(std::int64_t viewer, std::int64_t target, int dimension, std::uint64_t scope, Point position,
                   bool eligible, bool fullyOccluded, bool allowEntity, bool allowOutline) {
        if (viewer == target || !eligible || (!allowEntity && !allowOutline)) {
            auto it = pairs_.find(PairKey{viewer, target});
            if (it == pairs_.end()) return {};
            bool const oldEntity = it->second.hidden;
            bool const oldOutline = it->second.outlineHidden;
            pairs_.erase(it);
            return transition(oldEntity, false, oldOutline, false);
        }
        PairKey const key{viewer, target};
        auto it = pairs_.find(key);
        if (it != pairs_.end()) {
            PairState& state = it->second;
            bool invalid = state.dimension != dimension || state.scope != scope;
            if (!invalid && state.hasPosition) {
                float const dx = position.x - state.lastPosition.x;
                float const dy = position.y - state.lastPosition.y;
                float const dz = position.z - state.lastPosition.z;
                float const distance = dx * dx + dy * dy + dz * dz;
                invalid = !std::isfinite(distance) || distance > TeleportDistance * TeleportDistance;
            }
            if (invalid || !fullyOccluded) {
                bool const oldEntity = state.hidden;
                bool const oldOutline = state.outlineHidden;
                pairs_.erase(it);
                return transition(oldEntity, false, oldOutline, false);
            }
            state.lastPosition = position;
            state.hasPosition = true;
            bool const oldEntity = state.hidden;
            bool const oldOutline = state.outlineHidden;
            if (state.confirm < (std::numeric_limits<std::uint8_t>::max)()) ++state.confirm;
            bool const confirmed = state.confirm >= ConfirmTicks;
            bool const newEntity = allowEntity && (oldEntity || confirmed);
            bool const newOutline = allowOutline && (oldOutline || confirmed);
            state.hidden = newEntity;
            state.outlineHidden = newOutline;
            return transition(oldEntity, newEntity, oldOutline, newOutline);
        }
        if (!fullyOccluded) return {};
        PairState state;
        state.dimension = dimension;
        state.scope = scope;
        state.lastPosition = position;
        state.hasPosition = true;
        state.confirm = 1;
        bool const confirmed = state.confirm >= ConfirmTicks;
        state.hidden = allowEntity && confirmed;
        state.outlineHidden = allowOutline && confirmed;
        bool const newEntity = state.hidden;
        bool const newOutline = state.outlineHidden;
        pairs_.emplace(key, state);
        return transition(false, newEntity, false, newOutline);
    }

    std::vector<PairKey> keysForViewer(std::int64_t viewer) const {
        std::vector<PairKey> out;
        for (auto const& entry : pairs_)
            if (entry.first.viewer == viewer) out.push_back(entry.first);
        return out;
    }

    // fn(PairKey const&, bool wasEntityHidden)
    template <class Pred, class Fn>
    void drainWhere(Pred&& predicate, Fn&& fn) {
        for (auto it = pairs_.begin(); it != pairs_.end();) {
            if (!predicate(it->first)) {
                ++it;
                continue;
            }
            PairKey key = it->first;
            bool const wasHidden = it->second.hidden;
            it = pairs_.erase(it);
            fn(key, wasHidden);
        }
    }

    template <class Fn>
    void drainViewer(std::int64_t viewer, Fn&& fn) {
        drainWhere([viewer](PairKey const& key) { return key.viewer == viewer; }, std::forward<Fn>(fn));
    }

    template <class Fn>
    void drainTarget(std::int64_t target, Fn&& fn) {
        drainWhere([target](PairKey const& key) { return key.target == target; }, std::forward<Fn>(fn));
    }
};
} // namespace bt::visibility