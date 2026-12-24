// SPDX-License-Identifier: GPL-3.0-only
#include "SmokeWake.h"
#ifndef BT_SMOKE_WAKE_UNIT_TEST
#include "Smoke.h"
#include "mc/world/actor/Actor.h"
#include "mc/world/actor/ActorCategory.h"
#include "mc/world/actor/ActorType.h"
#include "mc/world/level/BlockSource.h"
#include "mc/world/level/Level.h"
#include "mc/world/level/dimension/Dimension.h"
#include "mc/world/phys/AABB.h"
#endif
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <mutex>
#include <optional>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace bt::smoke {
bool anyActive();

namespace wake {
namespace {

constexpr float QueryMargin = 4.0f;
constexpr float MaxSweepDistance = 8.0f;
constexpr float MaxSweepSquared = MaxSweepDistance * MaxSweepDistance;
constexpr float MinMoveSquared = 1.0e-6f;
constexpr float BoundsEpsilon = 1.0e-4f;
constexpr std::size_t MaxBoundsPerTick = 32;
constexpr std::size_t MaxActorsPerTick = 1024;

struct TrackedActor {
    int dimension = 0;
    Vec3 center{};
    std::uint64_t tick = 0;
};

std::mutex stateMutex;
std::unordered_map<std::uint64_t, TrackedActor> tracked;
std::atomic_bool hasState{false};

bool finiteVec(Vec3 const& value) {
    return std::isfinite(value.x) && std::isfinite(value.y) && std::isfinite(value.z);
}
float squaredDistance(Vec3 const& a, Vec3 const& b) {
    float dx = a.x - b.x;
    float dy = a.y - b.y;
    float dz = a.z - b.z;
    return dx * dx + dy * dy + dz * dz;
}
Vec3 subtract(Vec3 const& value, Vec3 const& delta) {
    return Vec3{value.x - delta.x, value.y - delta.y, value.z - delta.z};
}
bool validBounds(WakeBounds const& value) {
    return finiteVec(value.min) && finiteVec(value.max) && value.min.x <= value.max.x &&
           value.min.y <= value.max.y && value.min.z <= value.max.z;
}
bool overlapsWake(Vec3 const& previous, Vec3 const& current, Vec3 const& halfSize, int dimension,
                  std::vector<WakeBounds> const& bounds) {
    float minX = std::min(previous.x, current.x) - std::abs(halfSize.x);
    float maxX = std::max(previous.x, current.x) + std::abs(halfSize.x);
    float minY = std::min(previous.y, current.y) - std::abs(halfSize.y);
    float maxY = std::max(previous.y, current.y) + std::abs(halfSize.y);
    float minZ = std::min(previous.z, current.z) - std::abs(halfSize.z);
    float maxZ = std::max(previous.z, current.z) + std::abs(halfSize.z);
    for (auto const& bound : bounds) {
        if (bound.dimension != dimension) continue;
        if (maxX < bound.min.x - BoundsEpsilon || minX > bound.max.x + BoundsEpsilon) continue;
        if (maxY < bound.min.y - BoundsEpsilon || minY > bound.max.y + BoundsEpsilon) continue;
        if (maxZ < bound.min.z - BoundsEpsilon || minZ > bound.max.z + BoundsEpsilon) continue;
        return true;
    }
    return false;
}

} // namespace

void clear() {
    std::lock_guard lock(stateMutex);
    tracked.clear();
    hasState.store(false, std::memory_order_relaxed);
}

void tick(Level& level, std::uint64_t now) {
    // The caller invokes this after Smoke.cpp's idle early return, outside its
    // state guard, and before world.step. No Smoke lock is held here while
    // local world queries or disturb calls are performed.
    if (!bt::smoke::anyActive()) {
        if (hasState.load(std::memory_order_relaxed)) clear();
        return;
    }
    auto bounds = bt::smoke::wakeBounds();
    std::vector<WakeBounds> usable;
    usable.reserve(std::min(bounds.size(), MaxBoundsPerTick));
    for (auto const& bound : bounds) {
        if (usable.size() >= MaxBoundsPerTick) break;
        if (!validBounds(bound)) continue;
        bool duplicate = false;
        for (auto const& existing : usable) {
            if (existing.dimension == bound.dimension && existing.min.x == bound.min.x &&
                existing.min.y == bound.min.y && existing.min.z == bound.min.z &&
                existing.max.x == bound.max.x && existing.max.y == bound.max.y && existing.max.z == bound.max.z) {
                duplicate = true;
                break;
            }
        }
        if (!duplicate) usable.push_back(bound);
    }
    if (usable.empty()) {
        if (hasState.load(std::memory_order_relaxed)) clear();
        return;
    }

    std::unordered_map<std::uint64_t, TrackedActor> previous;
    {
        std::lock_guard lock(stateMutex);
        previous = std::move(tracked);
        tracked.clear();
        hasState.store(false, std::memory_order_relaxed);
    }
    std::unordered_map<std::uint64_t, TrackedActor> next;
    next.reserve(std::min<std::size_t>(previous.size() + MaxActorsPerTick, MaxActorsPerTick));
    std::unordered_set<std::uint64_t> seenThisTick;
    seenThisTick.reserve(std::min<std::size_t>(previous.size() + 64, MaxActorsPerTick));
    std::size_t processed = 0;
    bool exhausted = false;

    for (auto const& bound : usable) {
        if (exhausted) break;
        auto dimension = level.getDimension(DimensionType(bound.dimension)).lock();
        if (!dimension) continue;
        auto& region = dimension->getBlockSourceFromMainChunkSource();
        AABB query{Vec3{bound.min.x - QueryMargin, bound.min.y - QueryMargin, bound.min.z - QueryMargin},
                   Vec3{bound.max.x + QueryMargin, bound.max.y + QueryMargin, bound.max.z + QueryMargin}};
        auto actors = region.getEntities(query, 0.f, ActorType::TypeMask, false);
        for (auto* actor : actors) {
            if (!actor) continue;
            int actorDimension = static_cast<int>(actor->getDimensionId());
            if (actorDimension != bound.dimension) continue;
            if (!actor->isAlive() || actor->isSpectator()) continue;
            bool player = actor->isPlayer();
            if (!player && !actor->hasCategory(ActorCategory::Mob)) continue;
            auto idValue = actor->getOrCreateUniqueID();
            if (idValue == ActorUniqueID::INVALID_ID()) continue;
            std::uint64_t id = static_cast<std::uint64_t>(idValue.rawID);
            if (!seenThisTick.insert(id).second) continue;
            if (processed >= MaxActorsPerTick) {
                exhausted = true;
                break;
            }
            ++processed;
            AABB box = actor->getAABB();
            if (!finiteVec(box.min) || !finiteVec(box.max) || box.min.x > box.max.x || box.min.y > box.max.y ||
                box.min.z > box.max.z)
                continue;
            Vec3 center{(box.min.x + box.max.x) * .5f, (box.min.y + box.max.y) * .5f,
                        (box.min.z + box.max.z) * .5f};
            Vec3 half{(box.max.x - box.min.x) * .5f, (box.max.y - box.min.y) * .5f,
                      (box.max.z - box.min.z) * .5f};
            Vec3 previousCenter{};
            bool havePrevious = false;
            auto old = previous.find(id);
            if (old != previous.end() && old->second.dimension == actorDimension && old->second.tick < now &&
                now - old->second.tick == 1) {
                previousCenter = old->second.center;
                havePrevious = true;
            } else {
                // On first acquisition, use the engine's real position delta as
                // the previous center. A finite delta over the teleport guard
                // becomes a fresh baseline rather than a cross-map line.
                Vec3 delta = actor->getPosDelta();
                if (finiteVec(delta)) {
                    float deltaSquared = delta.x * delta.x + delta.y * delta.y + delta.z * delta.z;
                    if (deltaSquared > MinMoveSquared && deltaSquared <= MaxSweepSquared) {
                        previousCenter = subtract(center, delta);
                        havePrevious = true;
                    }
                }
            }
            if (havePrevious) {
                float movedSquared = squaredDistance(previousCenter, center);
                if (movedSquared > MaxSweepSquared || movedSquared <= MinMoveSquared) havePrevious = false;
            }
            if (havePrevious && overlapsWake(previousCenter, center, half, actorDimension, usable)) {
                bt::smoke::disturb(actorDimension, previousCenter, center, half, player);
            }
            next.insert_or_assign(id, TrackedActor{actorDimension, center, now});
        }
    }
    {
        std::lock_guard lock(stateMutex);
        tracked = std::move(next);
        hasState.store(!tracked.empty(), std::memory_order_relaxed);
    }
}

} // namespace wake
} // namespace bt::smoke
