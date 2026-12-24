// SPDX-License-Identifier: MIT
// Drives the real src-runtime/SmokeWake.cpp with minimal engine stubs.
#include "../../src-runtime/SmokeWake.h"
#include <algorithm>
#include <atomic>
#include <cassert>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <memory>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

struct ActorUniqueID {
    std::int64_t rawID = 0;
    bool operator==(ActorUniqueID const&) const = default;
    static ActorUniqueID const& INVALID_ID() {
        static ActorUniqueID value{-1};
        return value;
    }
};

struct DimensionType {
    int value = 0;
    explicit DimensionType(int input) : value(input) {}
};

enum class ActorType : int { TypeMask = 255 };
struct ActorCategory {
    enum Type : unsigned { Mob = 1u };
};

struct AABB {
    Vec3 min{};
    Vec3 max{};
    AABB() = default;
    AABB(Vec3 lo, Vec3 hi) : min(lo), max(hi) {}
};

class Actor {
  public:
    ActorUniqueID uniqueId{};
    int dimension = 0;
    bool alive = true;
    bool spectator = false;
    bool playerKind = false;
    bool mobCategory = false;
    AABB box{};
    Vec3 delta{};

    bool isAlive() const { return alive; }
    bool isSpectator() const { return spectator; }
    bool isPlayer() const { return playerKind; }
    bool hasCategory(ActorCategory::Type category) const {
        return category == ActorCategory::Mob && mobCategory;
    }
    int getDimensionId() const { return dimension; }
    AABB getAABB() const { return box; }
    Vec3 getPosDelta() const { return delta; }
    ActorUniqueID getOrCreateUniqueID() const { return uniqueId; }
};

using Player = Actor;

class BlockSource {
  public:
    std::vector<Actor*> entities;
    mutable int queryCalls = 0;
    std::vector<Actor*> getEntities(AABB const& query, float, ActorType, bool) const {
        ++queryCalls;
        std::vector<Actor*> out;
        for (auto* actor : entities) {
            if (!actor) continue;
            if (actor->box.max.x < query.min.x || actor->box.min.x > query.max.x) continue;
            if (actor->box.max.y < query.min.y || actor->box.min.y > query.max.y) continue;
            if (actor->box.max.z < query.min.z || actor->box.min.z > query.max.z) continue;
            out.push_back(actor);
        }
        return out;
    }
};

class Dimension {
  public:
    BlockSource region;
    BlockSource& getBlockSourceFromMainChunkSource() { return region; }
};

class Level {
  public:
    std::unordered_map<int, std::shared_ptr<Dimension>> dimensions;
    std::vector<Actor*> players;
    int getDimensionCalls = 0;
    int forEachPlayerCalls = 0;

    std::shared_ptr<Dimension> dimension(int id) {
        auto& value = dimensions[id];
        if (!value) value = std::make_shared<Dimension>();
        return value;
    }
    std::weak_ptr<Dimension> getDimension(DimensionType id) {
        ++getDimensionCalls;
        auto it = dimensions.find(id.value);
        if (it == dimensions.end()) return {};
        return it->second;
    }
    template <class Fn>
    void forEachPlayer(Fn&& callback) {
        ++forEachPlayerCalls;
        for (auto* player : players) {
            if (!callback(*player)) break;
        }
    }
};

struct DisturbCall {
    int dimension = 0;
    Vec3 previous{};
    Vec3 current{};
    Vec3 half{};
    bool player = false;
};

namespace test_state {
inline bool active = false;
inline std::vector<bt::smoke::WakeBounds> bounds;
inline std::vector<DisturbCall> calls;
inline int anyActiveCalls = 0;
inline int wakeBoundsCalls = 0;

inline void reset() {
    active = false;
    bounds.clear();
    calls.clear();
    anyActiveCalls = 0;
    wakeBoundsCalls = 0;
}
} // namespace test_state

