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
inline bool packetReenterVisible = true;
inline std::unordered_map<std::int64_t, std::unordered_set<std::int64_t>> packetHiddenTargets;

namespace bt::visibility::packets {
inline bool enable() {
    packetsEnabled = true;
    packetEvents.push_back(PacketEvent{PacketEvent::Enable});
    return true;
}
inline void disable() {
    packetHiddenTargets.clear();
    packetsEnabled = false;
    packetEvents.push_back(PacketEvent{PacketEvent::Disable});
}
inline void clear() {
    packetHiddenTargets.clear();
    packetEvents.push_back(PacketEvent{PacketEvent::Clear});
}
inline std::vector<std::int64_t> tracked(Player&) { return trackedIds; }
inline void clearSmoke() { clear(); }
inline void setHidden(Player& viewer, Actor& target, bool hidden) {
    // Must be able to query visibility without blocking: no state lock is held.
    auto v = viewer.id.rawID;
    auto t = target.id.rawID;
    packetReenterVisible = bt::visibility::hidden(v, t) || bt::visibility::outlineHidden(v, t) || !hidden;
    if (hidden) {
        packetHiddenTargets[v].insert(t);
    } else if (auto it = packetHiddenTargets.find(v); it != packetHiddenTargets.end()) {
        it->second.erase(t);
        if (it->second.empty()) packetHiddenTargets.erase(it);
    }
    packetEvents.push_back(PacketEvent{PacketEvent::Hidden, v, t, hidden, 0});
}
inline void forget(std::int64_t actorId) {
    for (auto it = packetHiddenTargets.begin(); it != packetHiddenTargets.end();) {
        if (it->first == actorId) {
            it = packetHiddenTargets.erase(it);
            continue;
        }
        it->second.erase(actorId);
        if (it->second.empty()) it = packetHiddenTargets.erase(it);
        else ++it;
    }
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

void fullSmoke(float x0 = 5.f, float x1 = 5.2f) { smokeBounds = {{0, 0, {x0, -2.f, -3.f}, {x1, 5.f, 3.f}}}; }

int countEvents(PacketEvent::Kind kind, std::int64_t viewer = 0, std::int64_t target = 0, bool hidden = false,
                bool matchHidden = false) {
    int count = 0;
    for (auto const& e : packetEvents) {
        if (e.kind != kind) continue;
        if (viewer && e.viewer != viewer) continue;
        if (target && e.target != target) continue;
        if (matchHidden && e.hidden != hidden) continue;
        ++count;
    }
    return count;
}

bool packetLayerHidden(std::int64_t viewer, std::int64_t target) {
    auto it = packetHiddenTargets.find(viewer);
    return it != packetHiddenTargets.end() && it->second.contains(target);
}

std::size_t packetLayerHiddenPairs() {
    std::size_t count = 0;
    for (auto const& [viewer, targets] : packetHiddenTargets) {
        (void)viewer;
        count += targets.size();
    }
    return count;
}

bool lastHiddenEvent(std::int64_t viewer, std::int64_t target, bool* value = nullptr) {
    for (auto it = packetEvents.rbegin(); it != packetEvents.rend(); ++it) {
        if (it->kind == PacketEvent::Hidden && it->viewer == viewer && it->target == target) {
            if (value) *value = it->hidden;
            return true;
        }
    }
    return false;
}
} // namespace

int main() {
    {
        // Full occlusion needs two confirmations, does not duplicate packets, and recovers immediately.
        resetWorld();
        auto* viewer = addPlayer(1, 0.f);
        auto* target = addPlayer(2, 10.f);
        (void)viewer;
        (void)target;
        fullSmoke();
        bt::visibility::tick(currentLevel);
        assert(countEvents(PacketEvent::Hidden) == 0 && !bt::visibility::hidden(1, 2));
        bt::visibility::tick(currentLevel);
        bool value = false;
        assert(lastHiddenEvent(1, 2, &value) && value);
        assert(bt::visibility::hidden(1, 2) && bt::visibility::outlineHidden(1, 2));
        assert(packetReenterVisible);
        int before = countEvents(PacketEvent::Hidden);
        bt::visibility::tick(currentLevel);
        assert(countEvents(PacketEvent::Hidden) == before);
        assert(bt::visibility::hidden(1, 2));
        // Ray thickness below the volume threshold restores immediately.
        rayThickness = .5f;
        bt::visibility::tick(currentLevel);
        assert(lastHiddenEvent(1, 2, &value) && !value);
        assert(!bt::visibility::hidden(1, 2) && !bt::visibility::outlineHidden(1, 2));
        // No-smoke fast path clears without touching targets.
        rayThickness = 2.f;
        bt::visibility::tick(currentLevel);
        bt::visibility::tick(currentLevel);
        assert(bt::visibility::hidden(1, 2));
        packetEvents.clear();
        smokeOn = false;
        bt::visibility::tick(currentLevel);
        assert(!bt::visibility::hidden(1, 2) && !bt::visibility::outlineHidden(1, 2));
        assert(countEvents(PacketEvent::Clear) == 1);
    }
    {
        // Partial AABB coverage (only the center sample hit) must not hide.
        resetWorld();
        addPlayer(1, 0.f);
        addPlayer(2, 10.f);
        smokeBounds = {{0, 0, {5.f, 0.f, -.05f}, {5.2f, 3.f, .05f}}};
        bt::visibility::tick(currentLevel);
        bt::visibility::tick(currentLevel);
        assert(!bt::visibility::hidden(1, 2) && !bt::visibility::outlineHidden(1, 2));
        assert(countEvents(PacketEvent::Hidden, 0, 0, false, true) == 0);
    }
    {
        // Entity and outline rules are independent, including live toggles.
        resetWorld();
        addPlayer(1, 0.f);
        addPlayer(2, 10.f);
        addMob(3, 10.f);
        fullSmoke();
        currentRules[bt::rule::smokeHidePlayers] = 0.f;
        currentRules[bt::rule::smokeHideMobs] = 0.f;
        currentRules[bt::rule::smokeHideOutlines] = 1.f;
        trackedIds = {3};
        bt::visibility::tick(currentLevel);
        bt::visibility::tick(currentLevel);
        assert(!bt::visibility::hidden(1, 2) && bt::visibility::outlineHidden(1, 2));
        assert(!bt::visibility::hidden(1, 3) && bt::visibility::outlineHidden(1, 3));
        assert(countEvents(PacketEvent::Hidden, 0, 0, true, true) == 0);
        currentRules[bt::rule::smokeHidePlayers] = 1.f;
        currentRules[bt::rule::smokeHideOutlines] = 0.f;
        bt::visibility::tick(currentLevel);
        assert(bt::visibility::hidden(1, 2) && !bt::visibility::outlineHidden(1, 2));
        assert(!bt::visibility::hidden(1, 3) && !bt::visibility::outlineHidden(1, 3));
        currentRules[bt::rule::smokeHideMobs] = 0.f;
        currentRules[bt::rule::smokeHideOutlines] = 1.f;
        bt::visibility::tick(currentLevel);
        bt::visibility::tick(currentLevel);
        assert(bt::visibility::hidden(1, 2) && bt::visibility::outlineHidden(1, 2));
        assert(!bt::visibility::hidden(1, 3) && bt::visibility::outlineHidden(1, 3));
        currentRules[bt::rule::smokeHideMobs] = 1.f;
        bt::visibility::tick(currentLevel);
        assert(bt::visibility::hidden(1, 3) && bt::visibility::outlineHidden(1, 3));
    }
    {
        // Mobs are selected through packets::tracked; removal restores immediately.
        resetWorld();
        addPlayer(1, 0.f);
        addPlayer(2, 10.f);
        addMob(4, 10.f);
        fullSmoke();
        bt::visibility::tick(currentLevel);
        bt::visibility::tick(currentLevel);
        assert(bt::visibility::hidden(1, 2));
        assert(!bt::visibility::hidden(1, 4));
        trackedIds = {4};
        bt::visibility::tick(currentLevel);
        assert(!bt::visibility::hidden(1, 4));
        bt::visibility::tick(currentLevel);
        assert(bt::visibility::hidden(1, 4));
        packetEvents.clear();
        trackedIds.clear();
        bt::visibility::tick(currentLevel);
        bool value = true;
        assert(!bt::visibility::hidden(1, 4));
        assert(lastHiddenEvent(1, 4, &value) && !value);
        // A same-match player is always included even without tracked() or a distance cap.
        resetWorld();
        addPlayer(1, 0.f);
        addPlayer(2, 200.f);
        smokeBounds = {{0, 0, {100.f, -2.f, -3.f}, {100.2f, 5.f, 3.f}}};
        bt::visibility::tick(currentLevel);
        bt::visibility::tick(currentLevel);
        assert(bt::visibility::hidden(1, 2));
    }
    {
        // More than 512 tracked targets must all hide, not force-show past a cap.
        resetWorld();
        addPlayer(1, 0.f);
        fullSmoke();
        for (int i = 0; i < 530; ++i) {
            auto* mob = addMob(1000 + i, 10.f);
            (void)mob;
            trackedIds.push_back(1000 + i);
        }
        bt::visibility::tick(currentLevel);
        bt::visibility::tick(currentLevel);
        int hiddenCount = 0;
        for (int i = 0; i < 530; ++i)
            if (bt::visibility::hidden(1, 1000 + i)) ++hiddenCount;
        assert(hiddenCount == 530);
        assert(countEvents(PacketEvent::Hidden, 0, 0, true, true) == 530);
    }
    {
        // Two players hide each other. Both model pairs and packet caches must exist.
        resetWorld();
        addPlayer(1, 0.f);
        addPlayer(2, 10.f);
        fullSmoke();
        bt::visibility::tick(currentLevel);
        bt::visibility::tick(currentLevel);
        assert(bt::visibility::hidden(1, 2) && bt::visibility::hidden(2, 1));
        assert(packetLayerHidden(1, 2) && packetLayerHidden(2, 1));
        assert(packetLayerHiddenPairs() == 2);
    }
    {
        // First-traversed viewer teleports while also being the other viewer's hidden target.
        resetWorld();
        auto* first = addPlayer(1, 0.f);
        addPlayer(2, 10.f);
        fullSmoke();
        bt::visibility::tick(currentLevel);
        bt::visibility::tick(currentLevel);
        assert(packetLayerHidden(1, 2) && packetLayerHidden(2, 1));
        first->pos = {30.f, 0.f, 0.f};
        first->eye = {30.f, 1.62f, 0.f};
        first->box = {{29.4f, 0.f, -.6f}, {30.6f, 1.8f, .6f}};
        packetEvents.clear();
        bt::visibility::tick(currentLevel);
        bool value = true;
        assert(!bt::visibility::hidden(1, 2) && !bt::visibility::hidden(2, 1));
        assert(lastHiddenEvent(1, 2, &value) && !value);
        value = true;
        assert(lastHiddenEvent(2, 1, &value) && !value);
        assert(!packetLayerHidden(1, 2) && !packetLayerHidden(2, 1));
        assert(packetLayerHiddenPairs() == 0);
    }
    {
        // First-traversed viewer changes dimension while the reverse viewer still tracks them.
        resetWorld();
        auto* first = addPlayer(1, 0.f);
        addPlayer(2, 10.f);
        fullSmoke();
        bt::visibility::tick(currentLevel);
        bt::visibility::tick(currentLevel);
        assert(packetLayerHidden(1, 2) && packetLayerHidden(2, 1));
        first->dimension = 1;
        packetEvents.clear();
        bt::visibility::tick(currentLevel);
        bool value = true;
        assert(!bt::visibility::hidden(1, 2) && !bt::visibility::hidden(2, 1));
        assert(lastHiddenEvent(2, 1, &value) && !value);
        assert(!packetLayerHidden(1, 2) && !packetLayerHidden(2, 1));
        assert(packetLayerHiddenPairs() == 0);
    }
    {
        // First-traversed viewer dies while hidden from the second viewer.
        resetWorld();
        auto* first = addPlayer(1, 0.f);
        addPlayer(2, 10.f);
        fullSmoke();
        bt::visibility::tick(currentLevel);
        bt::visibility::tick(currentLevel);
        assert(packetLayerHidden(1, 2) && packetLayerHidden(2, 1));
        first->alive = false;
        packetEvents.clear();
        bt::visibility::tick(currentLevel);
        assert(!bt::visibility::hidden(1, 2) && !bt::visibility::hidden(2, 1));
        assert(!packetLayerHidden(1, 2) && !packetLayerHidden(2, 1));
        assert(packetLayerHiddenPairs() == 0);
        assert(countEvents(PacketEvent::Forget, 0, 0, false, false) >= 1);
    }
    {
        // Teleport, dimension change, scope mismatch/destroy and death cleanup.
        resetWorld();
        auto* viewer = addPlayer(1, 0.f);
        auto* target = addPlayer(2, 10.f);
        fullSmoke();
        bt::visibility::tick(currentLevel);
        bt::visibility::tick(currentLevel);
        assert(bt::visibility::hidden(1, 2));
        // Target teleports more than 4 blocks in one tick.
        target->pos = {20.f, 0.f, 0.f};
        target->eye = {20.f, 1.62f, 0.f};
        target->box = {{19.4f, 0.f, -.6f}, {20.6f, 1.8f, .6f}};
        smokeBounds = {{0, 0, {5.f, -2.f, -3.f}, {30.f, 5.f, 3.f}}};
        packetEvents.clear();
        bt::visibility::tick(currentLevel);
        bool value = true;
        assert(!bt::visibility::hidden(1, 2) && lastHiddenEvent(1, 2, &value) && !value);
        // Re-confirm, then viewer teleports more than 8 blocks.
        bt::visibility::tick(currentLevel);
        bt::visibility::tick(currentLevel);
        assert(bt::visibility::hidden(1, 2));
        viewer->pos = {0.f, 0.f, 30.f};
        viewer->eye = {0.f, 1.62f, 30.f};
        viewer->box = {{-.6f, 0.f, 29.4f}, {.6f, 1.8f, 30.6f}};
        packetEvents.clear();
        bt::visibility::tick(currentLevel);
        value = true;
        assert(!bt::visibility::hidden(1, 2) && lastHiddenEvent(1, 2, &value) && !value);
        // Same scope hides; different scope and destroyed scope never hide.
        resetWorld();
        addPlayer(1, 0.f);
        addPlayer(2, 10.f);
        liveScopes = {5, 6};
        scopeBindings[1] = 5;
        scopeBindings[2] = 5;
        smokeBounds = {{0, 5, {5.f, -2.f, -3.f}, {5.2f, 5.f, 3.f}}};
        bt::visibility::tick(currentLevel);
        bt::visibility::tick(currentLevel);
        assert(bt::visibility::hidden(1, 2));
        liveScopes.erase(5);
        scopeBindings.erase(1);
        scopeBindings.erase(2);
        packetEvents.clear();
        bt::visibility::tick(currentLevel);
        assert(!bt::visibility::hidden(1, 2));
        assert(lastHiddenEvent(1, 2, &value) && !value);
        // Cross-scope target is not a candidate.
        scopeBindings[1] = 0;
        scopeBindings[2] = 6;
        smokeBounds = {{0, 0, {5.f, -2.f, -3.f}, {5.2f, 5.f, 3.f}}};
        bt::visibility::tick(currentLevel);
        bt::visibility::tick(currentLevel);
        assert(!bt::visibility::hidden(1, 2));
        assert(!bt::visibility::outlineHidden(1, 2));
        // Death forgets target state without sending a stale hide.
        resetWorld();
        addPlayer(1, 0.f);
        target = addPlayer(2, 10.f);
        fullSmoke();
        bt::visibility::tick(currentLevel);
        bt::visibility::tick(currentLevel);
        assert(bt::visibility::hidden(1, 2));
        packetEvents.clear();
        target->alive = false;
        bt::visibility::tick(currentLevel);
        assert(!bt::visibility::hidden(1, 2));
        assert(countEvents(PacketEvent::Forget, 0, 0, false, false) >= 1);
        // Dimension change restores via setHidden(false).
        resetWorld();
        addPlayer(1, 0.f);
        target = addPlayer(2, 10.f);
        fullSmoke();
        bt::visibility::tick(currentLevel);
        bt::visibility::tick(currentLevel);
        assert(bt::visibility::hidden(1, 2));
        packetEvents.clear();
        target->dimension = 1;
        bt::visibility::tick(currentLevel);
        assert(!bt::visibility::hidden(1, 2));
        value = true;
        assert(lastHiddenEvent(1, 2, &value) && !value);
    }
    {
        // forget()/clear()/disable() lifecycle calls packets outside the state lock.
        resetWorld();
        bt::visibility::forget(77);
        assert(countEvents(PacketEvent::Forget) == 1);
        bt::visibility::clear();
        assert(countEvents(PacketEvent::Clear) == 1);
        bt::visibility::disable();
        assert(countEvents(PacketEvent::Disable) == 1 && !packetsEnabled);
    }
    std::puts("visibility runtime ok");
    return 0;
}