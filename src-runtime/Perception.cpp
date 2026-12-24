// SPDX-License-Identifier: GPL-3.0-only
#include "Perception.h"
#include "Flash.h"
#include "ll/api/memory/Hook.h"
#include "ll/api/service/Bedrock.h"
#include "mc/deps/core/math/Vec3.h"
#include "mc/world/actor/Actor.h"
#include "mc/world/actor/ActorCategory.h"
#include "mc/world/actor/ActorType.h"
#include "mc/world/level/Level.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <limits>
#include <mutex>
#include <unordered_map>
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

std::recursive_mutex stateMutex;
std::unordered_map<std::uint64_t, Memory> memories;
std::unordered_map<std::uint64_t, Observation> observations;
Policy activePolicy{};
std::atomic<std::uint64_t> currentTick{0};
std::atomic_bool activeFlag{false};
bool hookInstalled = false;

std::uint64_t actorId(Actor const& actor) {
    auto id = actor.getOrCreateUniqueID().rawID;
    return id > 0 ? static_cast<std::uint64_t>(id) : 0;
}

Point point(Vec3 const& value) { return {value.x, value.y, value.z}; }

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

bool smokeActive(int dimension) {
    if (dimension < 0 || dimension > 2) return false;
    return bt::smoke::active(dimension);
}

float smokeThickness(int dimension, Actor const& observer, Actor const& target) {
    if (!smokeActive(dimension)) return 0.f;
    auto from = observer.getEyePos();
    auto to = target.getEyePos();
    float value = bt::smoke::thickness(dimension, from, to);
    return std::isfinite(value) && value > 0.f ? value : 0.f;
}

Input inputFor(Actor const& observer, Actor const& target, Traits traits, Ticks now) {
    Input input{};
    auto observerId = actorId(observer);
    int dimension = static_cast<int>(observer.getDimensionId());
    input.now = now;
    input.targetId = actorId(target);
    input.traits = traits;
    input.position = point(observer.getPosition());
    input.eye = point(observer.getEyePos());
    input.target = point(target.getPosition());
    input.targetEye = point(target.getEyePos());
    input.smokeThickness = smokeThickness(dimension, observer, target);
    bt::flash::Status status{};
    if (bt::flash::query(ActorUniqueID{static_cast<std::int64_t>(observerId)}, status, now)) {
        input.blind = flashChannel(status, bt::flash::Visual);
        input.deaf = flashChannel(status, bt::flash::Hearing);
        input.concuss = flashChannel(status, bt::flash::Concuss);
    }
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

bool overrideCanSee(Actor const& observer, Vec3 const& targetPos) {
    if (!activeFlag.load(std::memory_order_relaxed) || observer.isClientSide()) return true;
    Traits traits = traitsFor(observer);
    if (has(traits, Player)) return true;

    Policy policy;
    {
        std::lock_guard lock(stateMutex);
        policy = activePolicy;
    }

    Ticks now = currentTick.load(std::memory_order_relaxed);
    int dimension = static_cast<int>(observer.getDimensionId());
    std::uint64_t id = actorId(observer);
    Input input{};
    input.now = now;
    input.traits = traits;
    input.position = point(observer.getPosition());
    input.eye = point(observer.getEyePos());
    input.target = point(targetPos);
    input.smokeThickness = smokeActive(dimension) ? bt::smoke::thickness(dimension, observer.getEyePos(), targetPos) : 0.f;
    if (!std::isfinite(input.smokeThickness) || input.smokeThickness < 0.f) input.smokeThickness = 0.f;
    bt::flash::Status status{};
    if (bt::flash::query(ActorUniqueID{static_cast<std::int64_t>(id)}, status, now)) {
        input.blind = flashChannel(status, bt::flash::Visual);
        input.deaf = flashChannel(status, bt::flash::Hearing);
        input.concuss = flashChannel(status, bt::flash::Concuss);
    }
    Memory memory;
    Result result;
    {
        std::lock_guard lock(stateMutex);
        auto [it, inserted] = memories.try_emplace(id);
        if (inserted) it->second = Memory{};
        memory = it->second;
        result = evaluate(memory, input, policy);
        it->second = memory;
    }
    return result.sightAllowed || result.contactAllowed;
}

LL_TYPE_INSTANCE_HOOK(PerceptionCanSee, ll::memory::HookPriority::High, Actor, &Actor::canSee, bool,
                      Vec3 const& targetPos, ShapeType obstructionType) {
    bool original = origin(targetPos, obstructionType);
    if (!original || !activeFlag.load(std::memory_order_relaxed)) return original;
    return overrideCanSee(*this, targetPos);
}

bool anyRecovery() {
    for (auto const& [id, memory] : memories)
        if (memory.blocked || memory.reopening) return true;
    return false;
}

bool anySmoke() {
    return smokeActive(0) || smokeActive(1) || smokeActive(2);
}

void pruneMemories(Ticks now, Policy const& policy) {
    for (auto it = memories.begin(); it != memories.end();) {
        auto const& memory = it->second;
        bool memoryAlive = memory.lastSeenValid && since(now, memory.lastSeenAt) <= policy.memoryTicks;
        bool wardenCooling = now < memory.wardenCooldownUntil || now < memory.wardenOverloadUntil;
        if (!memory.blocked && !memory.reopening && !memoryAlive && !wardenCooling)
            it = memories.erase(it);
        else
            ++it;
    }
}

bool findActor(Level& level, std::uint64_t id, Actor*& actor) {
    auto actors = level.getRuntimeActorList();
    for (auto* candidate : actors) {
        if (candidate && actorId(*candidate) == id) {
            actor = candidate;
            return true;
        }
    }
    actor = nullptr;
    return false;
}

Observation makeQueryObservation(Actor const& observer, Actor const& target, Ticks now, Memory memory) {
    Traits traits = traitsFor(observer);
    Input input = inputFor(observer, target, traits, now);
    Policy policy;
    { std::lock_guard lock(stateMutex); policy = activePolicy; }
    Result result = evaluate(memory, input, policy);
    return observationFor(actorId(observer), actorId(target), static_cast<int>(observer.getDimensionId()), now, input,
                          result);
}

} // namespace

