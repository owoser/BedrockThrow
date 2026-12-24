// SPDX-License-Identifier: GPL-3.0-only
#include "Perception.h"
#include "Flash.h"
#include "ll/api/memory/Hook.h"
#include "ll/api/service/Bedrock.h"
#include "mc/deps/core/math/Vec3.h"
#include "mc/deps/ecs/WeakEntityRef.h"
#include "mc/entity/components_json_legacy/AngerLevelComponent.h"
#include "mc/entity/components_json_legacy/ExplodeComponent.h"
#include "mc/entity/components_json_legacy/NavigationComponent.h"
#include "mc/world/actor/Actor.h"
#include "mc/world/actor/ActorCategory.h"
#include "mc/world/actor/ActorType.h"
#include "mc/world/actor/Mob.h"
#include "mc/world/actor/ai/navigation/PathNavigation.h"
#include "mc/world/level/ILevel.h"
#include "mc/world/level/Level.h"
#include "mc/world/level/pathfinder/Path.h"
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <mutex>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

#if __has_include("Smoke.h")
#include "Smoke.h"
#else
namespace bt::smoke {
float thickness(int dimension, Vec3 const& from, Vec3 const& to);
bool active(int dimension);
} // namespace bt::smoke
#endif

namespace bt::perception {
namespace {

struct NavPlan {
    Point point{};
    Ticks next = 0;
};

std::recursive_mutex stateMutex;
std::unordered_map<std::uint64_t, Memory> memories;
std::unordered_map<std::uint64_t, Observation> observations;
std::unordered_map<std::uint64_t, WeakEntityRef> tracked;
std::unordered_map<std::uint64_t, NavPlan> navPlans;
std::unordered_set<int> knownDimensions{0, 1, 2};
Policy activePolicy{};
std::atomic<std::uint64_t> currentTick{0};
std::atomic_bool activeFlag{false};
std::atomic<Level*> activeLevel{nullptr};
bool canSeeHookInstalled = false;
bool setTargetHookInstalled = false;

bool validId(ActorUniqueID const& id) { return !(id == ActorUniqueID::INVALID_ID()); }
std::uint64_t encodeId(ActorUniqueID const& id) {
    return validId(id) ? static_cast<std::uint64_t>(id.rawID) : 0;
}
ActorUniqueID decodeId(std::uint64_t id) { return ActorUniqueID{static_cast<std::int64_t>(id)}; }
// Read-only identity lookup. Perception must never assign an ID to a newborn or probed actor.
std::uint64_t actorId(Actor const& actor) {
    return actor.hasUniqueID() ? encodeId(actor.getOrCreateUniqueID()) : 0;
}

// Hooks can fire during Actor construction and teardown. Inspect only raw lifecycle fields before any method.
bool actorBound(Actor const& actor) {
    if (!actor.mInitialized || !actor.mAdded || actor.mRemoved || !actor.mLevel) return false;
    Level* level = activeLevel.load(std::memory_order_acquire);
    return level && actor.mLevel == static_cast<ILevel*>(level);
}

bool hookReady(Actor const& actor) {
    if (!activeFlag.load(std::memory_order_acquire) || !actorBound(actor)) return false;
    return !actor.isClientSide() && actor.isInWorld();
}
Point point(Vec3 const& value) { return {value.x, value.y, value.z}; }
Vec3 vec(Point value) { return {value.x, value.y, value.z}; }
bool finitePoint(Point p) { return std::isfinite(p.x) && std::isfinite(p.y) && std::isfinite(p.z); }
bool samePoint(Point a, Point b) { return a.x == b.x && a.y == b.y && a.z == b.z; }

Actor* resolve(WeakEntityRef const& ref) {
    auto locked = ref.lock();
    if (!locked) return nullptr;
    return Actor::tryGetFromEntity(std::move(locked), false);
}

Traits traitsFor(Actor const& actor) {
    if (actor.isPlayer()) return Player;
    ActorType type = actor.getEntityTypeId();
    if (type == ActorType::Warden) return WardenTraits;
    if (type == ActorType::WitherBoss || type == ActorType::Dragon) return BossMelee;
    if (type == ActorType::Creeper) return CreeperMob;
    if (type == ActorType::EnderMan) return EndermanMob;
    if (type == ActorType::Spider || type == ActorType::CaveSpider) return SpiderMob;

    Traits traits = actor.hasCategory(ActorCategory::Monster) ? MonsterMelee : Passive;
    switch (type) {
    case ActorType::Zombie:
    case ActorType::Husk:
    case ActorType::Drowned:
    case ActorType::ZombieVillager:
    case ActorType::ZombieVillagerV2:
    case ActorType::ZombieNautilus:
    case ActorType::WitherSkeleton:
    case ActorType::PigZombie:
        traits |= Undead;
        break;
    case ActorType::Skeleton:
    case ActorType::Stray:
    case ActorType::Bogged:
    case ActorType::Parched:
        traits |= Undead;
        traits |= Ranged;
        break;
    case ActorType::Pillager:
    case ActorType::Blaze:
    case ActorType::Ghast:
    case ActorType::Guardian:
    case ActorType::ElderGuardian:
    case ActorType::Shulker:
        traits |= Ranged;
        break;
    case ActorType::Witch:
    case ActorType::EvocationIllager:
        traits |= Caster;
        break;
    default:
        break;
    }
    return traits;
}

float flashChannel(bt::flash::Status const& status, bt::flash::Channel channel) {
    return std::clamp(status.sample.channels[channel].intensity, 0.f, 1.f);
}

bool smokeActive(int dimension) { return bt::smoke::active(dimension); }

Policy basePolicy() {
    std::lock_guard lock(stateMutex);
    return activePolicy;
}

// Applies only the per-volume rules of smoke clouds actually crossed by this ray.
// A non-crossed cloud never changes the ray's threshold or species scaling.
Policy prepareEffects(Actor const& observer, Traits traits, Vec3 const& viewTarget, Ticks now, Input& input) {
    input.now = now;
    input.traits = traits;
    input.position = point(observer.getPosition());
    input.eye = point(observer.getEyePos());
    input.target = point(viewTarget);
    input.targetAlive = true;

    Policy chosen = basePolicy();
    int dimension = static_cast<int>(observer.getDimensionId());
#if __has_include("Smoke.h")
    if (smokeActive(dimension)) {
        bt::smoke::SegmentInfluence influence =
            bt::smoke::segmentInfluence(dimension, observer.getEyePos(), viewTarget);
        float load = 0.f;
        float total = 0.f;
        float best = -1.f;
        bool anyCover = false;
        bool hideNames = false;
        for (auto const& volume : influence.volumes) {
            if (!volume.aiCover || !(volume.thickness > 0.f)) continue;
            anyCover = true;
            total += volume.thickness;
            Policy policy = Policy::fromRules(volume.rules);
            if (volume.occlusionMilli >= 250 && volume.occlusionMilli <= 8000)
                policy.minThickness = std::clamp(float(volume.occlusionMilli) * .001f, .25f, 8.f);
            float contribution = volume.thickness * visualScale(traits, policy) / std::max(.05f, policy.minThickness);
            if (!std::isfinite(contribution) || contribution < 0.f) contribution = 0.f;
            load += contribution;
            hideNames = hideNames || volume.hideNames;
            if (contribution > best) {
                best = contribution;
                chosen = policy;
            }
        }
        input.smokeThickness = anyCover ? total : 0.f;
        input.smokeLoad = anyCover ? load : 0.f;
        if (anyCover) chosen.hidePvpNames = hideNames;
    }
#endif
    auto id = actorId(observer);
    bt::flash::Status status{};
    if (id && bt::flash::query(decodeId(id), status, now)) {
        input.blind = flashChannel(status, bt::flash::Visual);
        input.deaf = flashChannel(status, bt::flash::Hearing);
        input.concuss = flashChannel(status, bt::flash::Concuss);
    }
    return chosen;
}

Input inputFor(Actor const& observer, Actor const& target, Traits traits, Ticks now, Policy& policy) {
    Input input{};
    policy = prepareEffects(observer, traits, target.getEyePos(), now, input);
    input.targetId = actorId(target);
    input.targetTraits = target.isPlayer() ? Player : traitsFor(target);
    input.target = point(target.getPosition());
    input.targetEye = point(target.getEyePos());
    input.targetAlive = target.isAlive();
    return input;
}

Observation observationFor(std::uint64_t observer, std::uint64_t target, int dimension, Ticks now,
                           Input const& input, Result const& result) {
    Observation out;
    out.observer = observer;
    out.target = target;
    out.dimension = dimension;
    out.updatedAt = now;
    out.thickness = input.smokeThickness;
    out.effectiveThickness = result.effectiveThickness;
    out.blind = input.blind;
    out.deaf = input.deaf;
    out.concuss = input.concuss;
    out.effectiveBlind = result.effectiveBlind;
    out.effectiveDeaf = result.effectiveDeaf;
    out.lastKnown[0] = result.lastKnown.x;
    out.lastKnown[1] = result.lastKnown.y;
    out.lastKnown[2] = result.lastKnown.z;
    out.sightAllowed = result.sightAllowed;
    out.hearingAllowed = result.hearingAllowed;
    out.contactAllowed = result.contactAllowed;
    out.targetVisible = result.targetVisible;
    out.lastKnownValid = result.lastKnownValid;
    out.wardenOverload = result.wardenOverload;
    out.lastSeenAt = result.lastSeenAt;
    out.flags = result.flags;
    return out;
}

void remember(Actor const& actor) {
    auto id = actorId(actor);
    if (!id || actor.isPlayer() || actor.isClientSide()) return;
    auto weak = actor.getEntityContext().getWeakRef();
    int dimension = static_cast<int>(actor.getDimensionId());
    std::lock_guard lock(stateMutex);
    tracked.insert_or_assign(id, weak);
    knownDimensions.insert(dimension);
}

void defuseCreeper(Actor& actor) {
    auto component = actor.getEntityContext().tryGetComponent<ExplodeComponent>();
    if (!component || !component->mIsFuseLit) return;
    component->mIsFuseLit = false;
    component->mFuseLength = component->mInitialFuseLength;
}

void clearEndermanAnger(Actor& actor, std::uint64_t targetId) {
    if (!targetId) return;
    auto component = actor.getEntityContext().tryGetComponent<AngerLevelComponent>();
    if (!component) return;
    auto& nuisances = component->mNuisances.get();
    for (auto it = nuisances.begin(); it != nuisances.end();) {
        if (encodeId(it->mActorId.get()) == targetId)
            it = nuisances.erase(it);
        else
            ++it;
    }
}

bool stopNavigation(Actor& actor, std::uint64_t observer, bool always = false) {
    bool hadPlan = false;
    {
        std::lock_guard lock(stateMutex);
        hadPlan = navPlans.erase(observer) != 0;
    }
    if (!always && !hadPlan) return false;
    auto* mob = static_cast<Mob*>(&actor);
    auto component = actor.getEntityContext().tryGetComponent<NavigationComponent>();
    if (!component || !component->mNavigation) return hadPlan;
    component->mNavigation->stop(*component, *mob);
    return true;
}

bool followMemory(Actor& actor, std::uint64_t observer, Point target, Ticks now, float controlScale) {
    if (!finitePoint(target) || controlScale <= 0.f) return stopNavigation(actor, observer, true);
    {
        std::lock_guard lock(stateMutex);
        auto it = navPlans.find(observer);
        if (it != navPlans.end() && it->second.next > now && samePoint(it->second.point, target)) return true;
    }
    auto* mob = static_cast<Mob*>(&actor);
    auto component = actor.getEntityContext().tryGetComponent<NavigationComponent>();
    if (!component || !component->mNavigation) return false;
    auto path = component->mNavigation->createPath(*component, *mob, vec(target));
    if (!path) {
        component->mNavigation->stop(*component, *mob);
        std::lock_guard lock(stateMutex);
        navPlans[observer] = NavPlan{target, now + 10};
        return false;
    }
    float speed = component->mSpeed > .01f ? component->mSpeed : .8f;
    component->moveTo(*mob, std::move(path), std::clamp(speed * controlScale, .1f, 2.f));
    std::lock_guard lock(stateMutex);
    navPlans[observer] = NavPlan{target, now + 10};
    return true;
}

void applyAttackEffects(Actor& actor, std::uint64_t targetId, Traits traits, Result const& result) {
    if (!(result.interruptAttack || result.suppressTarget)) return;
    if (!(result.flags & (SmokeOccluded | VisualBlinded | RecoveryDelay | WardenOverload))) return;
    if (has(traits, Creeper)) defuseCreeper(actor);
    if (has(traits, Enderman)) clearEndermanAnger(actor, targetId);
}

bool canFollowMemory(Traits traits, Result const& result) {
    return result.lastKnownValid && has(traits, Melee) && !has(traits, Creeper) && !has(traits, Enderman) &&
           !has(traits, Warden) && result.controlStrength > 0.f;
}

bool anyRecovery() {
    for (auto const& [id, memory] : memories)
        if (memory.blocked || memory.reopening) return true;
    return false;
}

void advanceIdleRecovery(Ticks now, Ticks recoveryTicks) {
    for (auto& [id, memory] : memories) {
        if (memory.blocked && !memory.reopening) {
            memory.reopening = true;
            memory.reopenedAt = now;
        }
        if (memory.reopening && since(now, memory.reopenedAt) >= recoveryTicks) {
            memory.blocked = false;
            memory.reopening = false;
            memory.blockedAt = 0;
            memory.reopenedAt = 0;
        }
        memory.deafHigh = false;
    }
}

void pruneMemories(Ticks now, Policy const& policy) {
    for (auto it = memories.begin(); it != memories.end();) {
        auto const& memory = it->second;
        bool memoryAlive = memory.lastSeenValid && since(now, memory.lastSeenAt) <= policy.memoryTicks;
        bool wardenCooling = now < memory.wardenCooldownUntil || now < memory.wardenOverloadUntil;
        if (!memory.blocked && !memory.reopening && !memoryAlive && !wardenCooling) {
            observations.erase(it->first);
            it = memories.erase(it);
        } else {
            ++it;
        }
    }
}

bool anyKnownSmoke() {
    std::vector<int> dimensions;
    {
        std::lock_guard lock(stateMutex);
        dimensions.assign(knownDimensions.begin(), knownDimensions.end());
    }
    for (int dimension : dimensions)
        if (smokeActive(dimension)) return true;
    return false;
}

// Fast, read-only bypass for the hot hooks. A dimension-local smoke check also covers custom dimensions
// before their IDs have reached knownDimensions.
bool effectOrRecoveryActive(Actor const& actor) {
    if (bt::flash::size() != 0 || smokeActive(static_cast<int>(actor.getDimensionId()))) return true;
    std::lock_guard lock(stateMutex);
    return anyRecovery();
}

Observation makeQueryObservation(Actor const& observer, Actor const& target, Ticks now, Memory memory) {
    Policy policy = basePolicy();
    Input input = inputFor(observer, target, traitsFor(observer), now, policy);
    Result result = evaluate(memory, input, policy);
    return observationFor(actorId(observer), actorId(target), static_cast<int>(observer.getDimensionId()), now, input,
                          result);
}

bool readCanSee(Actor& observer, Vec3 const& targetPos) {
    if (!effectOrRecoveryActive(observer)) return true;
    auto id = actorId(observer);
    if (!id) return true;
    Memory memory;
    {
        std::lock_guard lock(stateMutex);
        auto it = memories.find(id);
        if (it != memories.end()) memory = it->second;
    }
    Ticks now = currentTick.load(std::memory_order_relaxed);
    Input input{};
    Policy policy = prepareEffects(observer, traitsFor(observer), targetPos, now, input);
    if (!memory.blocked && !memory.reopening && input.smokeThickness <= 0.f && input.blind <= 0.f &&
        input.smokeLoad <= 0.f)
        return true;
    // Actor::canSee has no target ID and may be an unrelated probe. Keep this path read-only.
    input.targetId = 0;
    Result result = evaluate(memory, input, policy);
    return result.sightAllowed || result.contactAllowed;
}

LL_TYPE_INSTANCE_HOOK(PerceptionCanSee, ll::memory::HookPriority::High, Actor, &Actor::canSee, bool,
                      Vec3 const& targetPos, ShapeType obstructionType) {
    if (!hookReady(*this)) return origin(targetPos, obstructionType);
    bool original = origin(targetPos, obstructionType);
    if (!original) return original;
    if (has(traitsFor(*this), Player)) return original;
    return readCanSee(*this, targetPos);
}

LL_TYPE_INSTANCE_HOOK(PerceptionSetTarget, ll::memory::HookPriority::High, Mob, &Mob::$setTarget, void,
                      Actor* target) {
    if (!hookReady(*this)) {
        origin(target);
        return;
    }
    if (!target) {
        // Do not erase memory or recovery here. A temporarily missing target can still be recalled.
        origin(nullptr);
        return;
    }
    if (!effectOrRecoveryActive(*this) || !actorBound(*target)) {
        origin(target);
        return;
    }
    auto observerId = actorId(*this);
    auto targetId = actorId(*target);
    if (!observerId || !targetId) {
        origin(target);
        return;
    }
    Ticks now = currentTick.load(std::memory_order_relaxed);
    Traits traits = traitsFor(*this);
    Policy policy = basePolicy();
    Input input = inputFor(*this, *target, traits, now, policy);
    bool effect = input.smokeThickness > 0.f || input.smokeLoad > 0.f || input.blind > 0.f;
    bool recovery = false;
    {
        std::lock_guard lock(stateMutex);
        auto it = memories.find(observerId);
        recovery = it != memories.end() && (it->second.blocked || it->second.reopening);
    }
    if (!effect && !recovery) {
        origin(target);
        return;
    }

    Memory memory;
    Result result;
    {
        std::lock_guard lock(stateMutex);
        memory = memories[observerId];
        result = evaluate(memory, input, policy);
        memories[observerId] = memory;
        observations[observerId] =
            observationFor(observerId, targetId, static_cast<int>(this->getDimensionId()), now, input, result);
    }
    if (result.suppressTarget || result.clearTarget) {
        applyAttackEffects(*this, targetId, traits, result);
        origin(nullptr);
        if (result.suppressTarget && canFollowMemory(traits, result))
            followMemory(*this, observerId, result.lastKnown, now, result.controlStrength);
        else
            stopNavigation(*this, observerId, true);
        if (result.clearTarget) {
            std::lock_guard lock(stateMutex);
            resetTargetMemory(memories[observerId]);
            observations.erase(observerId);
            tracked.erase(observerId);
        } else {
            remember(*this);
        }
        return;
    }
    origin(target);
    stopNavigation(*this, observerId, false);
    remember(*this);
}

} // namespace

bool enabled() { return activeFlag.load(std::memory_order_relaxed); }
Ticks now() { return currentTick.load(std::memory_order_relaxed); }

bool enable() {
    if (enabled()) return true;
    canSeeHookInstalled = PerceptionCanSee::hook() == 0;
    setTargetHookInstalled = PerceptionSetTarget::hook() == 0;
    if (!canSeeHookInstalled && !setTargetHookInstalled) return false;
    activeFlag.store(true, std::memory_order_release);
    return true;
}

void disable() {
    activeFlag.store(false, std::memory_order_release);
    if (setTargetHookInstalled) {
        PerceptionSetTarget::unhook();
        setTargetHookInstalled = false;
    }
    if (canSeeHookInstalled) {
        PerceptionCanSee::unhook();
        canSeeHookInstalled = false;
    }
    clear();
}

void clear() {
    std::lock_guard lock(stateMutex);
    memories.clear();
    observations.clear();
    tracked.clear();
    navPlans.clear();
    knownDimensions = {0, 1, 2};
    currentTick.store(0, std::memory_order_relaxed);
    activeLevel.store(nullptr, std::memory_order_release);
}

std::size_t size() {
    std::lock_guard lock(stateMutex);
    return memories.size();
}

void configure(Rules const& rules) {
    std::lock_guard lock(stateMutex);
    activePolicy = Policy::fromRules(rules);
}

Policy policy() {
    std::lock_guard lock(stateMutex);
    return activePolicy;
}

void tick(Level& level, std::uint64_t now) {
    currentTick.store(now, std::memory_order_relaxed);
    if (!enabled()) return;
    if (level.isClientSide()) {
        activeLevel.store(nullptr, std::memory_order_release);
        return;
    }
    activeLevel.store(&level, std::memory_order_release);
    Policy base = basePolicy();

    bool hasEffect = bt::flash::size() != 0 || anyKnownSmoke();
    bool recovery = false;
    {
        std::lock_guard lock(stateMutex);
        recovery = anyRecovery();
    }
    if (!hasEffect) {
        std::vector<std::uint64_t> finishedNavigation;
        {
            std::lock_guard lock(stateMutex);
            if (recovery) advanceIdleRecovery(now, base.recoveryTicks);
            for (auto const& [id, plan] : navPlans) {
                auto it = memories.find(id);
                if (it == memories.end() || (!it->second.blocked && !it->second.reopening))
                    finishedNavigation.push_back(id);
            }
            pruneMemories(now, base);
        }
        for (auto id : finishedNavigation) {
            WeakEntityRef weak;
            bool found = false;
            {
                std::lock_guard lock(stateMutex);
                auto it = tracked.find(id);
                if (it != tracked.end()) {
                    weak = it->second;
                    found = true;
                }
            }
            Actor* actor = found ? resolve(weak) : nullptr;
            if (actor) {
                stopNavigation(*actor, id, true);
            } else {
                std::lock_guard lock(stateMutex);
                navPlans.erase(id);
            }
        }
        {
            std::lock_guard lock(stateMutex);
            for (auto it = tracked.begin(); it != tracked.end();) {
                if (!memories.contains(it->first) && !navPlans.contains(it->first))
                    it = tracked.erase(it);
                else
                    ++it;
            }
        }
        return;
    }
    if (base.scanInterval > 1 && now % base.scanInterval != 0) return;

    std::vector<std::pair<std::uint64_t, WeakEntityRef>> refs;
    {
        std::lock_guard lock(stateMutex);
        refs.reserve(tracked.size());
        for (auto const& [id, ref] : tracked) refs.emplace_back(id, ref);
    }
    std::vector<std::uint64_t> expired;
    for (auto const& [observer, weak] : refs) {
        Actor* actor = resolve(weak);
        if (!actor || !actor->isAlive() || actor->isClientSide() || actor->isPlayer() ||
            !actor->hasCategory(ActorCategory::Mob)) {
            if (actor) stopNavigation(*actor, observer, true);
            {
                std::lock_guard lock(stateMutex);
                navPlans.erase(observer);
                memories.erase(observer);
                observations.erase(observer);
            }
            expired.push_back(observer);
            continue;
        }
        Traits traits = traitsFor(*actor);
        int dimension = static_cast<int>(actor->getDimensionId());
        auto targetUnique = actor->mTargetId.get();
        if (!validId(targetUnique)) {
            Memory memory;
            bool known = false;
            {
                std::lock_guard lock(stateMutex);
                auto it = memories.find(observer);
                if (it != memories.end()) {
                    memory = it->second;
                    known = true;
                }
            }
            bool needsRecovery = known && (memory.blocked || memory.reopening);
            bool warden = has(traits, Warden);
            if (!needsRecovery && !warden) {
                if (known) {
                    std::lock_guard lock(stateMutex);
                    resetTargetMemory(memories[observer]);
                    observations.erase(observer);
                }
                expired.push_back(observer);
                continue;
            }
            Input input{};
            Policy policy = prepareEffects(*actor, traits, needsRecovery && memory.lastSeenValid ? vec(memory.lastSeen)
                                                                                               : actor->getFeetPos(),
                                           now, input);
            input.targetAlive = true;
            Memory current = memory;
            Result result = evaluate(current, input, policy);
            {
                std::lock_guard lock(stateMutex);
                memories[observer] = current;
                observations[observer] = observationFor(observer, 0, dimension, now, input, result);
            }
            if (known && !result.lastKnownValid && current.lastTarget != 0) {
                resetTargetMemory(current);
                {
                    std::lock_guard lock(stateMutex);
                    memories[observer] = current;
                    observations.erase(observer);
                }
                stopNavigation(*actor, observer, true);
                expired.push_back(observer);
                continue;
            }
            if (needsRecovery && current.lastSeenValid && (current.blocked || current.reopening) &&
                has(traits, Melee) && !has(traits, Creeper) && !has(traits, Enderman) && !has(traits, Boss) &&
                !has(traits, Warden))
                followMemory(*actor, observer, current.lastSeen, now, 1.f);
            else if (!current.blocked && !current.reopening)
                stopNavigation(*actor, observer, false);
            if (!current.blocked && !current.reopening && !warden) expired.push_back(observer);
            continue;
        }

        std::uint64_t targetId = encodeId(targetUnique);
        Actor* target = level.fetchEntity(targetUnique, false);
        if (!target || !target->isAlive() || target->getDimensionId() != actor->getDimensionId()) {
            Memory memory;
            {
                std::lock_guard lock(stateMutex);
                auto it = memories.find(observer);
                if (it != memories.end()) memory = it->second;
            }
            Input input{};
            input.now = now;
            input.targetId = targetId;
            input.traits = traits;
            input.position = point(actor->getPosition());
            input.eye = point(actor->getEyePos());
            input.target = input.position;
            input.targetAlive = false;
            Result result = evaluate(memory, input, basePolicy());
            {
                std::lock_guard lock(stateMutex);
                memories[observer] = memory;
                observations.erase(observer);
            }
            stopNavigation(*actor, observer, true);
            actor->setTarget(nullptr);
            expired.push_back(observer);
            continue;
        }

        Policy policy = basePolicy();
        Input input = inputFor(*actor, *target, traits, now, policy);
        Memory memory;
        Result result;
        {
            std::lock_guard lock(stateMutex);
            memory = memories[observer];
            result = evaluate(memory, input, policy);
            memories[observer] = memory;
            observations[observer] = observationFor(observer, targetId, dimension, now, input, result);
        }
        if (result.interruptAttack || result.suppressTarget)
            applyAttackEffects(*actor, targetId, traits, result);
        if (result.suppressTarget || result.clearTarget) actor->setTarget(nullptr);
        if (result.suppressTarget) {
            if (canFollowMemory(traits, result))
                followMemory(*actor, observer, result.lastKnown, now, result.controlStrength);
            else
                stopNavigation(*actor, observer, true);
        } else if (result.targetVisible || result.clearTarget) {
            stopNavigation(*actor, observer, result.clearTarget);
        }
        if (result.clearTarget) {
            {
                std::lock_guard lock(stateMutex);
                resetTargetMemory(memories[observer]);
                observations.erase(observer);
            }
            expired.push_back(observer);
        }
    }
    if (!expired.empty()) {
        std::lock_guard lock(stateMutex);
        for (auto id : expired) tracked.erase(id);
    }
}

bool snapshot(std::uint64_t observer, Observation& out) {
    if (!enabled() || !observer) return false;
    {
        std::lock_guard lock(stateMutex);
        auto it = observations.find(observer);
        if (it == observations.end()) return false;
        out = it->second;
    }
    auto level = ll::service::getLevel();
    if (!level) return false;
    auto* actor = level->fetchEntity(decodeId(observer), false);
    if (!actor || !actor->isAlive() || actor->isClientSide()) return false;
    if (static_cast<int>(actor->getDimensionId()) != out.dimension) return false;
    if (out.target) {
        auto* target = level->fetchEntity(decodeId(out.target), false);
        if (!target || !target->isAlive() || target->getDimensionId() != actor->getDimensionId()) return false;
    }
    return true;
}

bool query(std::uint64_t observer, std::uint64_t target, Observation& out, std::uint64_t now) {
    if (!observer || !target || observer == target) return false;
    auto level = ll::service::getLevel();
    if (!level) return false;
    auto* from = level->fetchEntity(decodeId(observer), false);
    auto* to = level->fetchEntity(decodeId(target), false);
    if (!from || !to || !from->isAlive() || !to->isAlive() || from->isClientSide() || to->isClientSide() ||
        from->getDimensionId() != to->getDimensionId())
        return false;
    Memory memory;
    {
        std::lock_guard lock(stateMutex);
        auto it = memories.find(observer);
        if (it != memories.end()) memory = it->second;
    }
    out = makeQueryObservation(*from, *to, now, memory);
    return true;
}

bool queryLine(int dimension, Vec3 const& from, Vec3 const& to, float minThickness, LineObservation& out) {
    if (dimension < 0 || !std::isfinite(from.x) || !std::isfinite(from.y) || !std::isfinite(from.z) ||
        !std::isfinite(to.x) || !std::isfinite(to.y) || !std::isfinite(to.z) ||
        std::abs(from.x) > 30'000'000.f || std::abs(from.z) > 30'000'000.f || std::abs(from.y) > 4096.f ||
        std::abs(to.x) > 30'000'000.f || std::abs(to.z) > 30'000'000.f || std::abs(to.y) > 4096.f)
        return false;
    float dx = to.x - from.x, dy = to.y - from.y, dz = to.z - from.z;
    if (dx * dx + dy * dy + dz * dz < 1.e-8f) return false;
    if (!std::isfinite(minThickness) || minThickness < 0.f) return false;
    float value = bt::smoke::thickness(dimension, from, to);
    out.thickness = std::isfinite(value) && value > 0.f ? value : 0.f;
    float threshold = minThickness > 0.f ? minThickness : 1.f;
    out.occluded = out.thickness >= threshold;
    return true;
}
} // namespace bt::perception