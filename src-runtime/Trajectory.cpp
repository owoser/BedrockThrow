// SPDX-License-Identifier: GPL-3.0-only
#include "Trajectory.h"
#include "TrajectoryModel.h"
#include "compat/TaczProbe.h"
#include "Smoke.h"
#include "ll/api/memory/Hook.h"
#include "mc/deps/core/math/Vec2.h"
#include "mc/deps/core/math/Vec3.h"
#include "mc/deps/ecs/gamerefs_entity/GameRefsEntity.h"
#include "mc/world/actor/Actor.h"
#include "mc/world/actor/player/Player.h"
#include "mc/world/level/Level.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <mutex>
#include <string>
#include <string_view>
#include <unordered_set>

namespace bt::trajectory {
namespace {
struct Runtime {
    std::mutex guard;
    bool enabled = false;
    bool hooks = false;
    bool motionHook = false;
    bool removeHook = false;
    bool probed = false;
    bool taczEntityBulletSeen = false;
    std::uint64_t probeTick = 0;
    std::uint64_t lastTick = 0;
    std::uint64_t segments = 0;
    std::uint64_t carved = 0;
    SegmentTracker tracker;
    compat::tacz::Probe tacz;
    std::unordered_set<int> knownDimensions{0, 1, 2};
};
Runtime runtime;

Vec3f toModel(Vec3 const& v) { return {v.x, v.y, v.z}; }
Vec3 toNative(Vec3f const& v) { return {v.x, v.y, v.z}; }
std::uint64_t sourceOf(Actor const& actor) {
    return static_cast<std::uint64_t>(actor.getOrCreateUniqueID().rawID);
}
bool taczReadyLocked() {
    return runtime.tacz.installed && runtime.tacz.enabled &&
           runtime.tacz.compatibility == TaczCompatibility::Beta3;
}

void refreshProbeLocked(std::uint64_t now, bool force = false) {
    if (!force && runtime.probed && now >= runtime.probeTick && now - runtime.probeTick < 200) return;
    runtime.tacz = compat::tacz::probe();
    runtime.probed = true;
    runtime.probeTick = now;
}

void carveLocked(Segment const& segment) {
    if (!segment.source) return;
    if (!bt::smoke::active(segment.dimension)) return;
    bt::smoke::carve(segment.dimension, toNative(segment.from), toNative(segment.to), segment.source,
                     segment.index);
    ++runtime.segments;
    ++runtime.carved;
}

void observeMotion(Actor& actor, Vec3 const& destination) {
    if (actor.getLevel().isClientSide()) return;
    int dimension = int(actor.getDimensionId());
    if (!bt::smoke::active(dimension)) return;
    auto from = actor.getPosition();
    std::uint64_t source = sourceOf(actor);
    if (!source || !std::isfinite(from.x) || !std::isfinite(from.y) || !std::isfinite(from.z) ||
        !std::isfinite(destination.x) || !std::isfinite(destination.y) || !std::isfinite(destination.z))
        return;
    std::string type = actor.getTypeName();
    std::lock_guard lock(runtime.guard);
    if (!runtime.enabled) return;
    bool ready = taczReadyLocked();
    auto kind = classifyProjectile(type, ready);
    if (kind == ProjectileKind::None) return;
    if (kind == ProjectileKind::TaczBullet) runtime.taczEntityBulletSeen = true;
    runtime.knownDimensions.insert(dimension);
    auto segment =
        runtime.tracker.observe(source, dimension, toModel(from), toModel(destination), runtime.lastTick);
    if (segment) carveLocked(*segment);
}

void finishActor(Actor& actor) {
    if (actor.getLevel().isClientSide()) return;
    int dimension = int(actor.getDimensionId());
    std::uint64_t source = sourceOf(actor);
    if (!source) return;
    std::string type = actor.getTypeName();
    auto current = actor.getPosition();
    auto delta = actor.getPosDelta();
    bool smokeActive = bt::smoke::active(dimension);
    std::lock_guard lock(runtime.guard);
    if (!runtime.enabled || !smokeActive) {
        runtime.tracker.erase(source);
        return;
    }
    bool ready = taczReadyLocked();
    auto kind = classifyProjectile(type, ready);
    if (kind == ProjectileKind::None) {
        runtime.tracker.erase(source);
        return;
    }
    if (kind == ProjectileKind::TaczBullet) runtime.taczEntityBulletSeen = true;
    auto segment = runtime.tracker.finish(source, dimension, toModel(current), toModel(delta), runtime.lastTick);
    if (segment) carveLocked(*segment);
}

bool scanActiveDimensions(Level& level) {
    std::unordered_set<int> candidates{0, 1, 2};
    {
        std::lock_guard lock(runtime.guard);
        candidates.insert(runtime.knownDimensions.begin(), runtime.knownDimensions.end());
    }
    level.forEachPlayer([&](Player& player) {
        candidates.insert(int(player.getDimensionId()));
        return true;
    });
    std::erase_if(candidates, [](int dimension) { return !bt::smoke::active(dimension); });
    if (candidates.empty()) {
        std::lock_guard lock(runtime.guard);
        runtime.tracker.clear();
        return false;
    }
    {
        std::lock_guard lock(runtime.guard);
        runtime.knownDimensions.insert(candidates.begin(), candidates.end());
        refreshProbeLocked(runtime.lastTick);
    }
    for (auto const& context : level.getEntities()) {
        auto actor = context.tryUnwrap();
        if (!actor) continue;
        Actor& target = *actor;
        if (target.isClientSide() || target.isPlayer()) continue;
        int dimension = int(target.getDimensionId());
        if (!candidates.contains(dimension)) continue;
        std::string type = target.getTypeName();
        Vec3 position = target.getPosition();
        Vec3 delta = target.getPosDelta();
        std::uint64_t source = sourceOf(target);
        std::lock_guard lock(runtime.guard);
        if (!runtime.enabled) continue;
        auto kind = classifyProjectile(type, taczReadyLocked());
        if (kind == ProjectileKind::None) continue;
        if (kind == ProjectileKind::TaczBullet) runtime.taczEntityBulletSeen = true;
        auto segment =
            runtime.tracker.scan(source, dimension, toModel(position), toModel(delta), runtime.lastTick);
        if (segment) carveLocked(*segment);
    }
    std::lock_guard lock(runtime.guard);
    runtime.tracker.prune(runtime.lastTick);
    return true;
}
} // namespace

LL_TYPE_INSTANCE_HOOK(TrajectoryMoveHook, ll::memory::HookPriority::Normal, Actor, &Actor::moveTo, void,
                      Vec3 const& position, Vec2 const& rotation) {
    observeMotion(*this, position);
    origin(position, rotation);
}

LL_TYPE_INSTANCE_HOOK(TrajectoryRemoveHook, ll::memory::HookPriority::Normal, Actor, &Actor::$remove, void) {
    finishActor(*this);
    origin();
}

void tick(Level& level, std::uint64_t now) {
    if (level.isClientSide()) return;
    {
        std::lock_guard lock(runtime.guard);
        if (!runtime.enabled) return;
        runtime.lastTick = now;
    }
    (void)scanActiveDimensions(level);
}

void clear() {
    std::lock_guard lock(runtime.guard);
    runtime.tracker.clear();
    runtime.knownDimensions = {0, 1, 2};
    runtime.taczEntityBulletSeen = false;
    runtime.segments = 0;
    runtime.carved = 0;
}

bool enable() {
    std::lock_guard lock(runtime.guard);
    if (runtime.enabled) return true;
    runtime.enabled = true;
    runtime.tracker.clear();
    runtime.knownDimensions = {0, 1, 2};
    runtime.taczEntityBulletSeen = false;
    runtime.probed = false;
    refreshProbeLocked(0, true);
    if (!runtime.hooks) {
        runtime.motionHook = TrajectoryMoveHook::hook() == 0;
        runtime.removeHook = TrajectoryRemoveHook::hook() == 0;
        runtime.hooks = runtime.motionHook || runtime.removeHook;
    }
    return true;
}

void disable() {
    bool unhook = false;
    {
        std::lock_guard lock(runtime.guard);
        if (!runtime.enabled) return;
        runtime.enabled = false;
        runtime.tracker.clear();
        unhook = runtime.hooks;
        runtime.hooks = false;
    }
    if (unhook) {
        if (runtime.motionHook) TrajectoryMoveHook::unhook();
        if (runtime.removeHook) TrajectoryRemoveHook::unhook();
    }
    std::lock_guard lock(runtime.guard);
    runtime.motionHook = false;
    runtime.removeHook = false;
}

Capabilities capabilities() {
    std::lock_guard lock(runtime.guard);
    Capabilities result;
    result.enabled = runtime.enabled;
    result.genericProjectiles = true;
    result.taczInstalled = runtime.tacz.installed;
    result.taczBeta3 = taczReadyLocked();
    result.taczEntityBulletSeen = runtime.taczEntityBulletSeen;
    result.motionHook = runtime.motionHook;
    result.removeHook = runtime.removeHook;
    result.taczName = runtime.tacz.name;
    result.taczVersion = runtime.tacz.version;
    if (!runtime.enabled) {
        result.reason = "trajectory disabled";
    } else if (!runtime.probed) {
        result.reason = "TaCZ capability probe pending";
    } else if (!runtime.tacz.installed) {
        result.reason = "TaCZ absent; generic projectile sweep remains active";
    } else if (!runtime.tacz.enabled) {
        result.reason = "TaCZ disabled; generic projectile sweep remains active";
    } else if (runtime.tacz.compatibility != TaczCompatibility::Beta3) {
        result.reason = runtime.tacz.reason;
    } else if (!runtime.motionHook && !runtime.removeHook) {
        result.reason = "TaCZ Beta3 detected but projectile lifecycle hooks unavailable; poll-only fallback";
    } else {
        result.reason = "TaCZ Beta3 entity bullets enabled; no fake firing rays";
    }
    return result;
}

std::size_t tracked() {
    std::lock_guard lock(runtime.guard);
    return runtime.tracker.size();
}
} // namespace bt::trajectory
