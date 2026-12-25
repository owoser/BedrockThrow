// SPDX-License-Identifier: MIT
// Drives the real src-runtime/Trajectory.cpp with minimal engine stubs.
// Engine objects that cannot be faithfully represented (Actor lifecycle, block
// clipping and packet hooks) are isolated here. The tick fast path, dimension
// collection, SegmentTracker integration and smoke::carve calls are real code.
#include "../../src-runtime/Trajectory.h"
#include "../../src-runtime/TrajectoryModel.h"
#include "../../src-runtime/compat/TaczProbe.h"
#include <algorithm>
#include <atomic>
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <memory>
#include <string>
#include <type_traits>
#include <unordered_map>
#include <utility>
#include <vector>

struct Vec3 {
    float x = 0.f, y = 0.f, z = 0.f;
    constexpr Vec3() = default;
    constexpr Vec3(float xValue, float yValue, float zValue) : x(xValue), y(yValue), z(zValue) {}
};

struct Vec2 {};

struct AABB {
    Vec3 min{};
    Vec3 max{};
};

enum class ActorType { TypeMask };

namespace bt::smoke {
struct WakeBounds {
    int dimension = 0;
    Vec3 min{};
    Vec3 max{};
    float walkRadius = 0.f;
};
} // namespace bt::smoke

struct ActorUniqueID {
    std::int64_t rawID = 0;
};

enum class HitResultType { None, Tile };
struct HitResult {
    HitResultType mType = HitResultType::None;
    Vec3 mStartPos{};
    Vec3 mPos{};
    bool present = false;
    explicit operator bool() const { return present; }
};

enum class ShapeType { Collision };
struct DimensionType {
    int value = 0;
    explicit DimensionType(int input) : value(input) {}
};

namespace SharedTypes::v1_26_20 {
enum class MaterialType {
    Plant,
    SolidPlant,
    Leaves,
    Water,
    Lava,
    Fire,
    Glass,
    Ice,
    Grate,
    Bubble,
    PowderSnow,
    Portal,
    Stone,
};
}

struct BlockMaterial {
    SharedTypes::v1_26_20::MaterialType mType = SharedTypes::v1_26_20::MaterialType::Stone;
};
struct Block {
    bool air = true;
    SharedTypes::v1_26_20::MaterialType material = SharedTypes::v1_26_20::MaterialType::Stone;
    bool isAir() const { return air; }
    BlockMaterial getMaterial() const { return {material}; }
};

class ILevel {};
class Actor;
class Player;

class BlockSource {
  public:
    std::vector<Actor*> entities;
    using Predicate = bool (*)(BlockSource const&, Block const&, bool);
    mutable int clipCalls = 0;
    mutable int getEntitiesCalls = 0;
    HitResult clipResult{};
    HitResult clip(Vec3 const&, Vec3 const&, bool, ShapeType, int, bool, bool, void*, Predicate, bool) const {
        ++clipCalls;
        return clipResult;
    }
    std::vector<Actor*> getEntities(AABB const& query, float, ActorType, bool) const;
};

struct Dimension {
    BlockSource region;
    BlockSource& getBlockSourceFromMainChunkSource() { return region; }
};

class Actor {
  public:
    ActorUniqueID uniqueId{};
    ILevel* mLevel = nullptr;
    bool mInitialized = true;
    bool mRemoved = false;
    int dimension = 0;
    Vec3 position{};
    std::string typeName = "minecraft:arrow";

    virtual ~Actor() = default;
    virtual bool isPlayer() const { return false; }
    ActorUniqueID getOrCreateUniqueID() const { return uniqueId; }
    int getDimensionId() const { return dimension; }
    Vec3 getPosition() const { return position; }
    std::string getTypeName() const { return typeName; }
};

class Player : public Actor {
  public:
    bool isPlayer() const override { return true; }
};

