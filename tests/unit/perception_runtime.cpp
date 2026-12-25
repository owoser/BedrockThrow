// SPDX-License-Identifier: GPL-3.0-only
// Compile with perception_stubs, smoke_wake_stubs, src-common and nlohmann_json on the include path.
// Only LL objects and the smoke/flash providers are simulated. Exercise actual hooks, tick and SDK inputs.
#include "../../src-runtime/Flash.h"
#include "../../src-runtime/Smoke.h"
#include "../../src-runtime/SmokeWake.h"
#include <cassert>
#include <cstdio>
#include <map>
#include <string>
#include <unordered_map>
#include <vector>

enum class ActorCategory { Mob, Monster };
enum class ActorType {
    Warden, WitherBoss, Dragon, Creeper, EnderMan, Spider, CaveSpider, Zombie, Husk, Drowned, ZombieVillager,
    ZombieVillagerV2, ZombieNautilus, WitherSkeleton, PigZombie, Skeleton, Stray, Bogged, Parched, Pillager,
    Blaze, Ghast, Guardian, ElderGuardian, Shulker, Witch, EvocationIllager
};
struct ILevel {};
class Actor;
struct WeakEntityRef {
    Actor* actor{};
    Actor* lock() const { return actor; }
};
template <class T> struct Field {
    T value{};
    T& get() { return value; }
};
struct ExplodeComponent {
    bool mIsFuseLit{};
    int mFuseLength{}, mInitialFuseLength{};
};
struct Nuisance {
    Field<ActorUniqueID> mActorId;
};
struct AngerLevelComponent {
    Field<std::vector<Nuisance>> mNuisances;
};
struct NavigationComponent {
    NavigationComponent* mNavigation{};
    float mSpeed{};
    void stop(NavigationComponent&, Actor&) {}
    bool createPath(NavigationComponent&, Actor&, Vec3) { return true; }
    void moveTo(Actor&, bool, float) {}
};
enum class AttackState { Normal };
struct HumanoidMonsterAttackStateComponent {
    AttackState mState{};
};
struct AttackAnimationComponent {
    int mAttackAnimationTick{};
};
struct BaseGoal {
    Field<std::string> mName;
    void stop() {}
};
struct PrioritizedGoal {
    Field<BaseGoal*> mGoal;
    bool mUsed{}, mToStart{};
};
struct GoalSelectorComponent {
    Field<std::map<int, PrioritizedGoal>> mGoalMap;
};
class Actor {
public:
    bool mInitialized = true, mAdded = true, mRemoved = false, alive = true;
    ILevel* mLevel = nullptr;
    ActorUniqueID id, mTargetId;
    ActorType type = ActorType::Skeleton;
    int dimension = 7;
    Vec3 pos{};
    int calls{};
    bool hasUniqueID() const { return id.rawID != -1; }
    ActorUniqueID getOrCreateUniqueID() const { return id; }
    bool isClientSide() const { return false; }
    bool isInWorld() const { return mAdded; }
    bool isPlayer() const { return false; }
    bool isAlive() const { return alive; }
    bool hasCategory(ActorCategory) const { return true; }
    ActorType getEntityTypeId() const { return type; }
    int getDimensionId() const { return dimension; }
    Vec3 getEyePos() const { return pos; }
    Vec3 getFeetPos() const { return pos; }
    Vec3 getPosition() const { return pos; }
    Actor const& getEntityContext() const { return *this; }
    Actor& getEntityContext() { return *this; }
    WeakEntityRef getWeakRef() const { return {const_cast<Actor*>(this)}; }
    static Actor* tryGetFromEntity(Actor* actor, bool) { return actor; }
    template <class T> T* tryGetComponent() { return nullptr; }
    void setTarget(Actor* target) { mTargetId = target ? target->id : ActorUniqueID::INVALID_ID(); }
    void origin(Actor* target) { ++calls; setTarget(target); }
    bool origin(Vec3 const&, int) { ++calls; return true; }
};
using Mob = Actor;
using ShapeType = int;
struct DimensionType { int value; };
struct AABB { Vec3 min, max; };
struct Candidate {
    Actor* actor;
    Actor* get() const { return actor; }
};
class Dimension {
public:
    std::vector<Candidate> nearby;
    Dimension* lock() { return this; }
    Dimension& getBlockSourceFromMainChunkSource() { return *this; }
    std::span<Candidate> fetchEntities(Actor*, AABB const&, bool, bool) { return nearby; }
};
class Level : public ILevel {
public:
    std::vector<Actor*> entities;
    bool isClientSide() const { return false; }
    Dimension region;
    Dimension& getDimension(DimensionType dim) { assert(dim.value == 7); return region; }
    Actor* fetchEntity(ActorUniqueID id, bool) {
        for (auto actor : entities)
            if (actor->id == id) return actor;
        return nullptr;
    }
};
namespace ll::service {
Level* live{};
Level* getLevel() { return live; }
}
namespace bt::smoke {
SegmentInfluence ray;
std::size_t boundCount = 1;
std::vector<WakeBounds> wakeBounds() {
    return std::vector<WakeBounds>(boundCount, WakeBounds{7, {}, {}, 0.f, 0});
}
bool anyActive() { return !ray.volumes.empty(); }
bool active(int dim, std::uint64_t scopeId) {
    (void)scopeId;
    return dim == 7 && anyActive();
}
SegmentInfluence segmentInfluence(int, Vec3 const&, Vec3 const&, std::uint64_t scopeId) {
    (void)scopeId;
    return ray;
}
float thickness(int, Vec3 const&, Vec3 const&, std::uint64_t scopeId) {
    (void)scopeId;
    return ray.thickness;
}
}
namespace bt::flash {
std::unordered_map<std::int64_t, Status> samples;
std::size_t size() { return samples.size(); }
std::size_t affectedMobs(std::span<ActorUniqueID> out) {
    std::size_t n = 0;
    for (auto const& [id, sample] : samples) {
        if (n == out.size()) break;
        out[n++] = {id};
    }
    return n;
}
bool query(ActorUniqueID id, Status& out, Tick) {
    auto it = samples.find(id.rawID);
    if (it == samples.end()) return false;
    out = it->second;
    return true;
}
}
#define BT_PERCEPTION_UNIT_TEST
#define LL_TYPE_INSTANCE_HOOK(Name, Priority, Type, Method, Ret, ...) \
    struct Name : Type { static int hook() { return 0; } static void unhook() {} Ret run(__VA_ARGS__); }; \
    Ret Name::run(__VA_ARGS__)