namespace bt::smoke {
inline bool anyActive() {
    ++test_state::anyActiveCalls;
    return test_state::active;
}
inline std::vector<WakeBounds> wakeBounds() {
    ++test_state::wakeBoundsCalls;
    return test_state::bounds;
}
inline void disturb(int dim, Vec3 const& previousCenter, Vec3 const& currentCenter, Vec3 const& halfSize,
                    bool player) {
    test_state::calls.push_back(DisturbCall{dim, previousCenter, currentCenter, halfSize, player});
}
} // namespace bt::smoke

#ifndef BT_SMOKE_WAKE_UNIT_TEST
#define BT_SMOKE_WAKE_UNIT_TEST
#endif
#include "../../src-runtime/SmokeWake.cpp"

namespace bt::smoke::wake {
Vec3 halfOf(Actor const& actor) {
    return Vec3{(actor.box.max.x - actor.box.min.x) * .5f, (actor.box.max.y - actor.box.min.y) * .5f,
                (actor.box.max.z - actor.box.min.z) * .5f};
}
void setCenter(Actor& actor, Vec3 center) {
    Vec3 half = halfOf(actor);
    actor.box = AABB{Vec3{center.x - half.x, center.y - half.y, center.z - half.z},
                     Vec3{center.x + half.x, center.y + half.y, center.z + half.z}};
}
void setDelta(Actor& actor, Vec3 delta) { actor.delta = delta; }

class World {
  public:
    Level level;
    std::vector<std::unique_ptr<Actor>> actors;