inline std::vector<Actor*> BlockSource::getEntities(AABB const& query, float, ActorType, bool) const {
    ++getEntitiesCalls;
    std::vector<Actor*> out;
    for (Actor* actor : entities) {
        if (!actor) continue;
        auto const& p = actor->position;
        if (p.x >= query.min.x && p.x <= query.max.x && p.y >= query.min.y && p.y <= query.max.y &&
            p.z >= query.min.z && p.z <= query.max.z)
            out.push_back(actor);
    }
    return out;
}

class Level : public ILevel {
  public:
    bool clientSide = false;
    std::vector<std::unique_ptr<Player>> players;
    std::vector<std::unique_ptr<Actor>> actors;
    std::shared_ptr<Dimension> dimension = std::make_shared<Dimension>();
    std::unordered_map<int, std::shared_ptr<Dimension>> dimensions;
    int forEachPlayerCalls = 0;
    int actorListCalls = 0;

    Level() { dimensions.emplace(0, dimension); }
    std::shared_ptr<Dimension> dimensionFor(int id) {
        auto it = dimensions.find(id);
        if (it == dimensions.end()) it = dimensions.emplace(id, std::make_shared<Dimension>()).first;
        return it->second;
    }

    bool isClientSide() const { return clientSide; }
    template <class F>
    void forEachPlayer(F&& callback) {
        ++forEachPlayerCalls;
        for (auto& player : players)
            if (!callback(*player)) break;
    }
    std::vector<Actor*> getRuntimeActorList() {
        ++actorListCalls;
        std::vector<Actor*> out;
        out.reserve(players.size() + actors.size());
        for (auto& player : players) out.push_back(player.get());
        for (auto& actor : actors) out.push_back(actor.get());
        return out;
    }
    std::weak_ptr<Dimension> getDimension(DimensionType type) const {
        auto it = dimensions.find(type.value);
        if (it == dimensions.end()) return {};
        return it->second;
    }
    Actor& addActor(std::uint64_t id, Vec3 position, std::string type, int dim = 0) {
        auto dimensionPtr = dimensionFor(dim);
        auto actor = std::make_unique<Actor>();
        actor->uniqueId = ActorUniqueID{static_cast<std::int64_t>(id)};
        actor->mLevel = this;
        actor->position = position;
        actor->typeName = std::move(type);
        actor->dimension = dim;
        auto* raw = actor.get();
        dimensionPtr->region.entities.push_back(raw);
        actors.push_back(std::move(actor));
        return *raw;
    }
    Player& addPlayer(std::uint64_t id, int dim = 0) {
        auto dimensionPtr = dimensionFor(dim);
        auto player = std::make_unique<Player>();
        player->uniqueId = ActorUniqueID{static_cast<std::int64_t>(id)};
        player->mLevel = this;
        player->dimension = dim;
        auto* raw = player.get();
        dimensionPtr->region.entities.push_back(raw);
        players.push_back(std::move(player));
        return *raw;
    }
};

struct CarvedCall {
    int dimension = 0;
    Vec3 from{};
    Vec3 to{};
    std::uint64_t source = 0;
    std::uint64_t segment = 0;
};

namespace test_state {
inline std::vector<int> smokeDimensions;
inline std::vector<bt::smoke::WakeBounds> smokeBounds;
inline std::vector<CarvedCall> carves;
inline std::vector<std::string> infoLogs;
inline std::vector<std::string> debugLogs;
inline std::vector<std::string> warnLogs;
inline bool followOnlySmoke = false;
inline int anyActiveCalls = 0;
inline int sizeCalls = 0;
inline int activeCalls = 0;
inline int wakeBoundsCalls = 0;
inline int probeCalls = 0;
inline int hookCalls = 0;
inline int unhookCalls = 0;
inline int moveHookResult = 0;
inline int removeHookResult = 0;
inline int collisionHookResult = 0;
inline bt::compat::tacz::Probe probe{};

inline void reset() {
    smokeDimensions.clear();
    smokeBounds.clear();
    carves.clear();
    infoLogs.clear();
    debugLogs.clear();
    warnLogs.clear();
    followOnlySmoke = false;
    anyActiveCalls = 0;
    sizeCalls = 0;
    activeCalls = 0;
    wakeBoundsCalls = 0;
    probeCalls = 0;
    hookCalls = 0;
    unhookCalls = 0;
    moveHookResult = removeHookResult = collisionHookResult = 0;
    probe = bt::compat::tacz::Probe{};
    probe.installed = true;
    probe.enabled = true;
    probe.compatibility = bt::trajectory::TaczCompatibility::Beta3;
    probe.name = "TaCZ";
    probe.version = "1.2.0-beta.3";
    probe.reason = "test Beta3";
}
} // namespace test_state

