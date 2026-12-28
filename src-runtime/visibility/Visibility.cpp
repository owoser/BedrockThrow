// SPDX-License-Identifier: GPL-3.0-only
#include "Visibility.h"
#include "Occlusion.h"
#include "VisibilityState.h"
#include "Packets.h"
#include "config/Rules.h"
#ifndef BT_VISIBILITY_UNIT_TEST
#include "Panel.h"
#include "Scope.h"
#include "Smoke.h"
#include "SmokeWake.h"
#include "mc/deps/core/math/Vec3.h"
#include "mc/legacy/ActorUniqueID.h"
#include "mc/world/actor/Actor.h"
#include "mc/world/actor/ActorCategory.h"
#include "mc/world/actor/ActorType.h"
#include "mc/world/actor/player/Player.h"
#include "mc/world/level/BlockSource.h"
#include "mc/world/level/Level.h"
#include "mc/world/level/dimension/Dimension.h"
#include "mc/world/phys/AABB.h"
#else
namespace bt::panel {
Rules const& current();
}
#endif
#include <atomic>
#include <cmath>
#include <cstdint>
#include <mutex>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace bt::visibility {
namespace {
constexpr float ViewerTeleportDistance = 8.f;

struct ViewerTrack {
    int dimension = 0;
    Point position{};
};

std::mutex stateMutex;
StateModel model;
std::unordered_map<std::int64_t, ViewerTrack> viewers;
std::atomic_bool activeFlag{false};

Point toPoint(float x, float y, float z) noexcept { return Point{x, y, z}; }

Box fallbackBox(Point position) noexcept {
    return Box{{position.x - .3f, position.y, position.z - .3f},
               {position.x + .3f, position.y + 1.8f, position.z + .3f}};
}

bool validActorId(std::int64_t id) noexcept { return id != 0 && id != -1; }

bool isOutlineTarget(Actor& actor) {
    if (actor.isSpectator()) return false;
    return actor.isPlayer() || actor.hasCategory(ActorCategory::Mob);
}

bool rayOccluded(int dimension, Vec3 const& eye, Point sample, std::uint64_t scopeId) {
    Vec3 const target{sample.x, sample.y, sample.z};
    bt::smoke::SegmentInfluence influence = bt::smoke::segmentInfluence(dimension, eye, target, scopeId);
    if (!(influence.coverThickness > 0.f) || !std::isfinite(influence.coverThickness)) return false;
    float coverSum = 0.f;
    float normalized = 0.f;
    for (auto const& volume : influence.volumes) {
        if (!volume.aiCover) continue;
        if (!(volume.thickness > 0.f) || !std::isfinite(volume.thickness)) continue;
        coverSum += volume.thickness;
        normalized += volume.thickness / occlusionThreshold(volume.occlusionMilli);
    }
    return smokeCoverLoad(influence.coverThickness, coverSum, normalized) >= 1.f;
}

bool targetsFullyOccluded(int dimension, Vec3 const& eye, Box const& target, Boxes const& boxes,
                          std::uint64_t scopeId) {
    Point const eyePoint{eye.x, eye.y, eye.z};
    return fullyOccluded(target, eyePoint, [&](Point const& from, Point const& sample) {
        bool nearSmoke = false;
        for (auto const& box : boxes) {
            if (segmentIntersectsBox(from, sample, box)) {
                nearSmoke = true;
                break;
            }
        }
        return nearSmoke && rayOccluded(dimension, eye, sample, scopeId);
    });
}

void clearSmokeOutlineState() {
    std::lock_guard lock(stateMutex);
    model.clear();
    viewers.clear();
}
} // namespace

bool enable() {
    bool const ok = packets::enable();
    {
        std::lock_guard lock(stateMutex);
        model.clear();
        viewers.clear();
        activeFlag.store(ok, std::memory_order_release);
    }
    if (!ok) packets::disable();
    return ok;
}

void disable() {
    activeFlag.store(false, std::memory_order_release);
    clearSmokeOutlineState();
    packets::disable();
}

void clear() {
    clearSmokeOutlineState();
    packets::clear();
}

void forget(std::int64_t actorId) {
    if (!validActorId(actorId)) return;
    {
        std::lock_guard lock(stateMutex);
        model.drainWhere([actorId](PairKey const& key) { return key.viewer == actorId || key.target == actorId; },
                         [](PairKey const&, bool) {});
        viewers.erase(actorId);
    }
    packets::forget(actorId);
}

bool hidden(std::int64_t viewerId, std::int64_t targetId) {
    (void)viewerId;
    (void)targetId;
    return false;
}

bool outlineHidden(std::int64_t viewerId, std::int64_t targetId) {
    if (viewerId == targetId || !validActorId(viewerId) || !validActorId(targetId)) return false;
    std::lock_guard lock(stateMutex);
    PairState const* state = model.state(viewerId, targetId);
    if (!state || !state->outlineHidden || !bt::scope::alive(state->scope)) return false;
    return bt::scope::of(viewerId) == state->scope && bt::scope::of(targetId) == state->scope;
}

