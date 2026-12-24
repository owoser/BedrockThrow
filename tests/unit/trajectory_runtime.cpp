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
#include <utility>
#include <vector>

struct Vec3 {
    float x = 0.f, y = 0.f, z = 0.f;
    constexpr Vec3() = default;
    constexpr Vec3(float xValue, float yValue, float zValue) : x(xValue), y(yValue), z(zValue) {}
};

struct Vec2 {};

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
    bool isAir() const { return air; }
    BlockMaterial getMaterial() const { return {}; }
};

class ILevel {};
class Actor;
class Player;

class BlockSource {
  public:
    std::vector<Actor*> entities;
    using Predicate = bool (*)(BlockSource const&, Block const&, bool);
    HitResult clip(Vec3 const&, Vec3 const&, bool, ShapeType, int, bool, bool, void*, Predicate, bool) const {
        return {};
    }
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

class Level : public ILevel {
  public:
    bool clientSide = false;
    std::vector<std::unique_ptr<Player>> players;
    std::vector<std::unique_ptr<Actor>> actors;
    std::shared_ptr<Dimension> dimension = std::make_shared<Dimension>();
    int forEachPlayerCalls = 0;
    int actorListCalls = 0;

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
    std::weak_ptr<Dimension> getDimension(DimensionType) const { return dimension; }
    Actor& addActor(std::uint64_t id, Vec3 position, std::string type, int dim = 0) {
        auto actor = std::make_unique<Actor>();
        actor->uniqueId = ActorUniqueID{static_cast<std::int64_t>(id)};
        actor->mLevel = this;
        actor->position = position;
        actor->typeName = std::move(type);
        actor->dimension = dim;
        auto* raw = actor.get();
        actors.push_back(std::move(actor));
        return *raw;
    }
    Player& addPlayer(std::uint64_t id, int dim = 0) {
        auto player = std::make_unique<Player>();
        player->uniqueId = ActorUniqueID{static_cast<std::int64_t>(id)};
        player->mLevel = this;
        player->dimension = dim;
        auto* raw = player.get();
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
inline std::vector<CarvedCall> carves;
inline int sizeCalls = 0;
inline int activeCalls = 0;
inline int probeCalls = 0;
inline int hookCalls = 0;
inline int unhookCalls = 0;
inline int moveHookResult = 0;
inline int removeHookResult = 0;
inline int collisionHookResult = 0;
inline bt::compat::tacz::Probe probe{};

inline void reset() {
    smokeDimensions.clear();
    carves.clear();
    sizeCalls = 0;
    activeCalls = 0;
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
    return test_state::smokeDimensions.empty() ? 0 : 1;
}
inline bool active(int dimension) {
    ++test_state::activeCalls;
    return std::find(test_state::smokeDimensions.begin(), test_state::smokeDimensions.end(), dimension) !=
           test_state::smokeDimensions.end();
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
    template <class... Args>
    void info(std::string_view, Args&&...) {}
    template <class... Args>
    void debug(std::string_view, Args&&...) {}
    template <class... Args>
    void warn(std::string_view, Args&&...) {}
};
class NativeMod {
  public:
    static NativeMod* current() { return nullptr; }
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
    test_state::smokeDimensions.clear();

    tick(level, 0);
    tick(level, 1);
    assert(level.forEachPlayerCalls == 0);
    assert(level.actorListCalls == 0);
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
    assert(level.forEachPlayerCalls == 1);
    assert(level.actorListCalls == 1);
    assert(tracked() == 1);
    assert(test_state::carves.empty());

    arrow.position = {6.f, 0.f, 0.f};
    tick(level, 22);
    assert(tracked() == 1);
    assert(test_state::carves.size() == 1);
    auto const& first = test_state::carves.front();
    assert(first.dimension == 0 && first.source == 7 && first.segment == 1);
    assert(first.from.x == 5.f && first.to.x == 6.f);
    assert(level.forEachPlayerCalls == 2);
    assert(level.actorListCalls == 2);

    // Smoke ending returns to the no-traversal fast path and drops stale state.
    test_state::smokeDimensions.clear();
    tick(level, 24);
    assert(tracked() == 0);
    assert(level.forEachPlayerCalls == 2);
    assert(level.actorListCalls == 2);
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
} // namespace bt::trajectory

int main() {
    bt::trajectory::testNoSmokeFastPathAndProbe();
    bt::trajectory::testPreExistingProjectileBeforeSmoke();
    bt::trajectory::testSameTickDuplicateCarvesOnce();
    bt::trajectory::testLifecycle();
    std::puts("PASS: trajectory no-smoke fast path, single player walk, pre-existing flight, same-tick dedup and lifecycle");
    return 0;
}