    Dimension& dimension(int id) { return *level.dimension(id); }
    Actor& addActor(std::uint64_t id, int dim, bool player, bool mob, Vec3 center, Vec3 half) {
        auto actor = std::make_unique<Actor>();
        actor->uniqueId = ActorUniqueID{static_cast<std::int64_t>(id)};
        actor->dimension = dim;
        actor->playerKind = player;
        actor->mobCategory = mob;
        actor->box = AABB{Vec3{center.x - half.x, center.y - half.y, center.z - half.z},
                          Vec3{center.x + half.x, center.y + half.y, center.z + half.z}};
        auto* raw = actor.get();
        actors.push_back(std::move(actor));
        dimension(dim);
        if (player) level.players.push_back(raw);
        else dimension(dim).region.entities.push_back(raw);
        return *raw;
    }
    void setDimension(Actor& actor, int from, int to) {
        auto& oldList = dimension(from).region.entities;
        oldList.erase(std::remove(oldList.begin(), oldList.end(), &actor), oldList.end());
        dimension(to);
        if (!actor.playerKind) dimension(to).region.entities.push_back(&actor);
        actor.dimension = to;
    }
};

WakeBounds bound(int dim, Vec3 lo, Vec3 hi, float walkRadius = 0.f) {
    WakeBounds result{};
    result.dimension = dim;
    result.min = lo;
    result.max = hi;
    result.walkRadius = walkRadius;
    return result;
}
void resetAll() {
    wake::clear();
    test_state::reset();
}
bool near(float a, float b) { return std::abs(a - b) <= 1e-4f; }

void testNoSmokeAndEmptyBoundsShortCircuit() {
    resetAll();
    World world;
    auto& player = world.addActor(1, 0, true, false, {1.f, 1.f, 1.f}, {.3f, .9f, .3f});
    setCenter(player, {2.f, 1.f, 1.f});
    setDelta(player, {1.f, 0.f, 0.f});
    test_state::bounds = {bound(0, {0.f, 0.f, 0.f}, {5.f, 5.f, 5.f})};
    test_state::active = false;

    tick(world.level, 1);
    assert(test_state::anyActiveCalls == 1);
    assert(test_state::wakeBoundsCalls == 0);
    assert(world.dimension(0).region.queryCalls == 0);
    assert(world.level.forEachPlayerCalls == 0);
    assert(test_state::calls.empty());

    resetAll();
    test_state::active = true;
    tick(world.level, 2);
    assert(test_state::anyActiveCalls == 1);
    assert(test_state::wakeBoundsCalls == 1);
    assert(world.dimension(0).region.queryCalls == 0);
    assert(world.level.forEachPlayerCalls == 0);
    assert(test_state::calls.empty());
}

void testStationaryStartRunJumpAndNearbyQuery() {
    resetAll();
    test_state::active = true;
    test_state::bounds = {bound(0, {0.f, 0.f, 0.f}, {5.f, 5.f, 5.f})};
    World world;
    auto& player = world.addActor(1, 0, true, false, {1.f, 1.f, 1.f}, {.3f, .9f, .3f});

    tick(world.level, 10);
    tick(world.level, 11);
    assert(test_state::calls.empty()); // baseline then stationary: no repeat

    setCenter(player, {2.f, 1.f, 1.f});
    tick(world.level, 12);
    assert(test_state::calls.size() == 1);
    auto const& run = test_state::calls.front();
    assert(run.dimension == 0 && run.player);
    assert(near(run.previous.x, 1.f) && near(run.current.x, 2.f));
    assert(near(run.half.x, .3f) && near(run.half.y, .9f) && near(run.half.z, .3f));

    setCenter(player, {2.5f, 2.f, 1.f});
    tick(world.level, 13);
    assert(test_state::calls.size() == 2);
    auto const& jump = test_state::calls.back();
    assert(near(jump.previous.x, 2.f) && near(jump.previous.y, 1.f));
    assert(near(jump.current.x, 2.5f) && near(jump.current.y, 2.f));

    tick(world.level, 14);
    assert(test_state::calls.size() == 2); // jump endpoint stationary again

    // First observation with the engine's real posDelta captures a start frame.
    auto& starter = world.addActor(2, 0, true, false, {3.f, 1.f, 1.f}, {.3f, .9f, .3f});
    setDelta(starter, {.5f, 0.f, 0.f});
    tick(world.level, 15);
    assert(test_state::calls.size() == 3);
    auto const& start = test_state::calls.back();
    assert(near(start.previous.x, 2.5f) && near(start.current.x, 3.f));

    // Local query margin reaches this actor, but its sweep does not overlap smoke.
    auto& outside = world.addActor(3, 0, true, false, {8.f, 1.f, 1.f}, {.3f, .9f, .3f});
    setDelta(outside, {.5f, 0.f, 0.f});
    tick(world.level, 16);
    assert(test_state::calls.size() == 3);
}

void testLivingMobDeathAndNonMobFiltering() {
    resetAll();
    test_state::active = true;
    test_state::bounds = {bound(0, {0.f, 0.f, 0.f}, {6.f, 5.f, 5.f})};
    World world;
    auto& mob = world.addActor(10, 0, false, true, {1.f, 1.f, 1.f}, {.4f, .8f, .4f});

    tick(world.level, 20);
    setCenter(mob, {2.f, 1.f, 1.f});
    tick(world.level, 21);
    assert(test_state::calls.size() == 1);
    assert(!test_state::calls.back().player);
    assert(near(test_state::calls.back().half.x, .4f) && near(test_state::calls.back().half.y, .8f));

    mob.alive = false;
    tick(world.level, 22);
    assert(test_state::calls.size() == 1);
    mob.alive = true;
    setDelta(mob, {0.f, 0.f, 0.f});
    tick(world.level, 23);
    assert(test_state::calls.size() == 1); // revival is a new baseline
    setCenter(mob, {3.f, 1.f, 1.f});
    tick(world.level, 24);
    assert(test_state::calls.size() == 2);

    auto& nonMob = world.addActor(11, 0, false, false, {2.f, 1.f, 1.f}, {.4f, .8f, .4f});
    setDelta(nonMob, {.5f, 0.f, 0.f});
    auto& spectator = world.addActor(12, 0, true, false, {2.f, 1.f, 1.f}, {.3f, .9f, .3f});
    spectator.spectator = true;
    setDelta(spectator, {.5f, 0.f, 0.f});
    tick(world.level, 25);
    assert(test_state::calls.size() == 2);
}

void testPlayersUseLevelBranchAndMobsUseRegionBranch() {
    resetAll();
    test_state::active = true;
    test_state::bounds = {bound(0, {0.f, 0.f, 0.f}, {4.f, 5.f, 4.f}, .75f)};
    World world;
    auto& player = world.addActor(60, 0, true, false, {1.f, 1.f, 1.f}, {.3f, .9f, .3f});
    auto& mob = world.addActor(61, 0, false, true, {1.f, 1.f, 2.f}, {.4f, .8f, .4f});

    // Match the runtime split: players live in Level, not in chunk entity lists.
    assert(world.dimension(0).region.entities.size() == 1);
    assert(world.level.players.size() == 1);
    tick(world.level, 70);
    setCenter(player, {2.f, 1.f, 1.f});
    setCenter(mob, {2.f, 1.f, 2.f});
    tick(world.level, 71);

    assert(world.level.forEachPlayerCalls == 2); // once per tick, not per bound
    assert(world.dimension(0).region.queryCalls == 2);
    assert(test_state::calls.size() == 2);
    bool sawPlayer = false, sawMob = false;
    for (auto const& call : test_state::calls) {
        if (call.player) {
            sawPlayer = true;
            assert(call.dimension == 0);
            assert(near(call.previous.x, 1.f) && near(call.current.x, 2.f));
        } else {
            sawMob = true;
            assert(call.dimension == 0);
            assert(near(call.previous.x, 1.f) && near(call.current.x, 2.f));
            assert(near(call.previous.z, 2.f) && near(call.current.z, 2.f));
        }
    }
    assert(sawPlayer && sawMob);

    // A player returned by both paths is still one candidate and one disturb.
    resetAll();
    test_state::active = true;
    test_state::bounds = {bound(0, {0.f, 0.f, 0.f}, {4.f, 5.f, 4.f}, .75f)};
    World duplicated;
    auto& both = duplicated.addActor(62, 0, true, false, {1.f, 1.f, 1.f}, {.3f, .9f, .3f});
    duplicated.dimension(0).region.entities.push_back(&both);
    tick(duplicated.level, 72);
    setCenter(both, {2.f, 1.f, 1.f});
    tick(duplicated.level, 73);
    assert(test_state::calls.size() == 1);
    assert(test_state::calls.front().player);
}

void testPlayersOutsideQueryAreNotTracked() {
    resetAll();
    test_state::active = true;
    test_state::bounds = {bound(0, {0.f, 0.f, 0.f}, {2.f, 5.f, 2.f}, .75f)};
    World world;
    auto& far = world.addActor(63, 0, true, false, {50.f, 1.f, 1.f}, {.3f, .9f, .3f});
    tick(world.level, 74);
    setCenter(far, {51.f, 1.f, 1.f});
    tick(world.level, 75);
    assert(world.level.forEachPlayerCalls == 2);
    assert(test_state::calls.empty());
    assert(tracked.empty());
}

void testSpectatorAndCrossDimensionPlayersAreIgnored() {
    resetAll();
    test_state::active = true;
    test_state::bounds = {bound(0, {0.f, 0.f, 0.f}, {4.f, 5.f, 4.f}, .75f)};
    World world;
    auto& spectator = world.addActor(64, 0, true, false, {1.f, 1.f, 1.f}, {.3f, .9f, .3f});
    spectator.spectator = true;
    auto& otherDimension = world.addActor(65, 1, true, false, {1.f, 1.f, 1.f}, {.3f, .9f, .3f});
    auto& active = world.addActor(66, 0, true, false, {1.f, 1.f, 1.f}, {.3f, .9f, .3f});

    tick(world.level, 80);
    setCenter(spectator, {2.f, 1.f, 1.f});
    setCenter(otherDimension, {2.f, 1.f, 1.f});
    setCenter(active, {2.f, 1.f, 1.f});
    tick(world.level, 81);

    assert(test_state::calls.size() == 1);
    assert(test_state::calls.front().player);
    assert(test_state::calls.front().dimension == 0);
    assert(world.level.forEachPlayerCalls == 2);
}

void testPlayerContactAcrossTicksAndContinuousSweep() {
    resetAll();
    test_state::active = true;
    test_state::bounds = {bound(0, {0.f, 0.f, 0.f}, {4.f, 5.f, 4.f}, .75f)};
    World world;
    auto& player = world.addActor(67, 0, true, false, {6.f, 1.f, 1.f}, {.3f, .9f, .3f});

    tick(world.level, 90);
    setCenter(player, {5.f, 1.f, 1.f});
    tick(world.level, 91);
    assert(test_state::calls.empty()); // inside the query margin, outside the wake radius

    setCenter(player, {4.2f, 1.f, 1.f});
    tick(world.level, 92);
    assert(test_state::calls.size() == 1);
    assert(near(test_state::calls.back().previous.x, 5.f));
    assert(near(test_state::calls.back().current.x, 4.2f));

    tick(world.level, 93);
    assert(test_state::calls.size() == 1); // stationary contact does not resend

    setCenter(player, {3.5f, 1.f, 1.f});
    tick(world.level, 94);
    assert(test_state::calls.size() == 2);
    assert(near(test_state::calls.back().previous.x, 4.2f));
    assert(near(test_state::calls.back().current.x, 3.5f));
    assert(world.level.forEachPlayerCalls == 5);
}

void testTeleportDimensionAndDuplicateTick() {
    resetAll();
    test_state::active = true;
    test_state::bounds = {bound(0, {0.f, 0.f, 0.f}, {100.f, 5.f, 5.f}),
                          bound(7, {0.f, 0.f, 0.f}, {100.f, 5.f, 5.f})};
    World world;
    auto& player = world.addActor(20, 0, true, false, {1.f, 1.f, 1.f}, {.3f, .9f, .3f});
    tick(world.level, 30);
    setCenter(player, {2.f, 1.f, 1.f});
    tick(world.level, 31);
    assert(test_state::calls.size() == 1);

    setCenter(player, {50.f, 1.f, 1.f});
    setDelta(player, {48.f, 0.f, 0.f});
    tick(world.level, 32);
    assert(test_state::calls.size() == 1); // teleport: no cross-map sweep
    setCenter(player, {50.5f, 1.f, 1.f});
    setDelta(player, {0.f, 0.f, 0.f});
    tick(world.level, 33);
    assert(test_state::calls.size() == 2);
    assert(near(test_state::calls.back().previous.x, 50.f));
    assert(near(test_state::calls.back().current.x, 50.5f));

    tick(world.level, 33);
    assert(test_state::calls.size() == 2); // duplicate tick never repeats

    world.setDimension(player, 0, 7);
    setCenter(player, {51.f, 1.f, 1.f});
    setDelta(player, {0.f, 0.f, 0.f});
    tick(world.level, 34);
    assert(test_state::calls.size() == 2); // dimension change is a new baseline
    setCenter(player, {51.5f, 1.f, 1.f});
    tick(world.level, 35);
    assert(test_state::calls.size() == 3);
    assert(test_state::calls.back().dimension == 7);
    assert(near(test_state::calls.back().previous.x, 51.f));
}

void testOverlapDedupBudgetAndClear() {
    resetAll();
    test_state::active = true;
    test_state::bounds = {bound(0, {0.f, 0.f, 0.f}, {5.f, 5.f, 5.f}),
                          bound(0, {2.f, 0.f, 0.f}, {6.f, 5.f, 5.f})};
    World world;
    auto& player = world.addActor(30, 0, true, false, {1.f, 1.f, 1.f}, {.3f, .9f, .3f});
    tick(world.level, 40);
    setCenter(player, {2.f, 1.f, 1.f});
    tick(world.level, 41);
    assert(test_state::calls.size() == 1);
    assert(world.dimension(0).region.queryCalls == 4); // two overlapping bounds x two ticks
    assert(world.level.forEachPlayerCalls == 2); // level player pass is once per tick

    clear();
    setCenter(player, {3.f, 1.f, 1.f});
    tick(world.level, 42);
    assert(test_state::calls.size() == 1); // clear removes baseline
    setCenter(player, {4.f, 1.f, 1.f});
    tick(world.level, 43);
    assert(test_state::calls.size() == 2);

    resetAll();
    test_state::active = true;
    test_state::bounds = {bound(0, {0.f, 0.f, 0.f}, {10.f, 5.f, 5.f})};
    World crowded;
    for (int i = 0; i < 1100; ++i) {
        auto& actor = crowded.addActor(1000 + i, 0, true, false, {5.f, 1.f, 1.f}, {.3f, .9f, .3f});
        setDelta(actor, {.5f, 0.f, 0.f});
    }
    tick(crowded.level, 50);
    assert(test_state::calls.size() == 1024);
}
void testRadiusAndLongSweepFiltering() {
    resetAll();
    test_state::active = true;
    test_state::bounds = {bound(0, {0.f, 0.f, 0.f}, {2.f, 5.f, 5.f}, .75f)};
    World world;
    auto& edge = world.addActor(40, 0, true, false, {2.5f, 1.f, 1.f}, {.2f, .6f, .2f});
    tick(world.level, 60);
    setCenter(edge, {2.5f, 1.f, 1.5f});
    tick(world.level, 61);
    assert(test_state::calls.size() == 1); // smoke radius reaches outside the raw cell bounds
    assert(near(test_state::calls.back().previous.x, 2.5f));
    assert(near(test_state::calls.back().current.z, 1.5f));

    resetAll();
    test_state::active = true;
    test_state::bounds = {bound(0, {0.f, 0.f, 0.f}, {2.f, 5.f, 5.f})};
    World fallback;
    auto& conservative = fallback.addActor(41, 0, true, false, {2.5f, 1.f, 1.f}, {.2f, .6f, .2f});
    tick(fallback.level, 62);
    setCenter(conservative, {2.5f, 1.f, 1.5f});
    tick(fallback.level, 63);
    assert(test_state::calls.size() == 1); // unknown radius uses the conservative upper bound

    resetAll();
    test_state::active = true;
    test_state::bounds = {bound(0, {0.f, 0.f, 0.f}, {2.f, 5.f, 5.f}, .75f)};
    World sweep;
    auto& runner = sweep.addActor(42, 0, true, false, {1.75f, 1.f, 1.f}, {.3f, .9f, .3f});
    tick(sweep.level, 70);
    setCenter(runner, {7.25f, 1.f, 1.f});
    tick(sweep.level, 71);
    assert(test_state::calls.size() == 1); // 5.5-block sweep is still inside the 8-block allowed move
    assert(near(test_state::calls.back().previous.x, 1.75f));
    assert(near(test_state::calls.back().current.x, 7.25f));
}

void testActorBatchRotationAndDuplicateTick() {
    resetAll();
    test_state::active = true;
    test_state::bounds = {bound(0, {0.f, 0.f, 0.f}, {10.f, 5.f, 5.f}, .75f)};
    World world;
    for (int i = 0; i < 1024; ++i)
        world.addActor(1000 + i, 0, true, false, {5.f, 1.f, 1.f}, {.3f, .9f, .3f});
    auto& mover = world.addActor(5000, 0, true, false, {5.f, 1.f, 1.f}, {.3f, .9f, .3f});

    tick(world.level, 80); // first batch is entirely stationary
    assert(test_state::calls.empty());
    tick(world.level, 81); // least-recently-visited mover establishes its baseline
    assert(test_state::calls.empty());
    setCenter(mover, {5.5f, 1.f, 1.f});
    std::uint64_t selectedTick = 82;
    for (; selectedTick < 86 && test_state::calls.empty(); ++selectedTick) tick(world.level, selectedTick);
    assert(test_state::calls.size() == 1);
    assert(near(test_state::calls.back().previous.x, 5.f));
    assert(near(test_state::calls.back().current.x, 5.5f));

    std::uint64_t const duplicateTick = selectedTick - 1;
    size_t const callsBefore = test_state::calls.size();
    setCenter(mover, {6.f, 1.f, 1.f});
    setDelta(mover, {.5f, 0.f, 0.f});
    std::uint64_t lastTick = duplicateTick;
    for (std::uint64_t now = duplicateTick + 1; now < duplicateTick + 8; ++now) {
        tick(world.level, now);
        lastTick = now;
        if (test_state::calls.size() == callsBefore + 1) break;
    }
    assert(test_state::calls.size() == callsBefore + 1);
    int const queriesAfter = world.dimension(0).region.queryCalls;
    tick(world.level, lastTick); // exact same tick must not query or disturb again
    assert(test_state::calls.size() == callsBefore + 1);
    assert(world.dimension(0).region.queryCalls == queriesAfter);
}

void testBoundsRotateAcrossDimensions() {
    resetAll();
    test_state::active = true;
    World world;
    std::vector<Actor*> actors;
    actors.reserve(33);
    for (int dimension = 0; dimension < 33; ++dimension) {
        test_state::bounds.push_back(bound(dimension, {0.f, 0.f, 0.f}, {5.f, 5.f, 5.f}, .75f));
        actors.push_back(&world.addActor(7000 + dimension, dimension, true, false, {5.f, 1.f, 1.f}, {.3f, .9f, .3f}));
    }

    tick(world.level, 100);
    int firstTickQueries = 0;
    for (int dimension = 0; dimension < 33; ++dimension)
        firstTickQueries += world.dimension(dimension).region.queryCalls;
    assert(firstTickQueries == 32); // fixed per-tick bound budget remains 32
    assert(world.dimension(0).region.queryCalls == 1);
    assert(world.dimension(32).region.queryCalls == 0); // dim 32 waits for the next rotated batch

    tick(world.level, 101);
    assert(world.dimension(32).region.queryCalls == 1);
    assert(world.dimension(31).region.queryCalls == 1); // dim 31 was covered by tick 100, not repeated here

    setCenter(*actors[32], {5.5f, 1.f, 1.f});
    tick(world.level, 102);
    assert(test_state::calls.size() == 1);
    assert(test_state::calls.front().dimension == 32);
    assert(near(test_state::calls.front().previous.x, 5.f));
    assert(near(test_state::calls.front().current.x, 5.5f));

    std::vector<int> beforeQuery;
    beforeQuery.reserve(33);
    for (int dimension = 0; dimension < 33; ++dimension)
        beforeQuery.push_back(world.dimension(dimension).region.queryCalls);
    for (std::uint64_t now = 103; now < 136; ++now) tick(world.level, now);
    for (int dimension = 0; dimension < 33; ++dimension) {
        int const delta = world.dimension(dimension).region.queryCalls - beforeQuery[size_t(dimension)];
        assert(delta >= 31); // every dimension rotates back in, none is permanently starved
    }
}

void testActorFairnessAcrossRotatingBounds() {
    resetAll();
    test_state::active = true;
    World world;
    constexpr int boundCount = 65;
    for (int dim = 0; dim < boundCount; ++dim)
        test_state::bounds.push_back(bound(dim, {0.f, 0.f, 0.f}, {5.f, 5.f, 5.f}, .75f));
    for (int i = 0; i < 1500; ++i)
        world.addActor(30000 + i, 0, true, false, {1.f, 1.f, 1.f}, {.3f, .9f, .3f});
    world.addActor(40000, 32, true, false, {1.f, 1.f, 1.f}, {.3f, .9f, .3f});

    for (int t = 0; t < 80; ++t) tick(world.level, 500 + static_cast<std::uint64_t>(t));
    assert(test_state::calls.empty());

    std::size_t selected = 0;
    for (int i = 0; i < 1500; ++i)
        if (tracked.contains(static_cast<std::uint64_t>(30000 + i))) ++selected;
    assert(selected == 1500); // changing 32-bound batches cannot starve the dense cloud's tail actors
    assert(tracked.contains(40000));
    assert(tracked.size() == 1501);
}

void testProductionMaxBoundsRetainSweep() {
    resetAll();
    test_state::active = true;
    World world;
    std::vector<Actor*> actors;
    actors.reserve(192); // global live-effect limit: at most 192 active volumes
    for (int dim = 0; dim < 192; ++dim) {
        test_state::bounds.push_back(bound(dim, {0.f, 0.f, 0.f}, {5.f, 5.f, 5.f}, .75f));
        actors.push_back(&world.addActor(50000 + dim, dim, true, false, {1.f, 1.f, 1.f}, {.3f, .9f, .3f}));
    }

    tick(world.level, 0); // first batch: dimensions 0..31
    for (std::uint64_t t = 1; t <= 6; ++t) {
        setCenter(*actors[0], {1.f + .15f * float(t), 1.f, 1.f});
        setCenter(*actors[31], {1.f + .2f * float(t), 1.f, 1.f});
        tick(world.level, t);
    }

    assert(test_state::calls.size() == 2); // both dims return after a 6-tick production gap
    bool sawFirst = false, sawTail = false;
    for (auto const& call : test_state::calls) {
        if (call.dimension == 0) {
            sawFirst = true;
            assert(near(call.previous.x, 1.f));
            assert(near(call.current.x, 1.9f));
        } else if (call.dimension == 31) {
            sawTail = true;
            assert(near(call.previous.x, 1.f));
            assert(near(call.current.x, 2.2f));
        }
    }
    assert(sawFirst && sawTail);
    assert(tracked.size() == 192);
}

} // namespace bt::smoke::wake