#include "../../src-runtime/Perception.cpp"
#undef LL_TYPE_INSTANCE_HOOK

namespace bt::perception {
struct World {
    Level level;
    PerceptionSetTarget observer;
    Actor target;
    World() {
        ll::service::live = &level;
        observer.id = {10};
        target.id = {-212};
        target.pos = {7.f, 1.f, 0.f};
        observer.mLevel = target.mLevel = &level;
        level.entities = {&observer, &target};
        assert(enable());
        tick(level, 1);
    }
    ~World() {
        disable();
        smoke::ray = {};
        smoke::boundCount = 1;
        flash::samples.clear();
        ll::service::live = nullptr;
    }
};

void testProductionSmoke() {
    World world;
    auto volume = [](float t, bool cover) {
        smoke::SmokeInfluence v;
        v.thickness = t;
        v.aiCover = cover;
        v.occlusionMilli = cover ? 1000 : 250;
        if (!cover) v.rules[rule::perceptionVision] = 0.f;
        return v;
    };
    auto ray = [&](float all, float cover, std::vector<smoke::SmokeInfluence> volumes, bool blocked) {
        smoke::ray = {all, cover, 1, std::move(volumes)};
        Observation obs;
        assert(query(10, actorId(world.target), obs, 2));
        assert(std::abs(obs.thickness - cover) < .00001f);
        assert(bool(obs.flags & SmokeOccluded) == blocked);
        assert(obs.sightAllowed != blocked && size() == 0);
        LineObservation line{};
        assert(queryLine(7, {}, world.target.pos, 1.f, line) && line.thickness == all);
    };
    ray(1.f, 1.f, {volume(1.f, true)}, true);
    ray(1.f, 1.f, {volume(1.f, true), volume(1.f, false)}, true);
    ray(1.45f, .95f, {volume(.95f, true), volume(.95f, true), volume(.5f, false)}, false);
    ray(1.5f, 1.25f, {volume(.75f, true), volume(.75f, true), volume(.75f, false)}, true);
    ray(1.f, 0.f, {volume(1.f, false)}, false);
    ray(1.f, 1.f, {volume(1.f, true), volume(1.f, false)}, true);
    world.observer.run(&world.target);
    assert(world.observer.calls == 1 && world.observer.mTargetId.rawID == -1);
}

void testObserverCooldown() {
    for (int loss = 0; loss < 4; ++loss) {
        World w;
        auto& mob = w.observer;
        mob.type = ActorType::Warden;
        mob.setTarget(&w.target);
        auto& source = flash::samples[10];
        source.dimension = 7;
        source.sample.channels[flash::Hearing] = {1.f, 120, 0};
        tick(w.level, 4);
        assert(mob.mTargetId.rawID == -1);
        assert(memories.at(10).wardenOverloadUntil == 34 && memories.at(10).wardenCooldownUntil == 244);
        if (loss < 3) {
            mob.setTarget(&w.target);
            if (loss == 0) w.target.alive = false;
            if (loss == 1) w.level.entities.pop_back();
            if (loss == 2) w.target.dimension = 1;
            tick(w.level, 8);
            assert(mob.mTargetId.rawID == -1);
            w.target.alive = true;
            w.target.dimension = 7;
            if (loss == 1) w.level.entities.push_back(&w.target);
            mob.run(&w.target);
            assert(mob.mTargetId.rawID == -1 && memories.at(10).wardenOverloadUntil == 34);
        }
        tick(w.level, 76);
        assert(memories.at(10).lastTarget == 0 && memories.at(10).deafHigh);
        assert(memories.at(10).wardenCooldownUntil == 244);
        mob.run(&w.target);
        assert(mob.mTargetId == w.target.id);
        source.sample.channels[flash::Hearing].intensity = 0.f;
        tick(w.level, 80);
        source.sample.channels[flash::Hearing].intensity = 1.f;
        tick(w.level, 84);
        assert(mob.mTargetId == w.target.id && memories.at(10).wardenCooldownUntil == 244);
        tick(w.level, 248);
        assert(mob.mTargetId == w.target.id);
        source.sample.channels[flash::Hearing].intensity = 0.f;
        tick(w.level, 252);
        source.sample.channels[flash::Hearing].intensity = 1.f;
        tick(w.level, 256);
        assert(mob.mTargetId.rawID == -1 && memories.at(10).wardenOverloadUntil == 286);
    }
}
void testSourceAndPhases() {
    World w;
    auto& source = flash::samples[10];
    source.dimension = 7;
    source.sample.channels[flash::Concuss] = {.6f, 12, 24};
    w.observer.setTarget(&w.target);
    tick(w.level, 4);
    assert(stats().actionsInterrupted == 1);
    source.sample.channels[flash::Concuss] = {.6f, 0, 24};
    tick(w.level, 8);
    assert(stats().actionsInterrupted == 1 && w.observer.mTargetId == w.target.id);
    source.sample.channels[flash::Visual] = {.3f, 15, 20};
    source.sample.channels[flash::Hearing] = {.8f, 20, 35};
    source.policies[flash::Visual].visionWeight = 2.f;
    source.policies[flash::Hearing].hearingWeight = .25f;
    smoke::SmokeInfluence volume;
    volume.thickness = 1.f;
    smoke::ray = {1.f, 1.f, 1, {volume}};
    Observation obs;
    assert(query(10, actorId(w.target), obs, 9));
    assert((obs.flags & SmokeOccluded) && (obs.flags & VisualBlinded) && obs.hearingAllowed);
    assert(std::abs(obs.effectiveBlind - .6f) < .0001f && std::abs(obs.effectiveDeaf - .2f) < .0001f);
    smoke::ray = {};
    tick(w.level, 12);
    assert(stats().actionsInterrupted == 2 && w.observer.mTargetId.rawID == -1);
    source.dimension = 1;
    assert(query(10, actorId(w.target), obs, 13));
    assert(obs.blind == 0.f && obs.deaf == 0.f && obs.concuss == 0.f);
}

void testDiscoveryBudgets() {
    World w;
    std::vector<Actor> crowd(805);
    for (std::size_t i = 0; i < crowd.size(); ++i) {
        auto& a = crowd[i];
        a.id = {1000 + static_cast<std::int64_t>(i)};
        a.mLevel = &w.level;
        a.setTarget(&w.target);
        w.level.region.nearby.push_back({&a});
    }
    assert(stats().discoveryScans == 0 && stats().trackedProcessed == 0);
    smoke::ray.volumes.emplace_back().thickness = .25f;
    smoke::ray.thickness = smoke::ray.coverThickness = .25f;
    for (Ticks t = 4; t <= 20; t += 4) {
        auto before = stats();
        tick(w.level, t);
        auto after = stats();
        assert(after.discoveryScanned - before.discoveryScanned == DiscoveryBatch);
        assert(after.trackedProcessed - before.trackedProcessed <= TrackedBatch);
        assert(after.discoveryRegions - before.discoveryRegions == 1);
    }
    assert(size() == crowd.size());
    smoke::boundCount = 40;
    auto before = stats();
    tick(w.level, 24);
    assert(stats().discoveryRegions - before.discoveryRegions == RegionBatch);
    assert(stats().discoveryScanned - before.discoveryScanned <= DiscoveryBatch);
    smoke::ray = {};
    before = stats();
    for (Ticks t = 100; t < 105; ++t) {
        auto last = stats();
        tick(w.level, t);
        assert(stats().trackedProcessed - last.trackedProcessed <= TrackedBatch);
    }
    assert(stats().discoveryScans == before.discoveryScans);
    assert(!size() && tracked.empty() && !maintenancePending.load());
    before = stats();
    tick(w.level, 106);
    assert(stats().idleTicks == before.idleTicks + 1);
    assert(stats().trackedProcessed == before.trackedProcessed && !anyRecovery());
}
} // namespace bt::perception

int main() {
    bt::perception::testProductionSmoke();
    bt::perception::testObserverCooldown();
    bt::perception::testSourceAndPhases();
    bt::perception::testDiscoveryBudgets();
    std::puts("PASS: Perception.cpp production smoke, target loss, observer cooldown, phases, sources and budgets");
}
