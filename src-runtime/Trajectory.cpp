// SPDX-License-Identifier: GPL-3.0-only
#include "Trajectory.h"
#include "TrajectoryModel.h"
#include "compat/TaczProbe.h"
#ifndef BT_TRAJECTORY_UNIT_TEST
#include "Smoke.h"
#include "SmokeWake.h"
#ifndef BT_TRAJECTORY_UNIT_TEST
#include "Scope.h"
#endif
#include "ll/api/memory/Hook.h"
#include "ll/api/mod/NativeMod.h"
#include "mc/deps/core/math/Vec2.h"
#include "mc/deps/core/math/Vec3.h"
#include "mc/deps/ecs/gamerefs_entity/GameRefsEntity.h"
#include "mc/entity/components_json_legacy/ProjectileComponent.h"
#include "mc/world/actor/Actor.h"
#include "mc/world/actor/ActorType.h"
#include "mc/world/actor/player/Player.h"
#include "mc/world/level/BlockSource.h"
#include "mc/world/level/ILevel.h"
#include "mc/world/level/Level.h"
#include "mc/world/level/ShapeType.h"
#include "mc/world/level/block/Block.h"
#include "mc/world/level/dimension/Dimension.h"
#include "mc/world/phys/AABB.h"
#include "mc/world/phys/HitResult.h"
#include "mc/world/phys/HitResultType.h"
#else
// BT_TRAJECTORY_UNIT_TEST includes this source after defining minimal engine
// and TaCZ stubs in tests/unit/trajectory_runtime.cpp.
#endif
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace bt::trajectory {
namespace {
constexpr std::uint64_t probeIntervalTicks = 200;
constexpr std::uint64_t scanIntervalTicks = 2;
constexpr std::size_t maxActorsPerScan = 2048;
constexpr std::size_t maxCandidateActors = 8192;
constexpr float scanQueryMargin = SegmentTracker::maxSegment + 1.f;
constexpr std::uint64_t statsLogInterval = 200;

using SmokeBounds = std::vector<bt::smoke::WakeBounds>;
using SmokeBoundsPtr = std::shared_ptr<const SmokeBounds>;

struct FrozenScope {
    std::uint64_t scopeId = 0;
    std::uint64_t tick = 0;
};

struct Runtime {
    std::mutex lifecycle;
    std::mutex guard;
    bool enabled = false;
    bool motionHook = false;
    bool removeHook = false;
    bool collisionHook = false;
    bool probed = false;
    bool taczEntityBulletSeen = false;
    std::uint64_t probeTick = 0;
    std::uint64_t lastTick = 0;
    std::uint64_t lastScanTick = 0;
    std::uint64_t scanPasses = 0;
    std::uint64_t scannedEntities = 0;
    std::uint64_t lastScanMicros = 0;
    std::size_t scanCursor = 0;
    std::string loggedReason;
    Level* currentLevel = nullptr;
    SegmentTracker tracker;
    std::unordered_map<std::uint64_t, FrozenScope> frozenScopes;
    compat::tacz::Probe tacz;
    SmokeBoundsPtr smokeBounds;
    std::atomic<std::uint64_t> segments{0};
    std::atomic<std::uint64_t> carved{0};
    std::atomic_bool trackingDirty{false};
};
Runtime runtime;

Vec3f toModel(Vec3 const& v) { return {v.x, v.y, v.z}; }
Vec3 toNative(Vec3f const& v) { return {v.x, v.y, v.z}; }
std::uint64_t sourceOf(Actor const& actor) {
    return static_cast<std::uint64_t>(actor.getOrCreateUniqueID().rawID);
}
constexpr std::uint64_t InvalidScope = ~std::uint64_t{0};
bool scopeAlive(std::uint64_t scopeId) {
#ifdef BT_TRAJECTORY_UNIT_TEST
    (void)scopeId;
    return true;
#else
    return bt::scope::alive(scopeId);
#endif
}
// Projectiles are not bound to match scopes themselves; freeze the thrower's
// scope on first track so later re-binding or room changes never transfer it.
std::uint64_t ownerScopeOf(Actor& projectile) {
#ifdef BT_TRAJECTORY_UNIT_TEST
    (void)projectile;
    return 0;
#else
    auto const owner = projectile.getOwnerId();
    if (owner.rawID == 0 || owner.rawID == -1) return InvalidScope;
    return bt::scope::of(owner.rawID);
#endif
}
std::uint64_t ensureFrozenScopeLocked(Actor& projectile, std::uint64_t source) {
    auto it = runtime.frozenScopes.find(source);
    if (it != runtime.frozenScopes.end()) {
        it->second.tick = runtime.lastTick;
        return it->second.scopeId;
    }
    auto const scopeId = ownerScopeOf(projectile);
    if (scopeId == InvalidScope) return InvalidScope;
    runtime.frozenScopes.emplace(source, FrozenScope{scopeId, runtime.lastTick});
    return scopeId;
}
void eraseTrackLocked(std::uint64_t source) {
    runtime.tracker.erase(source);
    runtime.frozenScopes.erase(source);
}
void pruneFrozenLocked() {
    auto const now = runtime.lastTick;
    for (auto it = runtime.frozenScopes.begin(); it != runtime.frozenScopes.end();) {
        bool const stale = now > it->second.tick && now - it->second.tick > SegmentTracker::maxAge;
        // Keep ownership for the remaining tracking window even if the
        // room is destroyed. Otherwise a later hook could rebind the shot.
        if (stale) {
            it = runtime.frozenScopes.erase(it);
        } else {
            ++it;
        }
    }
}
bool smokeActiveFor(int dimension, std::uint64_t scopeId) {
#ifdef BT_TRAJECTORY_UNIT_TEST
    (void)scopeId;
    return bt::smoke::active(dimension);
#else
    return bt::smoke::active(dimension, scopeId);
#endif
}
void carveSmoke(int dimension, Vec3 const& from, Vec3 const& to, std::uint64_t source, std::uint64_t segment,
                std::uint64_t scopeId) {
#ifdef BT_TRAJECTORY_UNIT_TEST
    (void)scopeId;
    bt::smoke::carve(dimension, from, to, source, segment);
#else
    bt::smoke::carve(dimension, from, to, source, segment, scopeId);
#endif
}
bool taczReadyLocked() {
    return runtime.tacz.installed && runtime.tacz.enabled &&
           runtime.tacz.compatibility == TaczCompatibility::Beta3;
}

// Fast path intentionally touches no Actor state. Hooks fire during actor
// construction and teardown, where virtual calls or getLevel() may be unsafe.
bool anySmokeFast() { return bt::smoke::anyActive(); }

bool validBound(bt::smoke::WakeBounds const& bound) {
    auto finite3 = [](auto const& value) {
        return std::isfinite(value.x) && std::isfinite(value.y) && std::isfinite(value.z);
    };
    return finite3(bound.min) && finite3(bound.max) && bound.min.x <= bound.max.x &&
           bound.min.y <= bound.max.y && bound.min.z <= bound.max.z;
}

bool hasActiveDimension(SmokeBounds const& bounds, int dimension) {
    return std::any_of(bounds.begin(), bounds.end(), [&](auto const& bound) {
        return bound.dimension == dimension && validBound(bound);
    });
}

bool segmentIntersectsBox(bt::smoke::WakeBounds const& bound, Vec3f from, Vec3f to) {
    if (!finite(from) || !finite(to) || !validBound(bound)) return false;
    float const low[3] = {static_cast<float>(bound.min.x), static_cast<float>(bound.min.y),
                          static_cast<float>(bound.min.z)};
    float const high[3] = {static_cast<float>(bound.max.x), static_cast<float>(bound.max.y),
                           static_cast<float>(bound.max.z)};
    float const origin[3] = {from.x, from.y, from.z};
    float const delta[3] = {to.x - from.x, to.y - from.y, to.z - from.z};
    float tMin = 0.f, tMax = 1.f;
    constexpr float epsilon = 1e-4f;
    for (int axis = 0; axis < 3; ++axis) {
        if (std::abs(delta[axis]) <= 1e-8f) {
            if (origin[axis] < low[axis] - epsilon || origin[axis] > high[axis] + epsilon) return false;
            continue;
        }
        float t0 = (low[axis] - epsilon - origin[axis]) / delta[axis];
        float t1 = (high[axis] + epsilon - origin[axis]) / delta[axis];
        if (t0 > t1) std::swap(t0, t1);
        tMin = std::max(tMin, t0);
        tMax = std::min(tMax, t1);
        if (tMin > tMax) return false;
    }
    return true;
}

bool segmentIntersectsBounds(SmokeBounds const& bounds, Segment const& segment, std::uint64_t scopeId) {
#ifdef BT_TRAJECTORY_UNIT_TEST
    (void)scopeId;
    for (auto const& bound : bounds) {
        if (bound.dimension == segment.dimension &&
            segmentIntersectsBox(bound, segment.from, segment.to))
            return true;
    }
    return false;
#else
    for (auto const& bound : bounds) {
        if (bound.dimension == segment.dimension && bound.scopeId == scopeId &&
            segmentIntersectsBox(bound, segment.from, segment.to))
            return true;
    }
    return false;
#endif
}

SmokeBoundsPtr smokeBoundsSnapshotFor(int dimension) {
    {
        std::lock_guard lock(runtime.guard);
        if (!runtime.enabled) return {};
        if (runtime.smokeBounds && hasActiveDimension(*runtime.smokeBounds, dimension)) return runtime.smokeBounds;
    }
    if (!anySmokeFast()) return {};
    auto fresh = std::make_shared<const SmokeBounds>(bt::smoke::wakeBounds());
    if (fresh->empty()) return {};
    std::lock_guard lock(runtime.guard);
    if (!runtime.enabled) return {};
    if (!runtime.smokeBounds || !hasActiveDimension(*runtime.smokeBounds, dimension)) runtime.smokeBounds = fresh;
    return runtime.smokeBounds;
}

void clearTrackingLocked() {
    runtime.tracker.clear();
    pruneFrozenLocked();
    runtime.scanCursor = 0;
    runtime.lastScanTick = 0;
    runtime.trackingDirty.store(false, std::memory_order_relaxed);
}

// Only raw lifecycle fields are inspected here. Do not call getLevel(),
// isClientSide(), isAlive() or any virtual Actor function before this gate.
Level* safeActor(Actor& actor) {
    if (!actor.mInitialized || actor.mRemoved || !actor.mLevel) return nullptr;
    std::lock_guard lock(runtime.guard);
    if (!runtime.enabled || !runtime.currentLevel) return nullptr;
    if (actor.mLevel != static_cast<ILevel*>(runtime.currentLevel)) return nullptr;
    return runtime.currentLevel;
}

auto logger() { return ll::mod::NativeMod::current(); }
std::string capabilityReasonLocked() {
    if (!runtime.enabled) return "trajectory disabled";
    if (!runtime.probed) return "TaCZ capability probe pending";
    bool anyHooks = runtime.motionHook || runtime.removeHook || runtime.collisionHook;
    bool allHooks = runtime.motionHook && runtime.removeHook && runtime.collisionHook;
    if (!runtime.tacz.installed) {
        if (allHooks) return "TaCZ absent; generic projectile sweep remains active";
        if (anyHooks) return "TaCZ absent; generic projectile sweep has partial lifecycle hooks; missing hooks are poll-only";
        return "TaCZ absent; generic projectile sweep is poll-only (no lifecycle hooks)";
    }
    if (!runtime.tacz.enabled) {
        if (allHooks) return "TaCZ disabled; generic projectile sweep remains active";
        if (anyHooks) return "TaCZ disabled; generic projectile sweep has partial lifecycle hooks; missing hooks are poll-only";
        return "TaCZ disabled; generic projectile sweep is poll-only (no lifecycle hooks)";
    }
    if (runtime.tacz.compatibility != TaczCompatibility::Beta3) return runtime.tacz.reason;
    if (!anyHooks) return "TaCZ Beta3 detected but projectile lifecycle hooks unavailable; poll-only fallback";
    if (!allHooks)
        return "TaCZ Beta3 detected with partial projectile lifecycle hooks; missing hooks use poll-only fallback";
    return "TaCZ Beta3 entity bullets enabled; no fake firing rays";
}
void logCapability(std::string const& reason, bool enabled, bool hooksComplete) {
    auto mod = logger();
    if (!mod) return;
    if (!enabled) {
        mod->getLogger().debug("[BedrockThrow][trajectory] {}", reason);
    } else if (!hooksComplete) {
        mod->getLogger().warn("[BedrockThrow][trajectory] {}", reason);
    } else {
        mod->getLogger().info("[BedrockThrow][trajectory] {}", reason);
    }
}

void refreshProbe(std::uint64_t now, bool force) {
    bool need = false;
    {
        std::lock_guard lock(runtime.guard);
        need = force || !runtime.probed ||
               (now >= runtime.probeTick && now - runtime.probeTick >= probeIntervalTicks) ||
               now < runtime.probeTick;
    }
    if (!need) return;
    auto next = compat::tacz::probe();
    bool changed = false;
    bool enabled = false;
    bool hooksComplete = false;
    std::string reason;
    {
        std::lock_guard lock(runtime.guard);
        changed = next.reason != runtime.loggedReason || next.compatibility != runtime.tacz.compatibility;
        runtime.tacz = next;
        runtime.probed = true;
        runtime.probeTick = now;
        enabled = runtime.enabled;
        if (changed) {
            runtime.loggedReason = next.reason;
            reason = capabilityReasonLocked();
            hooksComplete = runtime.motionHook && runtime.removeHook && runtime.collisionHook;
        }
    }
    if (changed && enabled) logCapability(reason, true, hooksComplete);
}

bool blockingForSmoke(BlockSource const&, Block const& block, bool) {
    if (block.isAir()) return false;
    using SharedTypes::v1_26_20::MaterialType;
    auto material = block.getMaterial().mType;
    return material != MaterialType::Plant && material != MaterialType::SolidPlant &&
           material != MaterialType::Leaves && material != MaterialType::Water && material != MaterialType::Lava &&
           material != MaterialType::Fire && material != MaterialType::Glass && material != MaterialType::Ice &&
           material != MaterialType::Grate && material != MaterialType::Bubble &&
           material != MaterialType::PowderSnow && material != MaterialType::Portal;
}

float distanceSquared(Vec3 const& a, Vec3 const& b) {
    float x = a.x - b.x, y = a.y - b.y, z = a.z - b.z;
    return x * x + y * y + z * z;
}

void carveSegment(Level& level, Segment const& segment, SmokeBounds const& bounds) {
    if (!segment.source) return;
    std::uint64_t scopeId = InvalidScope;
    {
        std::lock_guard lock(runtime.guard);
        auto it = runtime.frozenScopes.find(segment.source);
        if (it != runtime.frozenScopes.end()) scopeId = it->second.scopeId;
    }
#ifdef BT_TRAJECTORY_UNIT_TEST
    if (scopeId == InvalidScope) scopeId = 0;
#endif
    if (scopeId == InvalidScope) return;
    if (!scopeAlive(scopeId)) {
        // A destroyed scope never transfers its projectile to the default room.
        std::lock_guard lock(runtime.guard);
        runtime.tracker.erase(segment.source);
        return;
    }
    if (!segmentIntersectsBounds(bounds, segment, scopeId)) return;
    if (!smokeActiveFor(segment.dimension, scopeId)) return;
    auto dimension = level.getDimension(DimensionType(segment.dimension)).lock();
    if (!dimension) return;
    Vec3 from = toNative(segment.from);
    Vec3 to = toNative(segment.to);
    if (!std::isfinite(from.x) || !std::isfinite(from.y) || !std::isfinite(from.z) || !std::isfinite(to.x) ||
        !std::isfinite(to.y) || !std::isfinite(to.z))
        return;
    auto& region = dimension->getBlockSourceFromMainChunkSource();
    auto hit =
        region.clip(from, to, false, ShapeType::Collision, 128, false, false, nullptr, blockingForSmoke, false);
    if (hit.mType == HitResultType::Tile && std::isfinite(hit.mPos.x) && std::isfinite(hit.mPos.y) &&
        std::isfinite(hit.mPos.z)) {
        float hitDistance = distanceSquared(from, hit.mPos);
        float endDistance = distanceSquared(from, to);
        if (hitDistance + 1e-4f < endDistance) to = hit.mPos;
    }
    if (distanceSquared(from, to) < 1e-8f) return;
    carveSmoke(segment.dimension, from, to, segment.source, segment.index, scopeId);
    runtime.segments.fetch_add(1, std::memory_order_relaxed);
    runtime.carved.fetch_add(1, std::memory_order_relaxed);
}

void writeSegment(Level& level, Segment const& segment, SmokeBounds const& bounds) {
    carveSegment(level, segment, bounds);
}

void observeMotion(Actor& actor, Vec3 const& destination) {
    if (!anySmokeFast()) return;
    Level* level = safeActor(actor);
    if (!level) return;
    int dimension = int(actor.getDimensionId());
    auto bounds = smokeBoundsSnapshotFor(dimension);
    if (!bounds || !hasActiveDimension(*bounds, dimension)) return;
    auto from = actor.getPosition();
    std::uint64_t source = sourceOf(actor);
    if (!source || !std::isfinite(from.x) || !std::isfinite(from.y) || !std::isfinite(from.z) ||
        !std::isfinite(destination.x) || !std::isfinite(destination.y) || !std::isfinite(destination.z))
        return;
    std::string type = actor.getTypeName();
    std::vector<Segment> segments;
    {
        std::lock_guard lock(runtime.guard);
        if (!runtime.enabled) return;
        auto kind = classifyProjectile(type, taczReadyLocked());
        if (kind == ProjectileKind::None) return;
        if (ensureFrozenScopeLocked(actor, source) == InvalidScope) return;
        if (kind == ProjectileKind::TaczBullet) runtime.taczEntityBulletSeen = true;
        runtime.trackingDirty.store(true, std::memory_order_relaxed);
        segments =
            runtime.tracker.observe(source, dimension, toModel(from), toModel(destination), runtime.lastTick);
    }
    for (auto const& segment : segments) writeSegment(*level, segment, *bounds);
}

void finishActor(Actor& actor) {
    if (!anySmokeFast()) return;
    Level* level = safeActor(actor);
    if (!level) return;
    int dimension = int(actor.getDimensionId());
    std::uint64_t source = sourceOf(actor);
    if (!source) return;
    std::string type = actor.getTypeName();
    auto current = actor.getPosition();
    auto bounds = smokeBoundsSnapshotFor(dimension);
    if (!bounds || !hasActiveDimension(*bounds, dimension)) {
        std::lock_guard lock(runtime.guard);
        if (runtime.enabled) eraseTrackLocked(source);
        return;
    }
    std::vector<Segment> segments;
    {
        std::lock_guard lock(runtime.guard);
        if (!runtime.enabled) return;
        runtime.trackingDirty.store(true, std::memory_order_relaxed);
        auto kind = classifyProjectile(type, taczReadyLocked());
        if (kind == ProjectileKind::None) {
            eraseTrackLocked(source);
            return;
        }
        if (ensureFrozenScopeLocked(actor, source) == InvalidScope) {
            eraseTrackLocked(source);
            return;
        }
        if (kind == ProjectileKind::TaczBullet) runtime.taczEntityBulletSeen = true;
        segments = runtime.tracker.finish(source, dimension, toModel(current), runtime.lastTick);
    }
    for (auto const& segment : segments) writeSegment(*level, segment, *bounds);
    {
        std::lock_guard lock(runtime.guard);
        runtime.frozenScopes.erase(source);
    }
}

void observeCollision(Actor& actor, HitResult const& hit) {
    if (!anySmokeFast() || !hit) return;
    Level* level = safeActor(actor);
    if (!level) return;
    int dimension = int(actor.getDimensionId());
    auto bounds = smokeBoundsSnapshotFor(dimension);
    if (!bounds || !hasActiveDimension(*bounds, dimension)) return;
    std::uint64_t source = sourceOf(actor);
    if (!source) return;
    auto start = hit.mStartPos;
    auto end = hit.mPos;
    if (!std::isfinite(start.x) || !std::isfinite(start.y) || !std::isfinite(start.z) || !std::isfinite(end.x) ||
        !std::isfinite(end.y) || !std::isfinite(end.z))
        return;
    std::string type = actor.getTypeName();
    std::vector<Segment> segments;
    {
        std::lock_guard lock(runtime.guard);
        if (!runtime.enabled) return;
        auto kind = classifyProjectile(type, taczReadyLocked());
        if (kind == ProjectileKind::None) return;
        if (ensureFrozenScopeLocked(actor, source) == InvalidScope) return;
        if (kind == ProjectileKind::TaczBullet) runtime.taczEntityBulletSeen = true;
        runtime.trackingDirty.store(true, std::memory_order_relaxed);
        segments = runtime.tracker.observe(source, dimension, toModel(start), toModel(end), runtime.lastTick);
    }
    for (auto const& segment : segments) writeSegment(*level, segment, *bounds);
}

bool scanActiveDimensions(Level& level, std::uint64_t now, SmokeBounds const& bounds) {
    bool anyValidBound =
        std::any_of(bounds.begin(), bounds.end(), [](auto const& bound) { return validBound(bound); });
    if (!anyValidBound) {
        std::lock_guard lock(runtime.guard);
        if (runtime.enabled) {
            runtime.smokeBounds.reset();
            clearTrackingLocked();
        }
        return false;
    }
    bool due = false;
    bool ready = false;
    {
        std::lock_guard lock(runtime.guard);
        if (!runtime.enabled) return false;
        due = scanDue(now, runtime.lastScanTick, scanIntervalTicks);
        if (due) {
            runtime.lastScanTick = now;
            runtime.trackingDirty.store(true, std::memory_order_relaxed);
        }
        ready = taczReadyLocked();
    }
    if (!due) return true;

    struct ScanCandidate {
        Actor* actor = nullptr;
        std::uint64_t source = 0;
        int dimension = 0;
        ProjectileKind kind = ProjectileKind::None;
    };
    auto started = std::chrono::steady_clock::now();
    std::vector<ScanCandidate> candidates;
    std::unordered_set<std::uint64_t> seen;
    seen.reserve(512);
    bool capped = false;
    for (auto const& bound : bounds) {
        if (capped) break;
        if (!validBound(bound)) continue;
        auto dimension = level.getDimension(DimensionType(bound.dimension)).lock();
        if (!dimension) continue;
        float minX = static_cast<float>(bound.min.x) - scanQueryMargin;
        float minY = static_cast<float>(bound.min.y) - scanQueryMargin;
        float minZ = static_cast<float>(bound.min.z) - scanQueryMargin;
        float maxX = static_cast<float>(bound.max.x) + scanQueryMargin;
        float maxY = static_cast<float>(bound.max.y) + scanQueryMargin;
        float maxZ = static_cast<float>(bound.max.z) + scanQueryMargin;
        AABB query{Vec3{minX, minY, minZ}, Vec3{maxX, maxY, maxZ}};
        auto actors =
            dimension->getBlockSourceFromMainChunkSource().getEntities(query, 0.f, ActorType::TypeMask, false);
        for (Actor* actor : actors) {
            if (!actor || !actor->mInitialized || actor->mRemoved || !actor->mLevel) continue;
            if (actor->mLevel != static_cast<ILevel*>(&level)) continue;
            if (actor->isPlayer()) continue;
            int dimensionId = int(actor->getDimensionId());
            if (dimensionId != bound.dimension) continue;
            auto kind = classifyProjectile(actor->getTypeName(), ready);
            if (kind == ProjectileKind::None) continue;
            std::uint64_t source = sourceOf(*actor);
            if (!source) continue;
            if (!seen.insert(source).second) continue;
            candidates.push_back(ScanCandidate{actor, source, dimensionId, kind});
            if (seen.size() >= maxCandidateActors) {
                capped = true;
                break;
            }
        }
    }
    const std::size_t total = candidates.size();
    std::size_t start = 0, count = 0;
    {
        std::lock_guard lock(runtime.guard);
        if (!runtime.enabled) return false;
        auto window = planScan(runtime.scanCursor, total, maxActorsPerScan);
        start = window.start;
        count = window.count;
        runtime.scanCursor = window.next;
        ++runtime.scanPasses;
        runtime.scannedEntities += count;
    }
    for (std::size_t i = 0; i < count; ++i) {
        auto const& candidate = candidates[(start + i) % total];
        Actor* actor = candidate.actor;
        if (!actor || !actor->mInitialized || actor->mRemoved || !actor->mLevel) continue;
        if (actor->mLevel != static_cast<ILevel*>(&level)) continue;
        Vec3 position = actor->getPosition();
        std::vector<Segment> segments;
        {
            std::lock_guard lock(runtime.guard);
            if (!runtime.enabled) continue;
            if (candidate.kind == ProjectileKind::TaczBullet) runtime.taczEntityBulletSeen = true;
            if (ensureFrozenScopeLocked(*actor, candidate.source) == InvalidScope) continue;
            runtime.trackingDirty.store(true, std::memory_order_relaxed);
            segments =
                runtime.tracker.scan(candidate.source, candidate.dimension, toModel(position), runtime.lastTick);
        }
        for (auto const& segment : segments) writeSegment(level, segment, bounds);
    }
    auto elapsed =
        std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - started).count();
    bool logStats = false;
    std::uint64_t statPasses = 0, statEntities = 0, statMicros = 0, statCarved = 0;
    std::size_t statTracked = 0;
    {
        std::lock_guard lock(runtime.guard);
        runtime.lastScanMicros = static_cast<std::uint64_t>(std::max<std::int64_t>(0, elapsed));
        logStats = runtime.lastTick && runtime.lastTick % statsLogInterval == 0 && count;
        if (logStats) {
            statPasses = runtime.scanPasses;
            statEntities = runtime.scannedEntities;
            statMicros = runtime.lastScanMicros;
            statTracked = runtime.tracker.size();
            statCarved = runtime.carved.load(std::memory_order_relaxed);
        }
        runtime.tracker.prune(runtime.lastTick);
        pruneFrozenLocked();
    }
    if (logStats) {
        if (auto mod = logger())
            mod->getLogger().debug(
                "[BedrockThrow][trajectory] pass={} entities={} last_us={} tracked={} carved={}", statPasses,
                statEntities, statMicros, statTracked, statCarved);
    }
    return true;
}
} // namespace

