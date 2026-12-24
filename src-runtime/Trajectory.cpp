// SPDX-License-Identifier: GPL-3.0-only
#include "Trajectory.h"
#include "TrajectoryModel.h"
#include "compat/TaczProbe.h"
#ifndef BT_TRAJECTORY_UNIT_TEST
#include "Smoke.h"
#include "ll/api/memory/Hook.h"
#include "ll/api/mod/NativeMod.h"
#include "mc/deps/core/math/Vec2.h"
#include "mc/deps/core/math/Vec3.h"
#include "mc/deps/ecs/gamerefs_entity/GameRefsEntity.h"
#include "mc/entity/components_json_legacy/ProjectileComponent.h"
#include "mc/world/actor/Actor.h"
#include "mc/world/actor/player/Player.h"
#include "mc/world/level/BlockSource.h"
#include "mc/world/level/ILevel.h"
#include "mc/world/level/Level.h"
#include "mc/world/level/ShapeType.h"
#include "mc/world/level/block/Block.h"
#include "mc/world/level/dimension/Dimension.h"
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
#include <mutex>
#include <string>
#include <string_view>
#include <unordered_set>
#include <vector>

namespace bt::trajectory {
namespace {
constexpr std::uint64_t probeIntervalTicks = 200;
constexpr std::uint64_t scanIntervalTicks = 2;
constexpr std::size_t maxActorsPerScan = 2048;
constexpr std::uint64_t statsLogInterval = 200;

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
    compat::tacz::Probe tacz;
    std::unordered_set<int> knownDimensions{0, 1, 2};
    std::atomic<std::uint64_t> segments{0};
    std::atomic<std::uint64_t> carved{0};
    std::atomic_bool trackingDirty{false};
};
Runtime runtime;

void rememberDimensionLocked(int dimension) { runtime.knownDimensions.insert(dimension); }

Vec3f toModel(Vec3 const& v) { return {v.x, v.y, v.z}; }
Vec3 toNative(Vec3f const& v) { return {v.x, v.y, v.z}; }
std::uint64_t sourceOf(Actor const& actor) {
    return static_cast<std::uint64_t>(actor.getOrCreateUniqueID().rawID);
}
bool taczReadyLocked() {
    return runtime.tacz.installed && runtime.tacz.enabled &&
           runtime.tacz.compatibility == TaczCompatibility::Beta3;
}

// Fast path intentionally touches no Actor state. Hooks fire during actor
// construction and teardown, where virtual calls or getLevel() may be unsafe.
bool anySmokeFast() { return bt::smoke::anyActive(); }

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

void carveSegment(Level& level, Segment const& segment) {
    if (!segment.source || !bt::smoke::active(segment.dimension)) return;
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
    bt::smoke::carve(segment.dimension, from, to, segment.source, segment.index);
    runtime.segments.fetch_add(1, std::memory_order_relaxed);
    runtime.carved.fetch_add(1, std::memory_order_relaxed);
}

void writeSegment(Level& level, Segment const& segment) { carveSegment(level, segment); }

void observeMotion(Actor& actor, Vec3 const& destination) {
    if (!anySmokeFast()) return;
    Level* level = safeActor(actor);
    if (!level) return;
    int dimension = int(actor.getDimensionId());
    if (!bt::smoke::active(dimension)) return;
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
        if (kind == ProjectileKind::TaczBullet) runtime.taczEntityBulletSeen = true;
        runtime.trackingDirty.store(true, std::memory_order_relaxed);
        rememberDimensionLocked(dimension);
        segments = runtime.tracker.observe(source, dimension, toModel(from), toModel(destination), runtime.lastTick);
    }
    for (auto const& segment : segments) writeSegment(*level, segment);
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
    bool smokeActive = bt::smoke::active(dimension);
    std::vector<Segment> segments;
    {
        std::lock_guard lock(runtime.guard);
        if (!runtime.enabled || !smokeActive) {
            runtime.tracker.erase(source);
            return;
        }
        runtime.trackingDirty.store(true, std::memory_order_relaxed);
        auto kind = classifyProjectile(type, taczReadyLocked());
        if (kind == ProjectileKind::None) {
            runtime.tracker.erase(source);
            return;
        }
        if (kind == ProjectileKind::TaczBullet) runtime.taczEntityBulletSeen = true;
        segments = runtime.tracker.finish(source, dimension, toModel(current), runtime.lastTick);
    }
    for (auto const& segment : segments) writeSegment(*level, segment);
}