int main() {
    bt::smoke::wake::testNoSmokeAndEmptyBoundsShortCircuit();
    bt::smoke::wake::testStationaryStartRunJumpAndNearbyQuery();
    bt::smoke::wake::testLivingMobDeathAndNonMobFiltering();
    bt::smoke::wake::testPlayersUseLevelBranchAndMobsUseRegionBranch();
    bt::smoke::wake::testPlayersOutsideQueryAreNotTracked();
    bt::smoke::wake::testSpectatorAndCrossDimensionPlayersAreIgnored();
    bt::smoke::wake::testPlayerContactAcrossTicksAndContinuousSweep();
    bt::smoke::wake::testTeleportDimensionAndDuplicateTick();
    bt::smoke::wake::testOverlapDedupBudgetAndClear();
    bt::smoke::wake::testRadiusAndLongSweepFiltering();
    bt::smoke::wake::testActorBatchRotationAndDuplicateTick();
    bt::smoke::wake::testBoundsRotateAcrossDimensions();
    bt::smoke::wake::testActorFairnessAcrossRotatingBounds();
    bt::smoke::wake::testProductionMaxBoundsRetainSweep();
    std::puts("PASS: SmokeWake no-smoke early exit, level player branch, chunk mob query, real-box sweep, stationary dedup, movement, death, teleport, dimension, radius, query, actor/bounds rotation, production bounds, duplicate tick, budget and clear");
    return 0;
}
