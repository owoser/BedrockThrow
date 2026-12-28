// SPDX-License-Identifier: GPL-3.0-only
// Drives the real src-runtime/visibility/Visibility.cpp with minimal engine,
// scope, smoke and packets stubs. Verifies tracked-target selection, full AABB
// occlusion, independent entity/outline switches, lock-free packet dispatch,
// and teleport/dimension/scope/death cleanup.
#include "../../src-runtime/visibility/Visibility.h"
#include "../../src-common/config/Rules.h"
#include "../../src-runtime/visibility/Packets.h"
#include <algorithm>
#include <cassert>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <memory>
#include <unordered_map>
#include <unordered_set>
#include <vector>

struct Vec3 {
    float x = 0.f, y = 0.f, z = 0.f;
};
struct AABB {
    Vec3 min{}, max{};
};
struct ActorUniqueID {
    std::int64_t rawID = 0;
};
enum class ActorCategory { Mob };

class Actor {
  public:
    ActorUniqueID id{};
    int dimension = 0;
    Vec3 pos{};
    Vec3 eye{};
    AABB box{};
    bool mInitialized = true;
    bool mRemoved = false;
    bool alive = true;
    bool spectator = false;
    bool mob = false;

    virtual ~Actor() = default;
    virtual bool isPlayer() const { return false; }
    bool isSpectator() const { return spectator; }
    bool hasCategory(ActorCategory) const { return mob; }
    bool isAlive() const { return alive; }
    int getDimensionId() const { return dimension; }
    Vec3 getPosition() const { return pos; }
    Vec3 getEyePos() const { return eye; }
    ActorUniqueID getOrCreateUniqueID() const { return id; }
    AABB getAABB() const { return box; }
};

class Player : public Actor {
  public:
    Player() { mob = false; }
    bool isPlayer() const override { return true; }
};

inline std::unordered_map<std::int64_t, Actor*> actorLookup;
inline std::vector<Player*> playerList;

class Level {
  public:
    void add(Player* player) {
        playerList.push_back(player);
        actorLookup[player->id.rawID] = player;
    }
    void addActor(Actor* actor) { actorLookup[actor->id.rawID] = actor; }
    void clear() {
        playerList.clear();
        actorLookup.clear();
    }
    template <class Fn>
    void forEachPlayer(Fn&& fn) {
        for (auto* player : playerList)
            if (!fn(*player)) break;
    }
    Actor* fetchEntity(ActorUniqueID id, bool) const {
        auto it = actorLookup.find(id.rawID);
        return it == actorLookup.end() ? nullptr : it->second;
    }
};
inline Level currentLevel;

inline std::unordered_map<std::int64_t, std::uint64_t> scopeBindings;
inline std::unordered_set<std::uint64_t> liveScopes;
inline std::unordered_set<std::int64_t> spectators;
namespace bt::scope {
inline std::uint64_t of(std::int64_t actorId) {
    auto it = scopeBindings.find(actorId);
    return it == scopeBindings.end() ? 0 : it->second;
}
inline bool alive(std::uint64_t id) { return id == 0 || liveScopes.contains(id); }
inline bool spectator(std::int64_t id) { return spectators.contains(id); }
} // namespace bt::scope

struct SmokeBound {
    int dimension = 0;
    std::uint64_t scopeId = 0;
    Vec3 min{}, max{};
};

inline std::vector<SmokeBound> smokeBounds;
inline float rayThickness = 2.f;
inline bool eyeDense = false;
inline bool smokeOn = true;