namespace bt::smoke {
inline std::size_t size() {
    ++test_state::sizeCalls;
    return test_state::smokeDimensions.empty() || test_state::followOnlySmoke ? 0 : 1;
}
inline bool anyActive() {
    ++test_state::anyActiveCalls;
    return !test_state::smokeDimensions.empty() || !test_state::smokeBounds.empty();
}
inline bool active(int dimension) {
    ++test_state::activeCalls;
    if (std::find(test_state::smokeDimensions.begin(), test_state::smokeDimensions.end(), dimension) !=
        test_state::smokeDimensions.end())
        return true;
    return std::any_of(test_state::smokeBounds.begin(), test_state::smokeBounds.end(),
                       [&](auto const& bound) { return bound.dimension == dimension; });
}
inline std::vector<WakeBounds> wakeBounds() {
    ++test_state::wakeBoundsCalls;
    if (!test_state::smokeBounds.empty()) return test_state::smokeBounds;
    std::vector<WakeBounds> out;
    for (int dimension : test_state::smokeDimensions)
        out.push_back(WakeBounds{dimension, Vec3{-100.f, -100.f, -100.f}, Vec3{100.f, 100.f, 100.f}, 0.f});
    return out;
}
inline void carve(int dimension, Vec3 const& from, Vec3 const& to, std::uint64_t source,
                  std::uint64_t segment) {
    test_state::carves.push_back(CarvedCall{dimension, from, to, source, segment});
}
} // namespace bt::smoke

namespace bt::compat::tacz {
inline Probe probe() {
    ++test_state::probeCalls;
    return test_state::probe;
}
} // namespace bt::compat::tacz

namespace ll::mod {
struct Logger {
    template <class Arg>
    static void appendArg(std::string& out, Arg const& arg) {
        using T = std::decay_t<Arg>;
        if constexpr (std::is_convertible_v<T, std::string_view>) out.append(std::string_view(arg));
    }
    template <class... Args>
    static std::string format(std::string_view message, Args&&... args) {
        std::string out(message);
        (appendArg(out, args), ...);
        return out;
    }
    template <class... Args>
    void info(std::string_view message, Args&&... args) {
        test_state::infoLogs.emplace_back(format(message, std::forward<Args>(args)...));
    }
    template <class... Args>
    void debug(std::string_view message, Args&&... args) {
        test_state::debugLogs.emplace_back(format(message, std::forward<Args>(args)...));
    }
    template <class... Args>
    void warn(std::string_view message, Args&&... args) {
        test_state::warnLogs.emplace_back(format(message, std::forward<Args>(args)...));
    }
};
class NativeMod {
  public:
    static NativeMod* current() {
        static NativeMod instance;
        return &instance;
    }
    Logger& getLogger() { return logger; }

  private:
    Logger logger;
};
} // namespace ll::mod

struct TrajectoryMoveHook {
    static int hook() {
        ++test_state::hookCalls;
        return test_state::moveHookResult;
    }
    static void unhook() { ++test_state::unhookCalls; }
};
struct TrajectoryRemoveHook {
    static int hook() {
        ++test_state::hookCalls;
        return test_state::removeHookResult;
    }
    static void unhook() { ++test_state::unhookCalls; }
};
struct TrajectoryProjectileHitHook {
    static int hook() {
        ++test_state::hookCalls;
        return test_state::collisionHookResult;
    }
    static void unhook() { ++test_state::unhookCalls; }
};

#ifndef BT_TRAJECTORY_UNIT_TEST
#define BT_TRAJECTORY_UNIT_TEST
#endif
#include "../../src-runtime/Trajectory.cpp"