void observeCollision(Actor& actor, HitResult const& hit) {
    if (!anySmokeFast() || !hit) return;
    Level* level = safeActor(actor);
    if (!level) return;
    int dimension = int(actor.getDimensionId());
    if (!bt::smoke::active(dimension)) return;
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
        if (kind == ProjectileKind::TaczBullet) runtime.taczEntityBulletSeen = true;
        runtime.trackingDirty.store(true, std::memory_order_relaxed);
        rememberDimensionLocked(dimension);
        segments = runtime.tracker.observe(source, dimension, toModel(start), toModel(end), runtime.lastTick);
    }
    for (auto const& segment : segments) writeSegment(*level, segment);
}

bool scanActiveDimensions(Level& level, std::uint64_t now, std::vector<int> const& playerDimensions) {
    std::unordered_set<int> candidates{0, 1, 2};
    {
        std::lock_guard lock(runtime.guard);
        candidates.insert(runtime.knownDimensions.begin(), runtime.knownDimensions.end());
    }
    candidates.insert(playerDimensions.begin(), playerDimensions.end());
    std::erase_if(candidates, [](int dimension) { return !bt::smoke::active(dimension); });
    if (candidates.empty()) {
        std::lock_guard lock(runtime.guard);
        runtime.tracker.clear();
        runtime.scanCursor = 0;
        runtime.lastScanTick = 0;
        runtime.trackingDirty.store(false, std::memory_order_relaxed);
        return false;
    }
    bool due = false;
    bool ready = false;
    {
        std::lock_guard lock(runtime.guard);
        due = scanDue(now, runtime.lastScanTick, scanIntervalTicks);
        if (due) {
            runtime.lastScanTick = now;
            runtime.trackingDirty.store(true, std::memory_order_relaxed);
        }
        for (int dimension : candidates) rememberDimensionLocked(dimension);
        ready = taczReadyLocked();
    }
    if (!due) return true;
    auto started = std::chrono::steady_clock::now();
    auto actors = level.getRuntimeActorList();
    const std::size_t total = actors.size();
    std::size_t start = 0, count = 0;
    {
        std::lock_guard lock(runtime.guard);
        auto window = planScan(runtime.scanCursor, total, maxActorsPerScan);
        start = window.start;
        count = window.count;
        runtime.scanCursor = window.next;
        ++runtime.scanPasses;
        runtime.scannedEntities += count;
    }
    for (std::size_t i = 0; i < count; ++i) {
        Actor* actor = actors[(start + i) % total];
        if (!actor || !actor->mInitialized || actor->mRemoved || !actor->mLevel) continue;
        if (actor->mLevel != static_cast<ILevel*>(&level)) continue;
        if (actor->isPlayer()) continue;
        int dimension = int(actor->getDimensionId());
        if (!candidates.contains(dimension)) continue;
        std::string type = actor->getTypeName();
        auto kind = classifyProjectile(type, ready);
        if (kind == ProjectileKind::None) continue;
        Vec3 position = actor->getPosition();
        std::uint64_t source = sourceOf(*actor);
        std::vector<Segment> segments;
        {
            std::lock_guard lock(runtime.guard);
            if (!runtime.enabled) continue;
            if (kind == ProjectileKind::TaczBullet) runtime.taczEntityBulletSeen = true;
            runtime.trackingDirty.store(true, std::memory_order_relaxed);
            segments = runtime.tracker.scan(source, dimension, toModel(position), runtime.lastTick);
        }
        for (auto const& segment : segments) writeSegment(level, segment);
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
        if (runtime.trackingDirty.load(std::memory_order_relaxed)) {
            std::lock_guard lock(runtime.guard);
            if (!runtime.enabled) return;
            runtime.tracker.clear();
            runtime.scanCursor = 0;
            runtime.lastScanTick = 0;
            runtime.trackingDirty.store(false, std::memory_order_relaxed);
        }
        refreshProbe(now, false);
        return;
    }
    std::vector<int> playerDimensions;
    level.forEachPlayer([&](Player& player) {
        playerDimensions.push_back(int(player.getDimensionId()));
        return true;
    });
    if (!playerDimensions.empty()) {
        std::lock_guard lock(runtime.guard);
        if (!runtime.enabled) return;
        for (int dimension : playerDimensions) rememberDimensionLocked(dimension);
    }
    refreshProbe(now, false);
    (void)scanActiveDimensions(level, now, playerDimensions);
}

void clear() {
    std::lock_guard lock(runtime.guard);
    runtime.tracker.clear();
    runtime.knownDimensions = {0, 1, 2};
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
        runtime.knownDimensions = {0, 1, 2};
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