void tick(Level& level) {
    if (!activeFlag.load(std::memory_order_acquire)) return;
    if (!bt::smoke::anyActive()) {
        clearSmokeOutlineState();
        return;
    }
    auto const allBounds = bt::smoke::wakeBounds();
    if (allBounds.empty()) {
        clearSmokeOutlineState();
        return;
    }
    bool const hideOutlines = bt::panel::current()[rule::smokeHideOutlines] >= .5f;

    std::vector<Player*> players;
    level.forEachPlayer([&](Player& player) {
        players.push_back(&player);
        return true;
    });

    std::unordered_set<std::int64_t> activeViewers;
    for (Player* viewerPtr : players) {
        if (!viewerPtr) continue;
        Player& viewer = *viewerPtr;
        Actor& viewerActor = viewer;
        if (!viewerActor.mInitialized || viewerActor.mRemoved) continue;
        std::int64_t const viewerId = viewerActor.getOrCreateUniqueID().rawID;
        if (!validActorId(viewerId)) continue;
        activeViewers.insert(viewerId);
        int const dimension = static_cast<int>(viewerActor.getDimensionId());
        std::uint64_t const scopeId = bt::scope::of(viewerId);
        Vec3 const eye = viewerActor.getEyePos();
        Point const viewerPos = toPoint(viewerActor.getPosition().x, viewerActor.getPosition().y,
                                        viewerActor.getPosition().z);

        std::vector<PairKey> previous;
        bool reset = false;
        {
            std::lock_guard lock(stateMutex);
            bool const scopeValid = !scopeId || bt::scope::alive(scopeId);
            bool const alive = viewerActor.isAlive();
            bool teleported = false;
            if (auto it = viewers.find(viewerId); it != viewers.end()) {
                auto const& track = it->second;
                float const dx = viewerPos.x - track.position.x;
                float const dy = viewerPos.y - track.position.y;
                float const dz = viewerPos.z - track.position.z;
                float const moved = dx * dx + dy * dy + dz * dz;
                teleported = track.dimension != dimension || !std::isfinite(moved) ||
                             moved > ViewerTeleportDistance * ViewerTeleportDistance;
            }
            if (!scopeValid || !alive || teleported) {
                reset = true;
                model.drainViewer(viewerId, [](PairKey const&, bool) {});
                viewers.erase(viewerId);
            }
            if (scopeValid && alive) viewers[viewerId] = ViewerTrack{dimension, viewerPos};
            if (!reset) previous = model.keysForViewer(viewerId);
        }
        if (reset) continue;

        Boxes boxes;
        boxes.reserve(allBounds.size());
        for (auto const& bound : allBounds) {
            if (bound.dimension != dimension || bound.scopeId != scopeId) continue;
            Box box{{bound.min.x, bound.min.y, bound.min.z}, {bound.max.x, bound.max.y, bound.max.z}};
            if (valid(box)) boxes.push_back(box);
        }
        if (boxes.empty() || !hideOutlines) {
            std::lock_guard lock(stateMutex);
            for (auto const& key : previous) model.erasePair(key.viewer, key.target);
            continue;
        }
        bool const eyeDense = bt::smoke::occludes(dimension, eye, eye, 1.f, scopeId);

        std::unordered_set<std::int64_t> candidateIds;
        candidateIds.reserve(players.size() + 16);
        for (Player* other : players) {
            if (!other || other == &viewer) continue;
            Actor& actor = *other;
            if (!actor.mInitialized || actor.mRemoved || !actor.isAlive()) continue;
            if (static_cast<int>(actor.getDimensionId()) != dimension) continue;
            auto const id = actor.getOrCreateUniqueID().rawID;
            if (validActorId(id) && bt::scope::of(id) == scopeId) candidateIds.insert(id);
        }
        for (auto id : packets::tracked(viewer))
            if (validActorId(id)) candidateIds.insert(id);

        std::unordered_set<PairKey, PairKeyHash> visited;
        visited.reserve(candidateIds.size() * 2 + 4);
        for (auto targetId : candidateIds) {
            if (!validActorId(targetId) || targetId == viewerId) continue;
            Actor* target = level.fetchEntity(ActorUniqueID{targetId}, false);
            if (!target || !target->mInitialized || target->mRemoved || !target->isAlive() ||
                !isOutlineTarget(*target))
                continue;
            if (target->getOrCreateUniqueID().rawID != targetId || bt::scope::spectator(targetId)) continue;
            if (static_cast<int>(target->getDimensionId()) != dimension || bt::scope::of(targetId) != scopeId) continue;
            if (!bt::scope::alive(scopeId)) continue;
            PairKey const pair{viewerId, targetId};
            visited.insert(pair);
            Point const targetPos = toPoint(target->getPosition().x, target->getPosition().y, target->getPosition().z);
            auto const aabb = target->getAABB();
            Box targetBox{{aabb.min.x, aabb.min.y, aabb.min.z}, {aabb.max.x, aabb.max.y, aabb.max.z}};
            if (!valid(targetBox)) targetBox = fallbackBox(targetPos);
            bool const fullyOccluded = eyeDense || targetsFullyOccluded(dimension, eye, targetBox, boxes, scopeId);
            std::lock_guard lock(stateMutex);
            model.observe(viewerId, targetId, dimension, scopeId, targetPos, true, fullyOccluded, true);
        }

        std::lock_guard lock(stateMutex);
        for (auto const& key : previous)
            if (!visited.contains(key)) model.erasePair(key.viewer, key.target);
    }

    std::lock_guard lock(stateMutex);
    std::vector<std::int64_t> goneViewers;
    for (auto const& [viewerId, track] : viewers) {
        (void)track;
        if (!activeViewers.contains(viewerId)) goneViewers.push_back(viewerId);
    }
    for (auto viewerId : goneViewers) {
        model.drainWhere([viewerId](PairKey const& key) {
            return key.viewer == viewerId || key.target == viewerId;
        }, [](PairKey const&, bool) {});
        viewers.erase(viewerId);
    }
}
} // namespace bt::visibility