namespace bt::trajectory {
void startTest() {
    disable();
    test_state::reset();
    clear();
    test_state::probeCalls = 0;
    assert(enable());
    test_state::hookCalls = 0;
    test_state::unhookCalls = 0;
    test_state::probeCalls = 0;
}
void stopTest() { disable(); }
void fireMotion(Actor& actor, Vec3 destination) { observeMotion(actor, destination); }
void fireCollision(Actor& actor, Vec3 start, Vec3 end) {
    HitResult hit;
    hit.present = true;
    hit.mType = HitResultType::Tile;
    hit.mStartPos = start;
    hit.mPos = end;
    observeCollision(actor, hit);
}
void fireRemove(Actor& actor) { finishActor(actor); }
} // namespace bt::trajectory

namespace bt::trajectory {
void testNoSmokeFastPathAndProbe() {
    startTest();
    Level level;
    level.addPlayer(1, 0);
    auto& arrow = level.addActor(2, {0.f, 0.f, 0.f}, "minecraft:arrow", 0);
    // Cold-cache discovery cannot depend on the default scope's active flag.
    test_state::smokeDimensions = {0};
    assert(smokeBoundsSnapshotFor(0) && test_state::activeCalls == 0);
    runtime.frozenScopes.emplace(2, FrozenScope{73, runtime.lastTick});
    clearTrackingLocked();
    assert(ensureFrozenScopeLocked(arrow, 2) == 73);
    runtime.lastTick += SegmentTracker::maxAge + 1;
    pruneFrozenLocked();
    assert(!runtime.frozenScopes.contains(2));
    runtime.lastTick = 0;
    runtime.smokeBounds.reset();
    test_state::smokeDimensions.clear();

    int anyBefore = test_state::anyActiveCalls;
    int sizeBefore = test_state::sizeCalls;
    int activeBefore = test_state::activeCalls;
    int wakeBoundsBefore = test_state::wakeBoundsCalls;
    fireMotion(arrow, {1.f, 0.f, 0.f});
    assert(test_state::anyActiveCalls == anyBefore + 1);
    assert(test_state::sizeCalls == sizeBefore);
    assert(test_state::activeCalls == activeBefore);

    tick(level, 0);
    tick(level, 1);
    assert(level.forEachPlayerCalls == 0);
    assert(level.actorListCalls == 0);
    assert(test_state::wakeBoundsCalls == wakeBoundsBefore);
    assert(tracked() == 0);
    assert(capabilities().enabled && capabilities().taczBeta3);

    int probesBefore = test_state::probeCalls;
    tick(level, 200);
    assert(level.forEachPlayerCalls == 0);
    assert(level.actorListCalls == 0);
    assert(test_state::probeCalls > probesBefore);
    assert(capabilities().taczBeta3);

    clear();
    assert(tracked() == 0 && !capabilities().taczBeta3);
    tick(level, 400);
    assert(level.forEachPlayerCalls == 0);
    assert(capabilities().taczBeta3);
    stopTest();
}

void testPreExistingProjectileBeforeSmoke() {
    startTest();
    Level level;
    level.addPlayer(1, 0);
    auto& arrow = level.addActor(7, {5.f, 0.f, 0.f}, "minecraft:arrow", 0);
    test_state::smokeDimensions.clear();

    // The arrow is already moving before smoke exists. No scan or player walk
    // may happen on these ticks, and no hidden pre-smoke segment may appear.
    tick(level, 10);
    tick(level, 12);
    assert(level.forEachPlayerCalls == 0);
    assert(level.actorListCalls == 0);
    assert(tracked() == 0);
    assert(test_state::carves.empty());

    test_state::smokeDimensions = {0};
    tick(level, 20);
    assert(level.forEachPlayerCalls == 0);
    assert(level.actorListCalls == 0);
    assert(level.dimension->region.getEntitiesCalls == 1);
    assert(test_state::wakeBoundsCalls > 0);
    assert(tracked() == 1);
    assert(test_state::carves.empty());

    arrow.position = {6.f, 0.f, 0.f};
    tick(level, 22);
    assert(tracked() == 1);
    assert(test_state::carves.size() == 1);
    auto const& first = test_state::carves.front();
    assert(first.dimension == 0 && first.source == 7 && first.segment == 1);
    assert(first.from.x == 5.f && first.to.x == 6.f);
    assert(level.forEachPlayerCalls == 0);
    assert(level.actorListCalls == 0);
    assert(level.dimension->region.getEntitiesCalls == 2);

    // Smoke ending returns to the no-traversal fast path and drops stale state.
    test_state::smokeDimensions.clear();
    tick(level, 24);
    assert(tracked() == 0);
    assert(level.forEachPlayerCalls == 0);
    assert(level.actorListCalls == 0);
    stopTest();
}

void testSameTickDuplicateCarvesOnce() {
    startTest();
    Level level;
    level.addPlayer(1, 0);
    auto& arrow = level.addActor(9, {2.f, 0.f, 0.f}, "minecraft:arrow", 0);
    test_state::smokeDimensions = {0};

    tick(level, 10);
    assert(tracked() == 1 && test_state::carves.empty());
    tick(level, 12);
    assert(test_state::carves.empty());

    arrow.position = {2.f, 0.f, 0.f};
    fireMotion(arrow, {3.f, 0.f, 0.f});
    assert(test_state::carves.size() == 1);
    auto const& first = test_state::carves.back();
    assert(first.segment == 1 && first.from.x == 2.f && first.to.x == 3.f);

    // moveTo, onHit and a second moveTo on the same tick all describe the
    // same sweep. The real runtime must not call smoke::carve three times.
    arrow.position = {3.f, 0.f, 0.f};
    fireCollision(arrow, {2.f, 0.f, 0.f}, {3.f, 0.f, 0.f});
    arrow.position = {2.f, 0.f, 0.f};
    fireMotion(arrow, {3.f, 0.f, 0.f});
    assert(test_state::carves.size() == 1);

    arrow.position = {3.f, 0.f, 0.f};
    tick(level, 14);
    arrow.position = {3.f, 0.f, 0.f};
    fireMotion(arrow, {4.f, 0.f, 0.f});
    assert(test_state::carves.size() == 2);
    assert(test_state::carves.back().segment == 2);
    assert(test_state::carves.back().from.x == 3.f && test_state::carves.back().to.x == 4.f);

    arrow.position = {4.f, 0.f, 0.f};
    fireRemove(arrow);
    assert(tracked() == 0);
    stopTest();
}

void testLifecycle() {
    startTest();
    Level level;
    level.addActor(11, {1.f, 0.f, 0.f}, "minecraft:arrow", 0);
    auto caps = capabilities();
    assert(caps.enabled && caps.motionHook && caps.removeHook && caps.collisionHook);
    assert(caps.taczBeta3 && test_state::hookCalls == 0);
    assert(!test_state::infoLogs.empty() &&
           test_state::infoLogs.back().find("entity bullets enabled") != std::string::npos);

    test_state::smokeDimensions = {0};
    tick(level, 20);
    assert(tracked() == 1);
    disable();
    assert(!capabilities().enabled && tracked() == 0);
    assert(test_state::unhookCalls == 3);

    int probesBefore = test_state::probeCalls;
    assert(enable());
    assert(test_state::probeCalls == probesBefore + 1);
    assert(capabilities().taczBeta3);
    stopTest();
}

void testFollowOnlyCustomDimensionSmoke() {
    startTest();
    Level level;
    auto& arrow = level.addActor(77, {5.f, 0.f, 0.f}, "minecraft:arrow", 7);
    test_state::smokeDimensions = {7};
    test_state::smokeBounds = {bt::smoke::WakeBounds{7, Vec3{0.f, 0.f, 0.f}, Vec3{10.f, 2.f, 2.f}, 0.f}};
    test_state::followOnlySmoke = true;

    // Pure polling without any player or prior custom-dimension observation.
    tick(level, 20);
    assert(test_state::anyActiveCalls > 0);
    assert(test_state::sizeCalls == 0);
    assert(test_state::wakeBoundsCalls > 0);
    assert(level.forEachPlayerCalls == 0);
    assert(level.actorListCalls == 0);
    assert(level.dimensionFor(7)->region.getEntitiesCalls == 1);
    assert(tracked() == 1);
    assert(test_state::carves.empty());

    arrow.position = {6.f, 0.f, 0.f};
    tick(level, 22);
    assert(test_state::carves.size() == 1);
    auto const& carved = test_state::carves.back();
    assert(carved.dimension == 7 && carved.from.x == 5.f && carved.to.x == 6.f);
    assert(level.forEachPlayerCalls == 0);
    assert(level.actorListCalls == 0);
    assert(level.dimensionFor(7)->region.getEntitiesCalls == 2);
    stopTest();
}

void testLocalQueryLongSweepAndClipFilter() {
    startTest();
    Level level;
    auto& arrow = level.addActor(201, {60.f, 1.f, 1.f}, "minecraft:arrow", 7);
    level.addActor(202, {200.f, 1.f, 1.f}, "minecraft:arrow", 7);
    test_state::smokeDimensions = {7};
    test_state::smokeBounds = {bt::smoke::WakeBounds{7, Vec3{0.f, 0.f, 0.f}, Vec3{2.f, 2.f, 2.f}, 0.f}};

    tick(level, 10);
    assert(level.forEachPlayerCalls == 0 && level.actorListCalls == 0);
    assert(level.dimensionFor(7)->region.getEntitiesCalls == 1);
    assert(tracked() == 1);
    assert(capabilities().scannedEntities == 1);
    assert(level.dimensionFor(7)->region.clipCalls == 0 && test_state::carves.empty());

    // A segment outside every active bound still advances the tracker, but
    // must not pay for block clipping or smoke carving.
    arrow.position = {61.f, 1.f, 1.f};
    tick(level, 12);
    assert(tracked() == 1);
    assert(level.dimensionFor(7)->region.clipCalls == 0 && test_state::carves.empty());

    // A 60-block sweep is still within SegmentTracker::maxSegment and must be
    // found by the local query margin and carved after intersecting the bound.
    arrow.position = {1.f, 1.f, 1.f};
    tick(level, 14);
    assert(test_state::carves.size() == 1);
    assert(level.dimensionFor(7)->region.clipCalls == 1);
    auto const& carved = test_state::carves.back();
    assert(carved.dimension == 7 && carved.source == 201 && carved.segment == 2);
    assert(carved.from.x == 61.f && carved.to.x == 1.f);

    // The hook path applies the same bound filter before clipping.
    auto& hookArrow = level.addActor(203, {60.f, 1.f, 1.f}, "minecraft:arrow", 7);
    tick(level, 16);
    fireMotion(hookArrow, {61.f, 1.f, 1.f});
    assert(test_state::carves.size() == 1 && level.dimensionFor(7)->region.clipCalls == 1);
    hookArrow.position = {61.f, 1.f, 1.f};
    fireMotion(hookArrow, {1.f, 1.f, 1.f});
    assert(test_state::carves.size() == 2 && level.dimensionFor(7)->region.clipCalls == 2);
    stopTest();
}

void testCandidateDedupeAndCap() {
    {
        startTest();
        Level level;
        test_state::smokeDimensions = {0};
        test_state::smokeBounds = {
            bt::smoke::WakeBounds{0, Vec3{0.f, 0.f, 0.f}, Vec3{10.f, 10.f, 10.f}, 0.f},
            bt::smoke::WakeBounds{0, Vec3{5.f, 0.f, 0.f}, Vec3{15.f, 10.f, 10.f}, 0.f}};
        level.addActor(301, {7.f, 1.f, 1.f}, "minecraft:arrow", 0);
        tick(level, 10);
        auto caps = capabilities();
        assert(level.dimension->region.getEntitiesCalls == 2);
        assert(caps.scanPasses == 1 && caps.scannedEntities == 1 && tracked() == 1);
        stopTest();
    }
    {
        startTest();
        Level level;
        test_state::smokeDimensions = {0};
        test_state::smokeBounds = {bt::smoke::WakeBounds{0, Vec3{0.f, 0.f, 0.f}, Vec3{10.f, 10.f, 10.f}, 0.f}};
        for (int i = 0; i < 9000; ++i) level.addActor(10000 + i, {1.f, 1.f, 1.f}, "minecraft:arrow", 0);
        for (int pass = 0; pass < 5; ++pass) tick(level, 10 + pass * 2);
        auto caps = capabilities();
        assert(caps.scanPasses == 5 && caps.scannedEntities == 10240);
        assert(level.actorListCalls == 0 && level.forEachPlayerCalls == 0);
        stopTest();
    }
}

void testClipAndScanBudget() {
    {
        startTest();
        Level level;
        level.addPlayer(1, 0);
        auto& arrow = level.addActor(91, {0.f, 0.f, 0.f}, "minecraft:arrow", 0);
        test_state::smokeDimensions = {0};
        tick(level, 10);
        assert(tracked() == 1 && test_state::carves.empty());

        HitResult hit;
        hit.present = true;
        hit.mType = HitResultType::Tile;
        hit.mPos = {1.5f, 0.f, 0.f};
        level.dimension->region.clipResult = hit;
        arrow.position = {0.f, 0.f, 0.f};
        fireMotion(arrow, {3.f, 0.f, 0.f});
        assert(level.dimension->region.clipCalls == 1);
        assert(test_state::carves.size() == 1);
        assert(test_state::carves.back().from.x == 0.f && test_state::carves.back().to.x == 1.5f);
        stopTest();
    }
    {
        startTest();
        Level level;
        level.addPlayer(1, 0);
        for (int i = 0; i < 10000; ++i) level.addActor(1000 + i, {0.f, 0.f, 0.f}, "minecraft:arrow", 0);
        test_state::smokeDimensions = {0};
        tick(level, 10);
        auto caps = capabilities();
        assert(caps.scanIntervalTicks == 2 && caps.scanPasses == 1 && caps.scannedEntities == 2048);
        tick(level, 12);
        caps = capabilities();
        assert(caps.scanPasses == 2 && caps.scannedEntities == 4096);
        assert(level.actorListCalls == 0 && level.dimension->region.getEntitiesCalls == 2);
        stopTest();
    }
}

void testHookFailureDiagnostics() {
    startTest();
    disable();
    test_state::reset();
    test_state::moveHookResult = 1;
    clear();
    assert(enable());
    auto caps = capabilities();
    assert(!caps.motionHook && caps.removeHook && caps.collisionHook);
    assert(caps.reason.find("partial projectile lifecycle hooks") != std::string::npos);
    assert(!test_state::warnLogs.empty() &&
           test_state::warnLogs.back().find("partial projectile lifecycle hooks") != std::string::npos);
    disable();

    test_state::reset();
    test_state::moveHookResult = 1;
    test_state::removeHookResult = 1;
    test_state::collisionHookResult = 1;
    clear();
    assert(enable());
    caps = capabilities();
    assert(!caps.motionHook && !caps.removeHook && !caps.collisionHook);
    assert(caps.reason.find("poll-only fallback") != std::string::npos);
    assert(!test_state::warnLogs.empty() &&
           test_state::warnLogs.back().find("poll-only fallback") != std::string::npos);
    disable();
    stopTest();
}
} // namespace bt::trajectory

int main() {
    bt::trajectory::testNoSmokeFastPathAndProbe();
    bt::trajectory::testPreExistingProjectileBeforeSmoke();
    bt::trajectory::testSameTickDuplicateCarvesOnce();
    bt::trajectory::testLifecycle();
    bt::trajectory::testFollowOnlyCustomDimensionSmoke();
    bt::trajectory::testLocalQueryLongSweepAndClipFilter();
    bt::trajectory::testCandidateDedupeAndCap();
    bt::trajectory::testClipAndScanBudget();
    bt::trajectory::testHookFailureDiagnostics();
    std::puts("PASS: trajectory fast path, custom poll-only smoke, local query bounds, candidate cap, long sweep, "
              "rebaseline, clip budget, diagnostics and lifecycle");
    return 0;
}