#ifndef BT_TRAJECTORY_UNIT_TEST
LL_TYPE_INSTANCE_HOOK(TrajectoryMoveHook, ll::memory::HookPriority::Normal, Actor, &Actor::moveTo, void,
                      Vec3 const& position, Vec2 const& rotation) {
    observeMotion(*this, position);
    origin(position, rotation);
}

LL_TYPE_INSTANCE_HOOK(TrajectoryRemoveHook, ll::memory::HookPriority::Normal, Actor, &Actor::$remove, void) {
    finishActor(*this);
    origin();
}

LL_TYPE_INSTANCE_HOOK(TrajectoryProjectileHitHook, ll::memory::HookPriority::High, ProjectileComponent,
                      &ProjectileComponent::onHit, void, Actor& owner, HitResult const& hit) {
    observeCollision(owner, hit);
    origin(owner, hit);
}
#endif

void tick(Level& level, std::uint64_t now) {
    if (level.isClientSide()) return;
    {
        std::lock_guard lock(runtime.guard);
        if (!runtime.enabled) return;
        runtime.currentLevel = &level;
        runtime.lastTick = now;
    }
    if (!anySmokeFast()) {
        {
            std::lock_guard lock(runtime.guard);
            if (!runtime.enabled) return;
            runtime.smokeBounds.reset();
            if (runtime.trackingDirty.load(std::memory_order_relaxed)) clearTrackingLocked();
        }
        refreshProbe(now, false);
        return;
    }
    auto bounds = std::make_shared<const SmokeBounds>(bt::smoke::wakeBounds());
    if (bounds->empty()) {
        {
            std::lock_guard lock(runtime.guard);
            if (!runtime.enabled) return;
            runtime.smokeBounds.reset();
            clearTrackingLocked();
        }
        refreshProbe(now, false);
        return;
    }
    {
        std::lock_guard lock(runtime.guard);
        if (!runtime.enabled) return;
        runtime.smokeBounds = bounds;
    }
    refreshProbe(now, false);
    (void)scanActiveDimensions(level, now, *bounds);
}

