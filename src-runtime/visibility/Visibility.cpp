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
#include <algorithm>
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
    bool valid = false;
};

struct PacketAction {
    enum class Kind : std::uint8_t { SetHidden, Forget };
    Kind kind = Kind::SetHidden;
    Player* viewer = nullptr;
    Actor* target = nullptr;
    bool hidden = false;
    std::int64_t actorId = 0;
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

bool isHideableTarget(Actor& actor) {
    if (actor.isSpectator()) return false;
    if (actor.isPlayer()) return true;
    return actor.hasCategory(ActorCategory::Mob);
}

// One authoritative sample ray. Cover volumes share the union ratio already used
// by perception and each volume owns its own thickness threshold.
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

// Every one of the nine target AABB samples must be occluded. The voxel bounds
// are a coarse filter: a sample ray that misses every smoke AABB is visible.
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
        if (!nearSmoke) return false;
        return rayOccluded(dimension, eye, sample, scopeId);
    });
}

bool stateFlag(std::int64_t viewerId, std::int64_t targetId, bool outline) {
    if (viewerId == targetId || !validActorId(viewerId) || !validActorId(targetId)) return false;
    std::lock_guard lock(stateMutex);
    PairState const* state = model.state(viewerId, targetId);
    if (!state || !(outline ? state->outlineHidden : state->hidden)) return false;
    if (!bt::scope::alive(state->scope)) return false;
    return bt::scope::of(viewerId) == state->scope && bt::scope::of(targetId) == state->scope;
}

// Restores a hidden pair whose target may still exist. Must be called without
// holding stateMutex. Model changes happen under the lock; packets are queued.
void queueRestore(std::vector<PacketAction>& actions, std::unordered_set<std::int64_t>& forgottenActors,
                  Level& level, Player& viewer, std::int64_t targetId) {
    Actor* target = level.fetchEntity(ActorUniqueID{targetId}, false);
    if (target && target->mInitialized && !target->mRemoved && target->isAlive()) {
        PacketAction action;
        action.kind = PacketAction::Kind::SetHidden;
        action.viewer = &viewer;
        action.target = target;
        action.hidden = false;
        actions.push_back(action);
        return;
    }
    // Gone or dead: drop every viewer's bookkeeping for the target so the next
    // hide decision cannot diverge from the packet layer's forget().
    {
        std::lock_guard lock(stateMutex);
        model.drainTarget(targetId, [](PairKey const&, bool) {});
    }
    if (forgottenActors.insert(targetId).second) {
        PacketAction action;
        action.kind = PacketAction::Kind::Forget;
        action.actorId = targetId;
        actions.push_back(action);
    }
}

void restoreAllHiddenForNoSmoke() {
    bool hadHidden = false;
    {
        std::lock_guard lock(stateMutex);
        hadHidden = model.hiddenCount() != 0;
        model.clear();
        viewers.clear();
    }
    if (hadHidden) packets::clear();
}

bool executeAction(PacketAction const& action) {
    if (action.kind == PacketAction::Kind::Forget) {
        packets::forget(action.actorId);
        return true;
    }
    if (!action.viewer || !action.target) return false;
    packets::setHidden(*action.viewer, *action.target, action.hidden);
    return true;
}
} // namespace

bool enable() {
    bool ok = packets::enable();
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
    {
        std::lock_guard lock(stateMutex);
        model.clear();
        viewers.clear();
    }
    packets::disable();
}

