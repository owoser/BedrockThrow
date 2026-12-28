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
    bool outlineHidden = false;
    std::uint8_t confirm = 0;
    int dimension = 0;
    std::uint64_t scope = 0;
    Point lastPosition{};
    bool hasPosition = false;
};

struct Update {
    bool outlineChanged = false;
    bool outlineHidden = false;
};

inline constexpr std::uint8_t ConfirmTicks = 2;
inline constexpr float TeleportDistance = 4.f;

class StateModel {
    std::unordered_map<PairKey, PairState, PairKeyHash> pairs_;

  public:
    void clear() noexcept { pairs_.clear(); }
    std::size_t size() const noexcept { return pairs_.size(); }

    bool outlineHidden(std::int64_t viewer, std::int64_t target) const noexcept {
        auto it = pairs_.find(PairKey{viewer, target});
        return it != pairs_.end() && it->second.outlineHidden;
    }

    PairState const* state(std::int64_t viewer, std::int64_t target) const noexcept {
        auto it = pairs_.find(PairKey{viewer, target});
        return it == pairs_.end() ? nullptr : &it->second;
    }

    bool erasePair(std::int64_t viewer, std::int64_t target, bool* wasOutlineHidden = nullptr) noexcept {
        auto it = pairs_.find(PairKey{viewer, target});
        if (it == pairs_.end()) return false;
        if (wasOutlineHidden) *wasOutlineHidden = it->second.outlineHidden;
        pairs_.erase(it);
        return true;
    }

    Update observe(std::int64_t viewer, std::int64_t target, int dimension, std::uint64_t scope, Point position,
                   bool eligible, bool fullyOccluded, bool allowOutline) {
        if (viewer == target || !eligible || !allowOutline) {
            bool wasHidden = false;
            erasePair(viewer, target, &wasHidden);
            return Update{wasHidden, false};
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
                bool const wasHidden = state.outlineHidden;
                pairs_.erase(it);
                return Update{wasHidden, false};
            }
            state.lastPosition = position;
            state.hasPosition = true;
            bool const wasHidden = state.outlineHidden;
            if (state.confirm < (std::numeric_limits<std::uint8_t>::max)()) ++state.confirm;
            state.outlineHidden = wasHidden || state.confirm >= ConfirmTicks;
            return Update{wasHidden != state.outlineHidden, state.outlineHidden};
        }
        if (!fullyOccluded) return {};
        PairState state;
        state.dimension = dimension;
        state.scope = scope;
        state.lastPosition = position;
        state.hasPosition = true;
        state.confirm = 1;
        pairs_.emplace(key, state);
        return {};
    }

    std::vector<PairKey> keysForViewer(std::int64_t viewer) const {
        std::vector<PairKey> out;
        for (auto const& entry : pairs_)
            if (entry.first.viewer == viewer) out.push_back(entry.first);
        return out;
    }

    template <class Pred, class Fn>
    void drainWhere(Pred&& predicate, Fn&& fn) {
        for (auto it = pairs_.begin(); it != pairs_.end();) {
            if (!predicate(it->first)) {
                ++it;
                continue;
            }
            PairKey key = it->first;
            bool const wasHidden = it->second.outlineHidden;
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