void clear() {
    std::lock_guard lock(runtime.guard);
    runtime.tracker.clear();
    runtime.frozenScopes.clear();
    runtime.smokeBounds.reset();
    runtime.taczEntityBulletSeen = false;
    runtime.lastTick = 0;
    runtime.lastScanTick = 0;
    runtime.currentLevel = nullptr;
    runtime.probed = false;
    runtime.probeTick = 0;
    runtime.tacz = {};
    runtime.loggedReason.clear();
    runtime.scanPasses = 0;
    runtime.scannedEntities = 0;
    runtime.lastScanMicros = 0;
    runtime.scanCursor = 0;
    runtime.trackingDirty.store(false, std::memory_order_relaxed);
    runtime.segments.store(0, std::memory_order_relaxed);
    runtime.carved.store(0, std::memory_order_relaxed);
}

bool enable() {
    std::lock_guard lifecycle(runtime.lifecycle);
    {
        std::lock_guard lock(runtime.guard);
        if (runtime.enabled) return true;
        runtime.tracker.clear();
        runtime.frozenScopes.clear();
        runtime.smokeBounds.reset();
        runtime.taczEntityBulletSeen = false;
        runtime.lastTick = 0;
        runtime.lastScanTick = 0;
        runtime.scanCursor = 0;
        runtime.scanPasses = 0;
        runtime.scannedEntities = 0;
        runtime.lastScanMicros = 0;
        runtime.trackingDirty.store(false, std::memory_order_relaxed);
        runtime.segments.store(0, std::memory_order_relaxed);
        runtime.carved.store(0, std::memory_order_relaxed);
    }
    bool motion = TrajectoryMoveHook::hook() == 0;
    bool remove = TrajectoryRemoveHook::hook() == 0;
    bool collision = TrajectoryProjectileHitHook::hook() == 0;
    auto probe = compat::tacz::probe();
    std::string reason;
    bool hooksComplete = false;
    {
        std::lock_guard lock(runtime.guard);
        runtime.motionHook = motion;
        runtime.removeHook = remove;
        runtime.collisionHook = collision;
        runtime.enabled = true;
        runtime.tacz = probe;
        runtime.probed = true;
        runtime.probeTick = 0;
        runtime.loggedReason = probe.reason;
        reason = capabilityReasonLocked();
        hooksComplete = runtime.motionHook && runtime.removeHook && runtime.collisionHook;
    }
    logCapability(reason, true, hooksComplete);
    return true;
}