bool enabled() { return activeFlag.load(std::memory_order_relaxed); }

bool enable() {
    if (enabled()) return true;
    if (PerceptionCanSee::hook() != 0) return false;
    hookInstalled = true;
    activeFlag.store(true, std::memory_order_relaxed);
    return true;
}

void disable() {
    activeFlag.store(false, std::memory_order_relaxed);
    if (hookInstalled) {
        PerceptionCanSee::unhook();
        hookInstalled = false;
    }
    clear();
}

void clear() {
    std::lock_guard lock(stateMutex);
    memories.clear();
    observations.clear();
    currentTick.store(0, std::memory_order_relaxed);
}

std::size_t size() {
    std::lock_guard lock(stateMutex);
    return observations.size();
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
    if (!enabled() || level.isClientSide()) return;
    Policy policyNow;
    {
        std::lock_guard lock(stateMutex);
        policyNow = activePolicy;
    }
    if (policyNow.scanInterval > 1 && now % policyNow.scanInterval != 0) return;

    bool hasEffect = anySmoke() || bt::flash::size() != 0;
    {
        std::lock_guard lock(stateMutex);
        bool recovery = anyRecovery();
        if (!hasEffect && !recovery) {
            pruneMemories(now, policyNow);
            return;
        }
    }

    auto actors = level.getRuntimeActorList();
    std::unordered_map<std::uint64_t, Actor*> byId;
    byId.reserve(actors.size());
    for (auto* actor : actors) {
        if (!actor) continue;
        auto id = actorId(*actor);
        if (id) byId.emplace(id, actor);
    }

    for (auto* actor : actors) {
        if (!actor || actor->isClientSide() || actor->isPlayer() || !actor->isAlive()) continue;
        if (!actor->hasCategory(ActorCategory::Mob)) continue;
        auto observer = actorId(*actor);
        if (!observer) continue;
        auto targetId = actor->mTargetId->rawID;
        Traits traits = traitsFor(*actor);
        if (targetId <= 0) {
            if (!has(traits, Warden)) continue;
            Input input{};
            input.now = now;
            input.traits = traits;
            input.position = point(actor->getPosition());
            input.eye = point(actor->getEyePos());
            input.target = input.position;
            input.targetEye = input.eye;
            bt::flash::Status status{};
            if (bt::flash::query(ActorUniqueID{static_cast<std::int64_t>(observer)}, status, now)) {
                input.blind = flashChannel(status, bt::flash::Visual);
                input.deaf = flashChannel(status, bt::flash::Hearing);
                input.concuss = flashChannel(status, bt::flash::Concuss);
            }
            std::lock_guard lock(stateMutex);
            auto& memory = memories[observer];
            auto result = evaluate(memory, input, policyNow);
            observations[observer] = observationFor(observer, 0, static_cast<int>(actor->getDimensionId()), now, input,
                                                    result);
            continue;
        }
        auto found = byId.find(static_cast<std::uint64_t>(targetId));
        if (found == byId.end() || !found->second) continue;
        Actor& target = *found->second;
        if (target.getDimensionId() != actor->getDimensionId()) continue;

        Input input = inputFor(*actor, target, traits, now);
        Memory memory;
        Result result;
        {
            std::lock_guard lock(stateMutex);
            memory = memories[observer];
            result = evaluate(memory, input, policyNow);
            memories[observer] = memory;
            observations[observer] =
                observationFor(observer, actorId(target), static_cast<int>(actor->getDimensionId()), now, input, result);
        }
        if (result.clearTarget && enabled()) actor->setTarget(nullptr);
    }
}

bool snapshot(std::uint64_t observer, Observation& out) {
    std::lock_guard lock(stateMutex);
    auto it = observations.find(observer);
    if (it == observations.end()) return false;
    out = it->second;
    return true;
}

bool query(std::uint64_t observer, std::uint64_t target, Observation& out, std::uint64_t now) {
    if (!observer || !target || observer == target) return false;
    auto level = ll::service::getLevel();
    if (!level) return false;
    Actor* from = nullptr;
    Actor* to = nullptr;
    if (!findActor(*level, observer, from) || !findActor(*level, target, to) || !from || !to) return false;
    if (from->isClientSide() || to->isClientSide() || from->getDimensionId() != to->getDimensionId()) return false;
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
    float value = bt::smoke::thickness(dimension, from, to);
    out.thickness = std::isfinite(value) && value > 0.f ? value : 0.f;
    float threshold = std::isfinite(minThickness) && minThickness > 0.f ? minThickness : 1.f;
    out.occluded = out.thickness >= threshold;
    return true;
}
} // namespace bt::perception