void clear() {
    {
        std::lock_guard lock(stateMutex);
        model.clear();
        viewers.clear();
    }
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

bool hidden(std::int64_t viewerId, std::int64_t targetId) { return stateFlag(viewerId, targetId, false); }

bool outlineHidden(std::int64_t viewerId, std::int64_t targetId) { return stateFlag(viewerId, targetId, true); }

void tick(Level& level) {
    if (!activeFlag.load(std::memory_order_acquire)) return;
    if (!bt::smoke::anyActive()) {
        restoreAllHiddenForNoSmoke();
        return;
    }
    auto const allBounds = bt::smoke::wakeBounds();
    if (allBounds.empty()) {
        restoreAllHiddenForNoSmoke();
        return;
    }
    Rules const rules = bt::panel::current();
    bool const hidePlayers = rules[rule::smokeHidePlayers] >= .5f;
    bool const hideMobs = rules[rule::smokeHideMobs] >= .5f;
    bool const hideOutlines = rules[rule::smokeHideOutlines] >= .5f;
    bool const anyHideEnabled = hidePlayers || hideMobs || hideOutlines;

    std::vector<Player*> players;
    level.forEachPlayer([&](Player& player) {
        players.push_back(&player);
        return true;
    });

    std::vector<PacketAction> actions;
    std::unordered_set<std::int64_t> forgottenActors;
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

        struct Drained {
            bool reset = false;
            bool dead = false;
            bool teleported = false;
            std::vector<std::int64_t> hiddenTargets;
            std::vector<PairKey> previous;
        } drained;
        {
            std::lock_guard lock(stateMutex);
            bool const scopeValid = !scopeId || bt::scope::alive(scopeId);
            bool const alive = viewerActor.isAlive();
            bool teleported = false;
            if (auto it = viewers.find(viewerId); it != viewers.end() && it->second.valid) {
                auto const& track = it->second;
                float const dx = viewerPos.x - track.position.x;
                float const dy = viewerPos.y - track.position.y;
                float const dz = viewerPos.z - track.position.z;
                float const moved = dx * dx + dy * dy + dz * dz;
                teleported =
                    track.dimension != dimension || !std::isfinite(moved) ||
                    moved > ViewerTeleportDistance * ViewerTeleportDistance;
            }
            if (!scopeValid || !alive || teleported) {
                drained.reset = true;
                drained.dead = !alive;
                drained.teleported = teleported;
                model.drainViewer(viewerId, [&](PairKey const& key, bool wasHidden) {
                    if (wasHidden) drained.hiddenTargets.push_back(key.target);
                });
                if (drained.dead || drained.teleported || !scopeValid) {
                    model.drainTarget(viewerId, [](PairKey const&, bool) {});
                    viewers.erase(viewerId);
                }
            }
            if (scopeValid && alive) viewers[viewerId] = ViewerTrack{dimension, viewerPos, true};
            if (!drained.reset) drained.previous = model.keysForViewer(viewerId);
        }
        for (auto targetId : drained.hiddenTargets) queueRestore(actions, forgottenActors, level, viewer, targetId);
        if (drained.reset) continue;

        Boxes boxes;
        boxes.reserve(allBounds.size());
        for (auto const& bound : allBounds) {
            if (bound.dimension != dimension || bound.scopeId != scopeId) continue;
            Box box{{bound.min.x, bound.min.y, bound.min.z}, {bound.max.x, bound.max.y, bound.max.z}};
            if (valid(box)) boxes.push_back(box);
        }
        if (boxes.empty() || !anyHideEnabled) {
            for (auto const& key : drained.previous) {
                bool wasHidden = false;
                {
                    std::lock_guard lock(stateMutex);
                    model.erasePair(key.viewer, key.target, &wasHidden);
                }
                if (wasHidden) queueRestore(actions, forgottenActors, level, viewer, key.target);
            }
            continue;
        }
        bool const eyeDense = bt::smoke::occludes(dimension, eye, eye, 1.f, scopeId);

        std::unordered_set<std::int64_t> candidateIds;
        candidateIds.reserve(players.size() + 16);
        for (Player* other : players) {
            if (!other || other == &viewer) continue;
            Actor& otherActor = *other;
            if (!otherActor.mInitialized || otherActor.mRemoved) continue;
            if (static_cast<int>(otherActor.getDimensionId()) != dimension) continue;
            auto const otherId = otherActor.getOrCreateUniqueID().rawID;
            if (!validActorId(otherId)) continue;
            if (bt::scope::of(otherId) != scopeId) continue;
            candidateIds.insert(otherId);
        }
        auto tracked = bt::visibility::packets::tracked(viewer);
        for (auto id : tracked)
            if (validActorId(id)) candidateIds.insert(id);

        std::unordered_set<PairKey, PairKeyHash> visited;
        visited.reserve(candidateIds.size() * 2 + 4);
        for (auto targetId : candidateIds) {
            if (!validActorId(targetId) || targetId == viewerId) continue;
            Actor* actor = level.fetchEntity(ActorUniqueID{targetId}, false);
            if (!actor || !actor->mInitialized || actor->mRemoved) continue;
            Actor& target = *actor;
            if (target.getOrCreateUniqueID().rawID != targetId) continue;
            if (!target.isAlive() || !isHideableTarget(target)) continue;
            if (bt::scope::spectator(targetId)) continue;
            if (static_cast<int>(target.getDimensionId()) != dimension) continue;
            if (bt::scope::of(targetId) != scopeId) continue;
            if (!bt::scope::alive(scopeId)) continue;
            visited.insert(PairKey{viewerId, targetId});
            bool const allowEntity = target.isPlayer() ? hidePlayers : hideMobs;
            bool const allowOutline = hideOutlines;
            if (!allowEntity && !allowOutline) {
                Update update;
                {
                    std::lock_guard lock(stateMutex);
                    update = model.observe(viewerId, targetId, dimension, scopeId, viewerPos, true, false, false, false);
                }
                if (update.entityChanged) {
                    PacketAction action;
                    action.kind = PacketAction::Kind::SetHidden;
                    action.viewer = &viewer;
                    action.target = actor;
                    action.hidden = update.entityHidden;
                    actions.push_back(action);
                }
                continue;
            }
            Point const targetPos = toPoint(target.getPosition().x, target.getPosition().y, target.getPosition().z);
            Box targetBox;
            auto aabb = target.getAABB();
            targetBox = Box{{aabb.min.x, aabb.min.y, aabb.min.z}, {aabb.max.x, aabb.max.y, aabb.max.z}};
            if (!valid(targetBox)) targetBox = fallbackBox(targetPos);
            bool const fullyOccluded = eyeDense || targetsFullyOccluded(dimension, eye, targetBox, boxes, scopeId);
            Update update;
            {
                std::lock_guard lock(stateMutex);
                update = model.observe(viewerId, targetId, dimension, scopeId, targetPos, true, fullyOccluded,
                                       allowEntity, allowOutline);
            }
            if (update.entityChanged) {
                PacketAction action;
                action.kind = PacketAction::Kind::SetHidden;
                action.viewer = &viewer;
                action.target = actor;
                action.hidden = update.entityHidden;
                actions.push_back(action);
            }
        }
        // Previously tracked pairs that were not observed this tick are restored
        // immediately; no distance or candidate cap can force a hidden target visible.
        for (auto const& key : drained.previous) {
            if (visited.contains(key)) continue;
            bool wasHidden = false;
            {
                std::lock_guard lock(stateMutex);
                if (!model.erasePair(key.viewer, key.target, &wasHidden)) continue;
            }
            if (wasHidden) queueRestore(actions, forgottenActors, level, viewer, key.target);
        }
    }

    std::vector<std::int64_t> goneViewers;
    {
        std::lock_guard lock(stateMutex);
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
    for (auto viewerId : goneViewers) {
        if (forgottenActors.insert(viewerId).second) {
            PacketAction action;
            action.kind = PacketAction::Kind::Forget;
            action.actorId = viewerId;
            actions.push_back(action);
        }
    }

    // No packet is sent while stateMutex is held.
    for (auto const& action : actions) executeAction(action);
}
} // namespace bt::visibility