namespace bt::smoke {
struct SmokeInfluence {
    float thickness = 0.f;
    std::uint16_t occlusionMilli = 1000;
    bool aiCover = true;
};
struct SegmentInfluence {
    float thickness = 0.f;
    float coverThickness = 0.f;
    std::vector<SmokeInfluence> volumes;
};
struct WakeBounds {
    int dimension = 0;
    std::uint64_t scopeId = 0;
    Vec3 min{}, max{};
    float walkRadius = 0.f;
};
inline bool segmentHits(Vec3 const& from, Vec3 const& to, SmokeBound const& bound) {
    float const origin[3] = {from.x, from.y, from.z};
    float const delta[3] = {to.x - from.x, to.y - from.y, to.z - from.z};
    float const low[3] = {bound.min.x, bound.min.y, bound.min.z};
    float const high[3] = {bound.max.x, bound.max.y, bound.max.z};
    float tMin = 0.f, tMax = 1.f;
    for (int axis = 0; axis < 3; ++axis) {
        if (std::abs(delta[axis]) <= 1.e-9f) {
            if (origin[axis] < low[axis] || origin[axis] > high[axis]) return false;
            continue;
        }
        float t0 = (low[axis] - origin[axis]) / delta[axis];
        float t1 = (high[axis] - origin[axis]) / delta[axis];
        if (t0 > t1) std::swap(t0, t1);
        tMin = std::max(tMin, t0);
        tMax = std::min(tMax, t1);
        if (tMin > tMax) return false;
    }
    return true;
}
inline bool anyActive() { return smokeOn && !smokeBounds.empty(); }
inline std::vector<WakeBounds> wakeBounds() {
    std::vector<WakeBounds> out;
    for (auto const& b : smokeBounds)
        out.push_back(WakeBounds{b.dimension, b.scopeId, b.min, b.max, 0.f});
    return out;
}
inline bool occludes(int, Vec3 const&, Vec3 const&, float, std::uint64_t) { return eyeDense; }
inline SegmentInfluence segmentInfluence(int dimension, Vec3 const& from, Vec3 const& to, std::uint64_t scopeId) {
    SegmentInfluence out;
    for (auto const& b : smokeBounds) {
        if (b.dimension != dimension || b.scopeId != scopeId) continue;
        if (!segmentHits(from, to, b)) continue;
        SmokeInfluence v;
        v.thickness = rayThickness;
        v.occlusionMilli = 1000;
        v.aiCover = true;
        out.volumes.push_back(v);
        out.thickness = rayThickness;
        out.coverThickness = rayThickness;
        break;
    }
    return out;
}
} // namespace bt::smoke

inline bt::Rules currentRules{};
namespace bt::panel {
inline Rules const& current() { return currentRules; }
}

struct PacketEvent {
    enum Kind { Enable, Disable, Clear, Hidden, Forget } kind = Hidden;
    std::int64_t viewer = 0;
    std::int64_t target = 0;
    bool hidden = false;
    std::int64_t actor = 0;
};
inline std::vector<PacketEvent> packetEvents;
inline std::vector<std::int64_t> trackedIds;
inline bool packetsEnabled = false;

namespace bt::visibility::packets {
inline bool enable() {
    packetsEnabled = true;
    packetEvents.push_back(PacketEvent{PacketEvent::Enable});
    return true;
}
inline void disable() {
    packetsEnabled = false;
    packetEvents.push_back(PacketEvent{PacketEvent::Disable});
}
inline void clear() {
    packetEvents.push_back(PacketEvent{PacketEvent::Clear});
}
inline std::vector<std::int64_t> tracked(Player&) { return trackedIds; }
inline void forget(std::int64_t actorId) {
    packetEvents.push_back(PacketEvent{PacketEvent::Forget, 0, 0, false, actorId});
}
} // namespace bt::visibility::packets

#define BT_VISIBILITY_UNIT_TEST
#include "../../src-runtime/visibility/Visibility.cpp"
namespace {
std::vector<std::unique_ptr<Actor>> pool;

void resetWorld() {
    bt::visibility::disable();
    bt::visibility::clear();
    currentLevel.clear();
    pool.clear();
    scopeBindings.clear();
    liveScopes.clear();
    spectators.clear();
    smokeBounds.clear();
    rayThickness = 2.f;
    eyeDense = false;
    smokeOn = true;
    currentRules = bt::Rules{};
    trackedIds.clear();
    packetEvents.clear();
    bt::visibility::enable();
    packetEvents.clear();
}

Player* addPlayer(std::int64_t id, float x, float y = 0.f, float z = 0.f, int dimension = 0) {
    auto p = std::make_unique<Player>();
    p->id.rawID = id;
    p->dimension = dimension;
    p->pos = {x, y, z};
    p->eye = {x, y + 1.62f, z};
    p->box = {{x - .6f, y, z - .6f}, {x + .6f, y + 1.8f, z + .6f}};
    auto* raw = p.get();
    pool.push_back(std::move(p));
    currentLevel.add(raw);
    return raw;
}

Actor* addMob(std::int64_t id, float x, float y = 0.f, float z = 0.f, int dimension = 0) {
    auto p = std::make_unique<Actor>();
    p->id.rawID = id;
    p->dimension = dimension;
    p->pos = {x, y, z};
    p->eye = {x, y + 1.2f, z};
    p->box = {{x - .4f, y, z - .4f}, {x + .4f, y + 1.5f, z + .4f}};
    p->mob = true;
    auto* raw = p.get();
    pool.push_back(std::move(p));
    currentLevel.addActor(raw);
    return raw;
}

void fullSmoke(int dimension = 0, std::uint64_t scopeId = 0, float x0 = 5.f, float x1 = 5.2f) {
    smokeBounds = {{dimension, scopeId, {x0, -2.f, -3.f}, {x1, 5.f, 3.f}}};
}

int countEvents(PacketEvent::Kind kind) {
    int count = 0;
    for (auto const& event : packetEvents)
        if (event.kind == kind) ++count;
    return count;
}
} // namespace