void disable() {
    std::lock_guard lifecycle(runtime.lifecycle);
    bool motion = false, remove = false, collision = false;
    {
        std::lock_guard lock(runtime.guard);
        if (!runtime.enabled && !runtime.motionHook && !runtime.removeHook && !runtime.collisionHook) return;
        runtime.enabled = false;
        motion = runtime.motionHook;
        remove = runtime.removeHook;
        collision = runtime.collisionHook;
        runtime.motionHook = runtime.removeHook = runtime.collisionHook = false;
        runtime.tracker.clear();
        runtime.frozenScopes.clear();
        runtime.smokeBounds.reset();
        runtime.scanCursor = 0;
        runtime.lastScanTick = 0;
        runtime.lastTick = 0;
        runtime.currentLevel = nullptr;
        runtime.taczEntityBulletSeen = false;
        runtime.trackingDirty.store(false, std::memory_order_relaxed);
        }
    if (motion) TrajectoryMoveHook::unhook();
    if (remove) TrajectoryRemoveHook::unhook();
    if (collision) TrajectoryProjectileHitHook::unhook();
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
    result.collisionHook = runtime.collisionHook;
    result.scanIntervalTicks = static_cast<std::uint32_t>(scanIntervalTicks);
    result.scanPasses = runtime.scanPasses;
    result.scannedEntities = runtime.scannedEntities;
    result.lastScanMicros = runtime.lastScanMicros;
    result.segments = runtime.segments.load(std::memory_order_relaxed);
    result.carved = runtime.carved.load(std::memory_order_relaxed);
    result.trackedSources = runtime.tracker.size();
    result.taczName = runtime.tacz.name;
    result.taczVersion = runtime.tacz.version;
    result.reason = capabilityReasonLocked();
    return result;
}

std::size_t tracked() {
    std::lock_guard lock(runtime.guard);
    return runtime.tracker.size();
}
} // namespace bt::trajectory
