// SPDX-License-Identifier: GPL-3.0-only
#include "SmokeWake.h"
#include "Scope.h"
#ifndef BT_SMOKE_WAKE_UNIT_TEST
#include "Smoke.h"
#include "ll/api/io/Logger.h"
#include "ll/api/mod/NativeMod.h"
#include "mc/world/actor/Actor.h"
#include "mc/world/actor/ActorCategory.h"
#include "mc/world/actor/ActorType.h"
#include "mc/world/actor/player/Player.h"
#include "mc/world/level/BlockSource.h"
#include "mc/world/level/Level.h"
#include "mc/world/level/dimension/Dimension.h"
#include "mc/world/phys/AABB.h"
#endif
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <mutex>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace bt::smoke {
bool anyActive();

namespace wake {
namespace {

constexpr float MaxSweepDistance = 8.0f;
constexpr float MaxSweepSquared = MaxSweepDistance * MaxSweepDistance;
constexpr float MaxSmokeWalkRadius = 2.0f;
constexpr float MinMoveSquared = 1.0e-6f;
constexpr float BoundsEpsilon = 1.0e-4f;
// The production global live-effect limit is at most 192. At 32 bounds per
// tick, the worst production revisit interval is ceil(192 / 32) = 6 ticks, so
// 20 ticks retains prior positions across more than three complete rotations.
constexpr std::uint64_t MaxTrackedGapTicks = 20;
constexpr std::size_t MaxBoundsPerTick = 32;
constexpr std::size_t MaxActorsPerTick = 1024;

struct TrackedActor {
    int dimension = 0;
    Vec3 center{};
    std::uint64_t tick = 0;
    std::uint64_t scopeId = 0;
};

struct Candidate {
    Actor* actor = nullptr;
    std::uint64_t id = 0;
    int dimension = 0;
    std::uint64_t scopeId = 0;
};

struct BoundQuery {
    WakeBounds const* bound = nullptr;
    AABB query{};
    bool resolved = false;
};

struct WakeDebugSample {
    std::size_t bounds = 0, invalid = 0, duplicate = 0, usable = 0;
    std::size_t dimensions = 0, missingDimensions = 0;
    std::size_t regionQueries = 0, regionActors = 0, regionPlayers = 0, regionMobs = 0;
    std::size_t playersSeen = 0, playersInDimension = 0, playersNear = 0, playersAccepted = 0;
    std::size_t filtered = 0, duplicateCandidates = 0;
    std::size_t candidates = 0, selected = 0, tracked = 0;
    std::size_t moved = 0, teleports = 0, stationary = 0, overlap = 0, disturbed = 0;
    std::size_t playerDisturb = 0, mobDisturb = 0;
};

std::mutex stateMutex;
std::unordered_map<std::uint64_t, TrackedActor> tracked;
// Diagnostic last-batch size for rotation probes; scheduling itself uses the
// per-actor last-visit order below so changing candidate lists cannot starve.
std::size_t actorCursor = 0;
std::size_t boundCursor = 0;
std::uint64_t lastTick = 0;
bool haveLastTick = false;
std::uint64_t debugNextTick = 0;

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
float wakeRadius(WakeBounds const& value) {
    if (!std::isfinite(value.walkRadius) || value.walkRadius <= 0.f) return MaxSmokeWalkRadius;
    return std::clamp(value.walkRadius, 0.f, MaxSmokeWalkRadius);
}
bool validBounds(WakeBounds const& value) {
    return finiteVec(value.min) && finiteVec(value.max) && std::isfinite(value.walkRadius) &&
           value.walkRadius >= 0.f && value.min.x <= value.max.x && value.min.y <= value.max.y &&
           value.min.z <= value.max.z;
}
AABB queryFor(WakeBounds const& bound) {
    float const margin = MaxSweepDistance + wakeRadius(bound);
    return AABB{Vec3{bound.min.x - margin, bound.min.y - margin, bound.min.z - margin},
                Vec3{bound.max.x + margin, bound.max.y + margin, bound.max.z + margin}};
}
bool overlapsBox(AABB const& a, AABB const& b) {
    return !(a.max.x < b.min.x || a.min.x > b.max.x || a.max.y < b.min.y || a.min.y > b.max.y ||
             a.max.z < b.min.z || a.min.z > b.max.z);
}
std::uint64_t actorScopeId(Actor const& actor) {
#ifndef BT_SMOKE_WAKE_UNIT_TEST
    return bt::scope::of(actor.getOrCreateUniqueID().rawID);
#else
    (void)actor;
    return 0;
#endif
}
bool actorSpectating(Actor const& actor) {
    if (actor.isSpectator()) return true;
#ifndef BT_SMOKE_WAKE_UNIT_TEST
    return bt::scope::spectator(actor.getOrCreateUniqueID().rawID);
#else
    return false;
#endif
}
bool overlapsWake(Vec3 const& previous, Vec3 const& current, Vec3 const& halfSize, int dimension,
                  std::uint64_t scopeId, std::vector<WakeBounds> const& bounds) {
    float const lowX = std::min(previous.x, current.x);
    float const highX = std::max(previous.x, current.x);
    float const lowY = std::min(previous.y, current.y);
    float const highY = std::max(previous.y, current.y);
    float const lowZ = std::min(previous.z, current.z);
    float const highZ = std::max(previous.z, current.z);
    float const halfX = std::abs(halfSize.x);
    float const halfY = std::abs(halfSize.y);
    float const halfZ = std::abs(halfSize.z);
    for (auto const& bound : bounds) {
        if (bound.dimension != dimension || bound.scopeId != scopeId) continue;
        float const radius = wakeRadius(bound);
        float const extentX = std::max(halfX, radius);
        float const extentY = std::max(halfY, radius);
        float const extentZ = std::max(halfZ, radius);
        if (highX + extentX < bound.min.x - BoundsEpsilon || lowX - extentX > bound.max.x + BoundsEpsilon)
            continue;
        if (highY + extentY < bound.min.y - BoundsEpsilon || lowY - extentY > bound.max.y + BoundsEpsilon)
            continue;
        if (highZ + extentZ < bound.min.z - BoundsEpsilon || lowZ - extentZ > bound.max.z + BoundsEpsilon)
            continue;
        return true;
    }
    return false;
}
void clearTrackedLocked() {
    tracked.clear();
    actorCursor = 0;
    boundCursor = 0;
}

#ifndef BT_SMOKE_WAKE_UNIT_TEST
bool debugEnabled() {
    static bool const enabled = [] {
        char* value = nullptr;
        if (_dupenv_s(&value, nullptr, "BT_SMOKE_DEBUG") != 0) return false;
        bool result = value && *value && std::string_view(value) != "0";
        std::free(value);
        return result;
    }();
    return enabled;
}
bool debugDue(std::uint64_t now) {
    if (!debugEnabled()) return false;
    std::lock_guard lock(stateMutex);
    if (debugNextTick && now < debugNextTick) return false;
    debugNextTick = now + 20;
    return true;
}
void logWakeDebug(std::uint64_t now, WakeDebugSample const& d) {
    if (!debugDue(now)) return;
    auto mod = ll::mod::NativeMod::current();
    if (!mod) return;
    mod->getLogger().debug(
        "BT smoke wake tick={} bounds={} usable={} invalid={} dup={} dims={}/{} region={} "
        "actors={} r_players={} r_mobs={} players_seen={} players_dim={} players_near={} "
        "players_ok={} filtered={} cand_dup={} candidates={} selected={} tracked={} moved={} "
        "teleport={} stationary={} overlap={} disturb={} disturb_p={} disturb_m={}",
        now, d.bounds, d.usable, d.invalid, d.duplicate, d.dimensions, d.missingDimensions,
        d.regionQueries, d.regionActors, d.regionPlayers, d.regionMobs, d.playersSeen,
        d.playersInDimension, d.playersNear, d.playersAccepted, d.filtered, d.duplicateCandidates,
        d.candidates, d.selected, d.tracked, d.moved, d.teleports, d.stationary, d.overlap,
        d.disturbed, d.playerDisturb, d.mobDisturb);
}
#else
void logWakeDebug(std::uint64_t, WakeDebugSample const&) {}
#endif

} // namespace

void clear() {
    std::lock_guard lock(stateMutex);
    clearTrackedLocked();
    lastTick = 0;
    haveLastTick = false;
    debugNextTick = 0;
}

void tick(Level& level, std::uint64_t now) {
    // The caller invokes this after Smoke.cpp's idle early return, outside its
    // state guard, and before world.step. No Smoke lock is held here while
    // local world queries or disturb calls are performed.
    {
        std::lock_guard lock(stateMutex);
        if (haveLastTick && now == lastTick) return;
        lastTick = now;
        haveLastTick = true;
    }
    if (!bt::smoke::anyActive()) {
        std::lock_guard lock(stateMutex);
        clearTrackedLocked();
        return;
    }
    WakeDebugSample debug;
    auto bounds = bt::smoke::wakeBounds();
    debug.bounds = bounds.size();
    std::vector<WakeBounds> allBounds;
    allBounds.reserve(bounds.size());
    for (auto const& bound : bounds) {
        if (!validBounds(bound)) {
            ++debug.invalid;
            continue;
        }
        bool duplicate = false;
        for (auto const& existing : allBounds) {
            if (existing.dimension == bound.dimension && existing.scopeId == bound.scopeId &&
                existing.min.x == bound.min.x &&
                existing.min.y == bound.min.y && existing.min.z == bound.min.z &&
                existing.max.x == bound.max.x && existing.max.y == bound.max.y && existing.max.z == bound.max.z &&
                wakeRadius(existing) == wakeRadius(bound)) {
                duplicate = true;
                break;
            }
        }
        if (duplicate) {
            ++debug.duplicate;
            continue;
        }
        allBounds.push_back(bound);
    }
    if (allBounds.empty()) {
        {
            std::lock_guard lock(stateMutex);
            clearTrackedLocked();
        }
        logWakeDebug(now, debug);
        return;
    }
    std::sort(allBounds.begin(), allBounds.end(), [](WakeBounds const& a, WakeBounds const& b) {
        if (a.dimension != b.dimension) return a.dimension < b.dimension;
        if (a.scopeId != b.scopeId) return a.scopeId < b.scopeId;
        if (a.min.x != b.min.x) return a.min.x < b.min.x;
        if (a.min.y != b.min.y) return a.min.y < b.min.y;
        if (a.min.z != b.min.z) return a.min.z < b.min.z;
        if (a.max.x != b.max.x) return a.max.x < b.max.x;
        if (a.max.y != b.max.y) return a.max.y < b.max.y;
        if (a.max.z != b.max.z) return a.max.z < b.max.z;
        return wakeRadius(a) < wakeRadius(b);
    });

    std::unordered_map<std::uint64_t, TrackedActor> previous;
    std::size_t boundsStart = 0;
    {
        std::lock_guard lock(stateMutex);
        previous = std::move(tracked);
        tracked.clear();
        boundsStart = boundCursor % allBounds.size();
    }

    std::size_t const boundBatch = std::min<std::size_t>(allBounds.size(), MaxBoundsPerTick);
    std::vector<WakeBounds> usable;
    usable.reserve(boundBatch);
    for (std::size_t i = 0; i < boundBatch; ++i) usable.push_back(allBounds[(boundsStart + i) % allBounds.size()]);
    std::size_t const nextBoundCursor = (boundsStart + boundBatch) % allBounds.size();
    debug.usable = usable.size();

    std::vector<Candidate> candidates;
    std::unordered_set<std::uint64_t> candidateIds;
    auto addCandidate = [&](Actor& actor, int actorDimension, std::uint64_t scopeId) {
        if (!actor.isAlive() || actorSpectating(actor)) {
            ++debug.filtered;
            return false;
        }
        bool player = actor.isPlayer();
        if (!player && !actor.hasCategory(ActorCategory::Mob)) {
            ++debug.filtered;
            return false;
        }
        auto idValue = actor.getOrCreateUniqueID();
        if (idValue == ActorUniqueID::INVALID_ID()) {
            ++debug.filtered;
            return false;
        }
        std::uint64_t id = static_cast<std::uint64_t>(idValue.rawID);
        if (!candidateIds.insert(id).second) {
            ++debug.duplicateCandidates;
            return false;
        }
        candidates.push_back(Candidate{&actor, id, actorDimension, scopeId});
        return true;
    };

    std::array<BoundQuery, MaxBoundsPerTick> boundQueries{};
    std::size_t boundQueryCount = 0;
    for (auto const& bound : usable) {
        BoundQuery& entry = boundQueries[boundQueryCount++];
        entry.bound = &bound;
        entry.query = queryFor(bound);
        auto dimension = level.getDimension(DimensionType(bound.dimension)).lock();
        if (!dimension) {
            ++debug.missingDimensions;
            continue;
        }
        ++debug.dimensions;
        entry.resolved = true;
        auto& region = dimension->getBlockSourceFromMainChunkSource();
        ++debug.regionQueries;
        auto actors = region.getEntities(entry.query, 0.f, ActorType::TypeMask, false);
        debug.regionActors += actors.size();
        for (auto* actor : actors) {
            if (!actor) {
                ++debug.filtered;
                continue;
            }
            int actorDimension = static_cast<int>(actor->getDimensionId());
            if (actorDimension != bound.dimension) {
                ++debug.filtered;
                continue;
            }
            if (actor->isPlayer()) ++debug.regionPlayers;
            else ++debug.regionMobs;
            if (actorScopeId(*actor) == bound.scopeId) addCandidate(*actor, actorDimension, bound.scopeId);
        }
    }

    // BlockSource::getEntities enumerates LevelChunk::mEntities. Players are
    // owned by Level rather than the chunk entity list, so collect them from
    // the level once and spatially match them against the same bound batch.
    if (boundQueryCount != 0) {
        level.forEachPlayer([&](Player& player) {
            ++debug.playersSeen;
            Actor& actor = player;
            if (!actor.isAlive() || actorSpectating(actor)) {
                ++debug.filtered;
                return true;
            }
            AABB box = actor.getAABB();
            if (!finiteVec(box.min) || !finiteVec(box.max) || box.min.x > box.max.x ||
                box.min.y > box.max.y || box.min.z > box.max.z) {
                ++debug.filtered;
                return true;
            }
            int dimension = static_cast<int>(actor.getDimensionId());
            std::uint64_t const scopeId = actorScopeId(actor);
            bool inDimension = false;
            bool nearBound = false;
            for (std::size_t i = 0; i < boundQueryCount; ++i) {
                auto const& query = boundQueries[i];
                if (!query.resolved || query.bound->dimension != dimension) continue;
                inDimension = true;
                if (query.bound->scopeId == scopeId && overlapsBox(box, query.query)) {
                    nearBound = true;
                    break;
                }
            }
            if (inDimension) ++debug.playersInDimension;
            if (!nearBound) return true;
            ++debug.playersNear;
            if (addCandidate(actor, dimension, scopeId)) ++debug.playersAccepted;
            return true;
        });
    }
    debug.candidates = candidates.size();

    if (candidates.empty()) {
        std::unordered_map<std::uint64_t, TrackedActor> next;
        for (auto const& [id, state] : previous) {
            if (state.tick < now && now - state.tick <= MaxTrackedGapTicks) next.emplace(id, state);
        }
        {
            std::lock_guard lock(stateMutex);
            tracked = std::move(next);
            actorCursor = 0;
            boundCursor = nextBoundCursor;
            debug.tracked = tracked.size();
        }
        logWakeDebug(now, debug);
        return;
    }

    struct RankedCandidate {
        std::size_t index = 0;
        std::uint64_t visited = 0;
        std::uint64_t id = 0;
    };
    std::vector<RankedCandidate> ranked;
    ranked.reserve(candidates.size());
    for (std::size_t i = 0; i < candidates.size(); ++i) {
        auto old = previous.find(candidates[i].id);
        ranked.push_back(RankedCandidate{
            i, old == previous.end() ? 0 : old->second.tick, candidates[i].id});
    }
    auto oldestFirst = [](RankedCandidate const& a, RankedCandidate const& b) {
        if (a.visited != b.visited) return a.visited < b.visited;
        return a.id < b.id;
    };
    std::size_t const selectedCount = std::min<std::size_t>(ranked.size(), MaxActorsPerTick);
    debug.selected = selectedCount;
    if (selectedCount < ranked.size())
        std::partial_sort(ranked.begin(), ranked.begin() + selectedCount, ranked.end(), oldestFirst);
    else
        std::sort(ranked.begin(), ranked.end(), oldestFirst);
    std::vector<std::size_t> order;
    order.reserve(selectedCount);
    std::vector<unsigned char> selected(candidates.size(), 0);
    for (std::size_t i = 0; i < selectedCount; ++i) {
        std::size_t const index = ranked[i].index;
        selected[index] = 1;
        order.push_back(index);
    }

    std::unordered_map<std::uint64_t, TrackedActor> next;
    next.reserve(std::min<std::size_t>(candidates.size(), previous.size() + MaxActorsPerTick));
    for (std::size_t index : order) {
        auto const& candidate = candidates[index];
        Actor* actor = candidate.actor;
        AABB box = actor->getAABB();
        if (!finiteVec(box.min) || !finiteVec(box.max) || box.min.x > box.max.x || box.min.y > box.max.y ||
            box.min.z > box.max.z) {
            ++debug.filtered;
            continue;
        }
        Vec3 center{(box.min.x + box.max.x) * .5f, (box.min.y + box.max.y) * .5f,
                    (box.min.z + box.max.z) * .5f};
        Vec3 half{(box.max.x - box.min.x) * .5f, (box.max.y - box.min.y) * .5f,
                  (box.max.z - box.min.z) * .5f};
        Vec3 previousCenter{};
        bool havePrevious = false;
        auto old = previous.find(candidate.id);
        if (old != previous.end() && old->second.dimension == candidate.dimension &&
            old->second.scopeId == candidate.scopeId && old->second.tick < now &&
            now - old->second.tick <= MaxTrackedGapTicks) {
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
            if (movedSquared > MaxSweepSquared) {
                ++debug.teleports;
                havePrevious = false;
            } else if (movedSquared <= MinMoveSquared) {
                ++debug.stationary;
                havePrevious = false;
            } else {
                ++debug.moved;
            }
        }
        if (havePrevious &&
            overlapsWake(previousCenter, center, half, candidate.dimension, candidate.scopeId, usable)) {
            bool player = actor->isPlayer();
            ++debug.overlap;
#ifdef BT_SMOKE_WAKE_UNIT_TEST
            using Disturb5 = void (*)(int, Vec3 const&, Vec3 const&, Vec3 const&, bool);
            static_cast<Disturb5>(&bt::smoke::disturb)(candidate.dimension, previousCenter, center, half, player);
#else
            bt::smoke::disturb(candidate.dimension, previousCenter, center, half, player, candidate.scopeId);
#endif
            ++debug.disturbed;
            if (player) ++debug.playerDisturb;
            else ++debug.mobDisturb;
        }
        next.insert_or_assign(candidate.id, TrackedActor{candidate.dimension, center, now, candidate.scopeId});
    }
    // Keep the last known state for actors outside this tick's rotating batch
    // so the next batch still compares against their real prior position.
    for (std::size_t i = 0; i < candidates.size(); ++i) {
        if (selected[i]) continue;
        auto const& candidate = candidates[i];
        auto old = previous.find(candidate.id);
        if (old != previous.end() && old->second.dimension == candidate.dimension &&
            old->second.scopeId == candidate.scopeId && old->second.tick < now &&
            now - old->second.tick <= MaxTrackedGapTicks)
            next.try_emplace(candidate.id, old->second);
    }
    // Bounds outside this tick's rotation were not queried. Keep their last
    // tracked position briefly so the actor sweep resumes when that bound is
    // selected again instead of treating the return as a fresh baseline.
    for (auto const& [id, state] : previous) {
        if (next.contains(id) || candidateIds.contains(id)) continue;
        if (state.tick < now && now - state.tick <= MaxTrackedGapTicks) next.try_emplace(id, state);
    }

    {
        std::lock_guard lock(stateMutex);
        debug.tracked = next.size();
        tracked = std::move(next);
        actorCursor = selectedCount;
        boundCursor = nextBoundCursor;
    }
    logWakeDebug(now, debug);
}

} // namespace wake
} // namespace bt::smoke