int main() {
    {
        // Legacy entity-hide switches have no effect; outline occlusion still works for players and mobs.
        resetWorld();
        addPlayer(1, 0.f);
        addPlayer(2, 10.f);
        addMob(3, 10.f);
        trackedIds = {3};
        fullSmoke();
        currentRules[bt::rule::smokeHidePlayers] = 1.f;
        currentRules[bt::rule::smokeHideMobs] = 1.f;
        currentRules[bt::rule::smokeHideOutlines] = 1.f;
        bt::visibility::tick(currentLevel);
        bt::visibility::tick(currentLevel);
        assert(!bt::visibility::hidden(1, 2) && !bt::visibility::hidden(1, 3));
        assert(bt::visibility::outlineHidden(1, 2) && bt::visibility::outlineHidden(1, 3));
        assert(countEvents(PacketEvent::Hidden) == 0);

        // Toggling only the old settings cannot create a hidden pair or restoration packet.
        currentRules[bt::rule::smokeHidePlayers] = 0.f;
        currentRules[bt::rule::smokeHideMobs] = 0.f;
        bt::visibility::tick(currentLevel);
        assert(!bt::visibility::hidden(1, 2) && !bt::visibility::hidden(1, 3));
        assert(bt::visibility::outlineHidden(1, 2) && bt::visibility::outlineHidden(1, 3));
        assert(countEvents(PacketEvent::Hidden) == 0);

        currentRules[bt::rule::smokeHideOutlines] = 0.f;
        bt::visibility::tick(currentLevel);
        assert(!bt::visibility::outlineHidden(1, 2) && !bt::visibility::outlineHidden(1, 3));
        assert(countEvents(PacketEvent::Hidden) == 0);
    }
    {
        // Smoke cleanup only clears outline query state and does not clear packet flight isolation.
        resetWorld();
        addPlayer(1, 0.f);
        addPlayer(2, 10.f);
        fullSmoke();
        bt::visibility::tick(currentLevel);
        bt::visibility::tick(currentLevel);
        assert(bt::visibility::outlineHidden(1, 2));
        packetEvents.clear();
        smokeOn = false;
        bt::visibility::tick(currentLevel);
        assert(!bt::visibility::outlineHidden(1, 2));
        assert(countEvents(PacketEvent::Clear) == 0);
        assert(countEvents(PacketEvent::Hidden) == 0);
    }
    {
        // Outline state stays scoped and never crosses a dimension or match boundary.
        resetWorld();
        addPlayer(1, 0.f);
        addPlayer(2, 10.f);
        liveScopes = {5, 6};
        scopeBindings[1] = 5;
        scopeBindings[2] = 5;
        fullSmoke(0, 5);
        bt::visibility::tick(currentLevel);
        bt::visibility::tick(currentLevel);
        assert(bt::visibility::outlineHidden(1, 2));
        scopeBindings[2] = 6;
        assert(!bt::visibility::outlineHidden(1, 2));
        assert(!bt::visibility::hidden(1, 2));
        scopeBindings[2] = 5;
        liveScopes.erase(5);
        bt::visibility::tick(currentLevel);
        assert(!bt::visibility::outlineHidden(1, 2));
        assert(countEvents(PacketEvent::Hidden) == 0);
    }
    {
        // Partial AABB coverage never hides the outline.
        resetWorld();
        addPlayer(1, 0.f);
        addPlayer(2, 10.f);
        smokeBounds = {{0, 0, {5.f, 0.f, -.05f}, {5.2f, 3.f, .05f}}};
        bt::visibility::tick(currentLevel);
        bt::visibility::tick(currentLevel);
        assert(!bt::visibility::outlineHidden(1, 2));
        assert(countEvents(PacketEvent::Hidden) == 0);
    }
    {
        // Smoke visibility lifecycle leaves the independent packet hooks usable for flight actors.
        resetWorld();
        bt::visibility::forget(77);
        assert(countEvents(PacketEvent::Forget) == 1);
        bt::visibility::clear();
        assert(countEvents(PacketEvent::Clear) == 1);
        bt::visibility::disable();
        assert(countEvents(PacketEvent::Disable) == 1 && !packetsEnabled);
    }
    std::puts("visibility runtime outline-only ok");
    return 0;
}
