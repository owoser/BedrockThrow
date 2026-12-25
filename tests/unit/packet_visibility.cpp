// SPDX-License-Identifier: GPL-3.0-only
// Drives the real per-observer cache, packet classifier and native tracking
// reader in Packets.cpp with minimal engine stubs. Engine packet serialization
// and hook installation are outside this offline test.
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <functional>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace mce {
struct UUID {
    std::uint64_t a = 0, b = 0;
    bool operator==(UUID const& other) const = default;
};
} // namespace mce

struct ActorUniqueID {
    std::int64_t rawID = 0;
    bool operator==(ActorUniqueID const& other) const = default;
};
template <>
struct std::hash<ActorUniqueID> {
    std::size_t operator()(ActorUniqueID const& id) const noexcept {
        return std::hash<std::int64_t>{}(id.rawID);
    }
};
struct ActorRuntimeID {
    std::uint64_t rawID = 0;
};

enum class MinecraftPacketIds : int {
    AddPlayer = 12,
    AddActor = 13,
    RemoveActor = 14,
    AddItemActor = 15,
    TakeItemActor = 17,
    MoveAbsoluteActor = 18,
    MovePlayer = 19,
    AddPainting = 22,
    ActorEvent = 27,
    MobEffect = 28,
    UpdateAttributes = 29,
    PlayerEquipment = 31,
    MobArmorEquipment = 32,
    PlayerAction = 36,
    SetActorData = 39,
    SetActorMotion = 40,
    SetActorLink = 41,
    Animate = 44,
    BossEvent = 74,
    UpdateEquip = 81,
    MoveDeltaActor = 111,
    SpawnParticleEffect = 118,
    LevelSoundEvent = 123,
    Emote = 138,
    EmoteList = 152,
    MotionPredictionHints = 157,
    ChangeMobProperty = 182,
    AgentAnimation = 304,
    PlayerUpdateEntityOverridesPacket = 325,
    PlayerLocation = 326,
    SetPassengerOfBlock = 357,
};

enum class SubClientId : unsigned char {
    PrimaryClient = 0,
    Client2 = 1,
    Client3 = 2,
};

enum class ActorCategory : std::uint32_t {
    None = 0,
    Player = 1u << 0,
    Mob = 1u << 1,
    Item = 1u << 10,
};

class NetworkIdentifier {
public:
    std::uint64_t value = 0;
    bool operator==(NetworkIdentifier const& other) const = default;
};
template <>
struct std::hash<NetworkIdentifier> {
    std::size_t operator()(NetworkIdentifier const& id) const noexcept {
        return std::hash<std::uint64_t>{}(id.value);
    }
};

struct NetworkIdentifierWithSubId {
    NetworkIdentifier id;
    SubClientId subClientId = SubClientId::PrimaryClient;
};

struct DimensionType {
    int value = 0;
    operator int() const { return value; }
};
struct EntityContext {
    void* owner = nullptr;
};
class Level;

enum class ActorType : int { ItemEntity = 64, Painting = 83, Player = 319, Zombie = 49 };

class Actor {
public:
    virtual ~Actor() = default;
    ActorUniqueID uid;
    ActorRuntimeID rid;
    int dimension = 0;
    std::uint32_t categories = static_cast<std::uint32_t>(ActorCategory::Mob);
    bool clientSide = false;
    bool inWorld = true;
    bool alive = true;
    ActorType type = ActorType::Zombie;
    EntityContext context;
    Level* level = nullptr;

    Actor() { context.owner = this; }
    virtual bool isPlayer() const { return false; }
    ActorUniqueID getOrCreateUniqueID() const { return uid; }
    ActorRuntimeID getRuntimeID() const { return rid; }
    bool isClientSide() const { return clientSide; }
    bool isInWorld() const { return inWorld; }
    bool isAlive() const { return alive; }
    DimensionType getDimensionId() const { return DimensionType{dimension}; }
    bool hasCategory(ActorCategory category) const {
        return (categories & static_cast<std::uint32_t>(category)) == static_cast<std::uint32_t>(category);
    }
    bool isType(ActorType value) const { return type == value; }
    ActorType getEntityTypeId() const { return type; }
    EntityContext& getEntityContext() { return context; }
    Level& getLevel() const;
};

class Player : public Actor {
public:
    NetworkIdentifier network;
    SubClientId subId = SubClientId::PrimaryClient;
    mce::UUID uuid;
    std::string name;

    Player() {
        type = ActorType::Player;
        categories = static_cast<std::uint32_t>(ActorCategory::Player) |
                     static_cast<std::uint32_t>(ActorCategory::Mob);
    }
    bool isPlayer() const override { return true; }
    NetworkIdentifier const& getNetworkIdentifier() const { return network; }
    SubClientId getClientSubId() const { return subId; }
    mce::UUID const& getUuid() const { return uuid; }
    std::string getRealName() const { return name; }
};

class ServerPlayer : public Player {
public:
    struct NearbyActor {
        enum class State : int { Unknown = 0, New = 1, Exist = 2, DidExist = 3 };
        bool isAutonomous = false;
        State state = State::Unknown;
        Actor* tempActor = nullptr;
    };

    std::unordered_map<ActorUniqueID, NearbyActor> mNearbyActors;

    static ServerPlayer* tryGetFromEntity(EntityContext& context, bool) {
        return dynamic_cast<ServerPlayer*>(static_cast<Actor*>(context.owner));
    }
};

class Level {
public:
    std::vector<Player*> players;
    std::vector<Actor*> actors;

    void forEachPlayer(std::function<bool(Player&)> callback) {
        for (auto* player : players) {
            if (!callback(*player)) return;
        }
    }
    Actor* fetchEntity(ActorUniqueID id, bool) const {
        for (auto* actor : actors) {
            if (actor->getOrCreateUniqueID().rawID == id.rawID) return actor;
        }
        return nullptr;
    }
};

inline Level& Actor::getLevel() const { return *level; }

namespace ll::service {
inline Level* testLevel = nullptr;
inline Level* getLevel() { return testLevel; }
} // namespace ll::service

class Packet {
public:
    virtual ~Packet() = default;
    virtual MinecraftPacketIds getId() const = 0;
};

namespace ll {
template <class PayloadT>
struct PayloadPacket : Packet, PayloadT {};
} // namespace ll

struct ActorLinkData {
    ActorUniqueID A;
    ActorUniqueID B;
};
struct MoveActorAbsoluteData {
    ActorRuntimeID mRuntimeId;
};
struct MoveActorDeltaData {
    ActorRuntimeID mRuntimeId;
};

struct AddActorPacketPayload {
    ActorUniqueID mEntityId;
    ActorRuntimeID mRuntimeId;
};
struct AddItemActorPacketPayload {
    ActorUniqueID mId;
    ActorRuntimeID mRuntimeId;
};
struct AddPaintingPacketPayload {
    ActorUniqueID mEntityId;
    ActorRuntimeID mRuntimeId;
};
struct AddPlayerPacketPayload {
    mce::UUID mUuid;
    std::string mName;
    ActorRuntimeID mRuntimeId;
};
struct MoveActorAbsolutePacketPayload {
    MoveActorAbsoluteData mMoveData;
};
struct MoveActorDeltaPacketPayload {
    MoveActorDeltaData mMoveData;
};
struct MovePlayerPacketPayload {
    ActorRuntimeID mPlayerID;
};
struct SetActorMotionPacketPayload {
    ActorRuntimeID mRuntimeId;
};
struct MotionPredictionHintsPacketPayload {
    ActorRuntimeID mRuntimeId;
};
struct SetActorDataPacketPayload {
    ActorRuntimeID mId;
};
struct UpdateAttributesPacketPayload {
    ActorRuntimeID mRuntimeId;
};
struct MobEffectPacketPayload {
    ActorRuntimeID mRuntimeId;
};
struct ChangeMobPropertyPacketPayload {
    ActorUniqueID mActorId;
};
struct BossEventPacketPayload {
    ActorUniqueID mBossID;
};
struct MobEquipmentPacketPayload {
    ActorRuntimeID mRuntimeId;
};
struct MobArmorEquipmentPacketPayload {
    ActorRuntimeID mRuntimeId;
};
struct UpdateEquipPacketPayload {
    ActorUniqueID mEntityUniqueID;
};
struct AnimatePacketPayload {
    ActorRuntimeID mRuntimeId;
};
struct ActorEventPacketPayload {
    ActorRuntimeID mRuntimeId;
};
struct PlayerActionPacketPayload {
    ActorRuntimeID mRuntimeId;
};
struct EmotePacketPayload {
    ActorRuntimeID mRuntimeId;
};
struct EmoteListPacketPayload {
    ActorRuntimeID mRuntimeId;
};
struct AgentAnimationPacketPayload {
    ActorRuntimeID mRuntimeId;
};
struct SpawnParticleEffectPacketPayload {
    ActorUniqueID mActorId;
};
struct LevelSoundEventPacketPayload {
    ActorUniqueID mActor;
};
struct SetActorLinkPacketPayload {
    ActorLinkData mLink;
};
struct SetPassengerOfBlockPacketPayload {
    ActorUniqueID mPassenger;
};
struct TakeItemActorPacketPayload {
    ActorRuntimeID mItemId;
    ActorRuntimeID mActorId;
};
struct PlayerLocationPacketPayload {
    ActorUniqueID mId;
};
struct PlayerUpdateEntityOverridesPacketPayload {
    ActorUniqueID mId;
};
struct RemoveActorPacketPayload {
    ActorUniqueID mEntityId;
};

#define BT_PACKET_VISIBILITY_UNIT_TEST
#include "../../src-runtime/visibility/Packets.cpp"

namespace bt::visibility::packets::detail {
inline std::vector<std::pair<std::int64_t, std::int64_t>> removed;
inline std::vector<std::pair<std::int64_t, std::int64_t>> restored;
inline bool enabledAtRestore = false;

void sendRemoveActor(::Player& viewer, std::int64_t targetUniqueId) {
    removed.emplace_back(viewer.getOrCreateUniqueID().rawID, targetUniqueId);
}
void sendRestoreActor(::Player& viewer, ::Actor& target) {
    enabledAtRestore = bt::visibility::packets::enabledFlag.load(std::memory_order_relaxed);
    restored.emplace_back(viewer.getOrCreateUniqueID().rawID, target.getOrCreateUniqueID().rawID);
}
} // namespace bt::visibility::packets::detail

namespace {

template <MinecraftPacketIds Id, class PayloadT>
struct TestPacket : ll::PayloadPacket<PayloadT> {
    MinecraftPacketIds getId() const override { return Id; }
};

template <MinecraftPacketIds Id, class PayloadT>
PayloadT& body(TestPacket<Id, PayloadT>& packet) {
    return static_cast<PayloadT&>(packet);
}

using namespace bt::visibility::packets;

bool dropped(NetworkIdentifier const& network, SubClientId subId, Packet const& packet) {
    return bt::visibility::packets::filterOutbound(network, subId, packet);
}
bool dropped(Player const& viewer, Packet const& packet) {
    return dropped(viewer.getNetworkIdentifier(), viewer.getClientSubId(), packet);
}

} // namespace

int main() {
    ServerPlayer alice;
    ServerPlayer bob;
    ServerPlayer victim;
    ServerPlayer charlie;
    Player aliceAlias;
    alice.uid = {1};
    alice.rid = {11};
    alice.network = {101};
    alice.name = "alice";
    alice.dimension = 7;
    alice.level = nullptr;
    bob.uid = {2};
    bob.rid = {22};
    bob.network = {202};
    bob.name = "bob";
    bob.dimension = 7;
    bob.level = nullptr;
    victim.uid = {300};
    victim.rid = {3000};
    victim.network = {303};
    victim.uuid = {0xAA, 0xBB};
    victim.name = "victim";
    victim.dimension = 7;
    victim.level = nullptr;
    charlie.uid = {4};
    charlie.rid = {44};
    charlie.network = {404};
    charlie.name = "charlie";
    charlie.dimension = 7;
    charlie.level = nullptr;
    aliceAlias.uid = {1};
    aliceAlias.rid = {999};
    aliceAlias.network = {999};
    aliceAlias.level = nullptr;

    Actor mob;
    mob.uid = {100};
    mob.rid = {1000};
    mob.dimension = 7;
    Actor other;
    other.uid = {200};
    other.rid = {2000};
    other.dimension = 7;
    Actor farMob;
    farMob.uid = {600};
    farMob.rid = {6000};
    farMob.dimension = 7;
    Actor crossDim;
    crossDim.uid = {500};
    crossDim.rid = {5000};
    crossDim.dimension = 8;
    Actor item;
    item.uid = {400};
    item.rid = {4000};
    item.dimension = 7;
    item.categories = static_cast<std::uint32_t>(ActorCategory::Item);
    item.type = ActorType::ItemEntity;

    Level level;
    level.players = {&alice, &bob, &victim, &charlie, &aliceAlias};
    level.actors = {&mob, &other, &farMob, &crossDim, &item, &victim, &alice, &bob, &charlie};
    ll::service::testLevel = &level;
    for (auto* actor : level.actors) actor->level = &level;
    for (auto* player : level.players) player->level = &level;

    assert(enable());
    assert(enable());
    {
        // With no hidden state and no restore scope, multicast takes the
        // direct passthrough without scanning recipients.
        TestPacket<MinecraftPacketIds::SetActorData, SetActorDataPacketPayload> p;
        body(p).mId = {2000};
        assert(!needsRecipientFiltering(p));
    }

    // Clearing smoke or an old smoke pair must not reveal a foreign flight.
    {
        TestPacket<MinecraftPacketIds::SetActorData, SetActorDataPacketPayload> p;
        body(p).mId = {2000};
        setFlightHidden(alice, other, true);
        setHidden(alice, other, false);
        clearSmoke();
        assert(dropped(alice, p) && !dropped(bob, p));
        setFlightHidden(alice, other, false);
        assert(!dropped(alice, p));
        detail::removed.clear();
        detail::restored.clear();
    }
    // Self-hide is rejected by pointer and by shared unique ID.
    setHidden(alice, alice, true);
    assert(detail::removed.empty());
    assert(!recipientTracked(alice.network, alice.subId));
    setHidden(alice, aliceAlias, true);
    assert(detail::removed.empty());
    assert(!recipientTracked(alice.network, alice.subId));

    // Explicitly hidden pair is removed once; repeated calls are idempotent.
    setHidden(alice, mob, true);
    assert(detail::removed.size() == 1);
    assert((detail::removed.back() == std::pair<std::int64_t, std::int64_t>{1, 100}));
    assert(recipientTracked(alice.network, alice.subId));
    // Same network identifier on another sub-client stays unaffected.
    assert(!recipientTracked(alice.network, SubClientId::Client2));
    assert(!recipientTracked(bob.network, bob.subId));
    detail::removed.clear();
    setHidden(alice, mob, true);
    assert(detail::removed.empty());

    // Multicast filtering builds one allowed recipient list and preserves
    // ordering and sub-client identity without re-dispatching through hooks.
    {
        std::vector<NetworkIdentifierWithSubId> ids{
            {alice.network, alice.subId},
            {alice.network, SubClientId::Client2},
            {bob.network, bob.subId},
            {charlie.network, charlie.subId},
        };
        TestPacket<MinecraftPacketIds::SetActorData, SetActorDataPacketPayload> p;
        body(p).mId = {1000};
        assert(needsRecipientFiltering(p));
        auto allowed = filterRecipients(ids, p);
        assert(allowed.size() == 3);
        assert(allowed[0].id == ids[1].id && allowed[0].subClientId == ids[1].subClientId);
        assert(allowed[1].id == ids[2].id && allowed[1].subClientId == ids[2].subClientId);
        assert(allowed[2].id == ids[3].id && allowed[2].subClientId == ids[3].subClientId);
        body(p).mId = {2000};
        assert(filterRecipients(ids, p).size() == ids.size());
    }

    // Spawn packets are matched by unique ID even when runtime ID is new/unknown.
    {
        TestPacket<MinecraftPacketIds::AddActor, AddActorPacketPayload> p;
        body(p).mEntityId = {100};
        body(p).mRuntimeId = {9999};
        assert(dropped(alice, p));
        assert(!dropped(alice.network, SubClientId::Client2, p));
    }
    {
        TestPacket<MinecraftPacketIds::AddActor, AddActorPacketPayload> p;
        body(p).mEntityId = {200};
        body(p).mRuntimeId = {2000};
        assert(!dropped(alice, p));
        assert(!dropped(bob, p));
    }
    {
        TestPacket<MinecraftPacketIds::AddItemActor, AddItemActorPacketPayload> p;
        body(p).mId = {100};
        assert(dropped(alice, p));
    }
    {
        TestPacket<MinecraftPacketIds::AddPainting, AddPaintingPacketPayload> p;
        body(p).mRuntimeId = {1000};
        assert(dropped(alice, p));
    }

    // Runtime-ID keyed movement, metadata, equipment, effects and actions.
    {
        TestPacket<MinecraftPacketIds::MoveAbsoluteActor, MoveActorAbsolutePacketPayload> p;
        body(p).mMoveData.mRuntimeId = {1000};
        assert(dropped(alice, p));
        body(p).mMoveData.mRuntimeId = {2000};
        assert(!dropped(alice, p));
        body(p).mMoveData.mRuntimeId = {11};
        assert(!dropped(alice, p));
    }
    {
        TestPacket<MinecraftPacketIds::MoveDeltaActor, MoveActorDeltaPacketPayload> p;
        body(p).mMoveData.mRuntimeId = {1000};
        assert(dropped(alice, p));
    }
    {
        TestPacket<MinecraftPacketIds::MovePlayer, MovePlayerPacketPayload> p;
        body(p).mPlayerID = {1000};
        assert(dropped(alice, p));
    }
    {
        TestPacket<MinecraftPacketIds::SetActorMotion, SetActorMotionPacketPayload> p;
        body(p).mRuntimeId = {1000};
        assert(dropped(alice, p));
    }
    {
        TestPacket<MinecraftPacketIds::MotionPredictionHints, MotionPredictionHintsPacketPayload> p;
        body(p).mRuntimeId = {1000};
        assert(dropped(alice, p));
    }
    {
        TestPacket<MinecraftPacketIds::SetActorData, SetActorDataPacketPayload> p;
        body(p).mId = {1000};
        assert(dropped(alice, p));
    }
    {
        TestPacket<MinecraftPacketIds::UpdateAttributes, UpdateAttributesPacketPayload> p;
        body(p).mRuntimeId = {1000};
        assert(dropped(alice, p));
    }
    {
        TestPacket<MinecraftPacketIds::MobEffect, MobEffectPacketPayload> p;
        body(p).mRuntimeId = {1000};
        assert(dropped(alice, p));
    }
    {
        TestPacket<MinecraftPacketIds::PlayerEquipment, MobEquipmentPacketPayload> p;
        body(p).mRuntimeId = {1000};
        assert(dropped(alice, p));
    }
    {
        TestPacket<MinecraftPacketIds::MobArmorEquipment, MobArmorEquipmentPacketPayload> p;
        body(p).mRuntimeId = {1000};
        assert(dropped(alice, p));
    }
    {
        TestPacket<MinecraftPacketIds::Animate, AnimatePacketPayload> p;
        body(p).mRuntimeId = {1000};
        assert(dropped(alice, p));
    }
    {
        TestPacket<MinecraftPacketIds::ActorEvent, ActorEventPacketPayload> p;
        body(p).mRuntimeId = {1000};
        assert(dropped(alice, p));
    }
    {
        TestPacket<MinecraftPacketIds::PlayerAction, PlayerActionPacketPayload> p;
        body(p).mRuntimeId = {1000};
        assert(dropped(alice, p));
        body(p).mRuntimeId = {11};
        assert(!dropped(alice, p));
    }
    {
        TestPacket<MinecraftPacketIds::Emote, EmotePacketPayload> p;
        body(p).mRuntimeId = {1000};
        assert(dropped(alice, p));
    }
    {
        TestPacket<MinecraftPacketIds::EmoteList, EmoteListPacketPayload> p;
        body(p).mRuntimeId = {1000};
        assert(dropped(alice, p));
    }
    {
        TestPacket<MinecraftPacketIds::AgentAnimation, AgentAnimationPacketPayload> p;
        body(p).mRuntimeId = {1000};
        assert(dropped(alice, p));
    }
    {
        TestPacket<MinecraftPacketIds::ChangeMobProperty, ChangeMobPropertyPacketPayload> p;
        body(p).mActorId = {100};
        assert(dropped(alice, p));
    }
    {
        TestPacket<MinecraftPacketIds::BossEvent, BossEventPacketPayload> p;
        body(p).mBossID = {100};
        assert(dropped(alice, p));
    }
    {
        TestPacket<MinecraftPacketIds::UpdateEquip, UpdateEquipPacketPayload> p;
        body(p).mEntityUniqueID = {100};
        assert(dropped(alice, p));
    }
    {
        TestPacket<MinecraftPacketIds::SpawnParticleEffect, SpawnParticleEffectPacketPayload> p;
        body(p).mActorId = {100};
        assert(dropped(alice, p));
        body(p).mActorId = {200};
        assert(!dropped(alice, p));
    }
    // Hearing remains available for sound localisation: ordinary sounds pass,
    // including sounds attributed to the otherwise hidden target.
    {
        TestPacket<MinecraftPacketIds::LevelSoundEvent, LevelSoundEventPacketPayload> p;
        body(p).mActor = {100};
        assert(!dropped(alice, p));
        body(p).mActor = {200};
        assert(!dropped(alice, p));
    }
    {
        TestPacket<MinecraftPacketIds::SetActorLink, SetActorLinkPacketPayload> p;
        body(p).mLink.A = {100};
        body(p).mLink.B = {200};
        assert(dropped(alice, p));
        body(p).mLink.A = {200};
        body(p).mLink.B = {100};
        assert(dropped(alice, p));
        body(p).mLink.A = {200};
        body(p).mLink.B = {201};
        assert(!dropped(alice, p));
    }
    {
        TestPacket<MinecraftPacketIds::SetPassengerOfBlock, SetPassengerOfBlockPacketPayload> p;
        body(p).mPassenger = {100};
        assert(dropped(alice, p));
    }
    {
        TestPacket<MinecraftPacketIds::TakeItemActor, TakeItemActorPacketPayload> p;
        body(p).mItemId = {1000};
        assert(dropped(alice, p));
        body(p).mItemId = {2000};
        body(p).mActorId = {1000};
        assert(dropped(alice, p));
    }
    {
        TestPacket<MinecraftPacketIds::PlayerLocation, PlayerLocationPacketPayload> p;
        body(p).mId = {100};
        assert(dropped(alice, p));
    }
    {
        TestPacket<MinecraftPacketIds::PlayerUpdateEntityOverridesPacket, PlayerUpdateEntityOverridesPacketPayload> p;
        body(p).mId = {100};
        assert(dropped(alice, p));
    }

    // Removal and unrelated packets pass. Client->server interaction packets
    // (Interact/InventoryTransaction) are intentionally not classified.
    {
        TestPacket<MinecraftPacketIds::RemoveActor, RemoveActorPacketPayload> p;
        body(p).mEntityId = {100};
        assert(!dropped(alice, p));
    }

    // Native tracking table: includes hidden targets still tracked natively,
    // excludes self, cross-dimension, non-mob and non-native/left entries.
    {
        ServerPlayer::NearbyActor exist;
        exist.state = ServerPlayer::NearbyActor::State::Exist;
        alice.mNearbyActors[{100}] = exist; // hidden but natively tracked -> include
        ServerPlayer::NearbyActor didExist;
        didExist.state = ServerPlayer::NearbyActor::State::DidExist;
        alice.mNearbyActors[{200}] = didExist; // no longer tracked -> exclude
        ServerPlayer::NearbyActor unknown;
        alice.mNearbyActors[{600}] = unknown; // not tracked -> exclude
        ServerPlayer::NearbyActor itemEntry;
        itemEntry.state = ServerPlayer::NearbyActor::State::New;
        alice.mNearbyActors[{400}] = itemEntry; // item -> exclude
        ServerPlayer::NearbyActor crossEntry;
        crossEntry.state = ServerPlayer::NearbyActor::State::New;
        alice.mNearbyActors[{500}] = crossEntry; // cross-dimension -> exclude
        ServerPlayer::NearbyActor victimEntry;
        victimEntry.state = ServerPlayer::NearbyActor::State::New;
        alice.mNearbyActors[{300}] = victimEntry; // player -> include
        ServerPlayer::NearbyActor selfEntry;
        selfEntry.state = ServerPlayer::NearbyActor::State::Exist;
        alice.mNearbyActors[{1}] = selfEntry; // self -> exclude
        auto ids = tracked(alice);
        assert(ids.size() == 2);
        bool sawMob = false, sawVictim = false;
        for (auto id : ids) {
            sawMob |= id == 100;
            sawVictim |= id == 300;
        }
        assert(sawMob && sawVictim);
        assert(tracked(aliceAlias).empty());
        ServerPlayer::NearbyActor bobMob;
        bobMob.state = ServerPlayer::NearbyActor::State::Exist;
        bob.mNearbyActors[{100}] = bobMob;
    }

    // Respawn with a new runtime ID: tick sync replaces the runtime mapping.
    mob.rid = {1500};
    syncLevel(level);
    {
        TestPacket<MinecraftPacketIds::MoveAbsoluteActor, MoveActorAbsolutePacketPayload> p;
        body(p).mMoveData.mRuntimeId = {1500};
        assert(dropped(alice, p));
        body(p).mMoveData.mRuntimeId = {1000};
        assert(!dropped(alice, p));
    }

    // Same-tick restore for two viewers plus third-party normal updates. The
    // synchronous restore scope may only restrict this target's armor packet;
    // unrelated packets for other viewers must keep flowing.
    setHidden(bob, mob, true);
    {
        RecipientKey const scopeKey{charlie.network, charlie.subId};
        ScopedRestoreScope scope{scopeKey, mob.rid.rawID};
        {
            std::vector<NetworkIdentifierWithSubId> ids{
                {alice.network, alice.subId},
                {bob.network, bob.subId},
                {charlie.network, charlie.subId},
                {victim.network, victim.subId},
            };
            TestPacket<MinecraftPacketIds::MobArmorEquipment, MobArmorEquipmentPacketPayload> p;
            body(p).mRuntimeId = {1500};
            assert(!dropped(charlie, p));
            assert(dropped(bob, p));
            assert(dropped(victim, p)); // visible third party, target armor restricted to scope viewer
            auto allowed = filterRecipients(ids, p);
            assert(allowed.size() == 1);
            assert(allowed[0].id == charlie.network && allowed[0].subClientId == charlie.subId);
            body(p).mRuntimeId = {2000};
            assert(!dropped(victim, p)); // unrelated armor packet still passes
            assert(filterRecipients(ids, p).size() == ids.size());
        }
        {
            TestPacket<MinecraftPacketIds::SetActorData, SetActorDataPacketPayload> p;
            body(p).mId = {1500};
            assert(!dropped(victim, p)); // target metadata is not the scoped broadcast type
        }
        {
            TestPacket<MinecraftPacketIds::MoveAbsoluteActor, MoveActorAbsolutePacketPayload> p;
            body(p).mMoveData.mRuntimeId = {1500};
            assert(!dropped(victim, p));
        }
        {
            TestPacket<MinecraftPacketIds::LevelSoundEvent, LevelSoundEventPacketPayload> p;
            body(p).mActor = {100};
            assert(!dropped(victim, p));
        }
    }
    {
        TestPacket<MinecraftPacketIds::MobArmorEquipment, MobArmorEquipmentPacketPayload> p;
        body(p).mRuntimeId = {1500};
        assert(!dropped(victim, p)); // no persistent gate after the scope ends
    }
    detail::restored.clear();
    setHidden(alice, mob, false);
    setHidden(bob, mob, false);
    assert(detail::restored.size() == 2);
    assert((detail::restored[0] == std::pair<std::int64_t, std::int64_t>{1, 100}));
    assert((detail::restored[1] == std::pair<std::int64_t, std::int64_t>{2, 100}));
    {
        TestPacket<MinecraftPacketIds::MobArmorEquipment, MobArmorEquipmentPacketPayload> p;
        body(p).mRuntimeId = {1500};
        assert(!dropped(alice, p));
        assert(!dropped(bob, p));
        assert(!dropped(charlie, p)); // third-party normal update survives both restores
    }

    // Player targets are matched by UUID/name even when AddPlayer carries an
    // unknown new runtime ID (untracked respawn).
    detail::removed.clear();
    setHidden(alice, victim, true);
    assert(detail::removed.size() == 1);
    {
        TestPacket<MinecraftPacketIds::AddPlayer, AddPlayerPacketPayload> p;
        body(p).mUuid = {0xAA, 0xBB};
        body(p).mName = "renamed";
        body(p).mRuntimeId = {7777};
        assert(dropped(alice, p));
        body(p).mUuid = {0xCC, 0xDD};
        body(p).mName = "victim";
        assert(dropped(alice, p));
        body(p).mUuid = {0x11, 0x22};
        body(p).mName = "someone";
        assert(!dropped(alice, p));
    }
    victim.rid = {7000};
    syncLevel(level);
    {
        TestPacket<MinecraftPacketIds::MovePlayer, MovePlayerPacketPayload> p;
        body(p).mPlayerID = {7000};
        assert(dropped(alice, p));
    }

    // Restoration preconditions: dead, cross-dimension and no longer natively
    // tracked targets must not receive a restore broadcast.
    setHidden(alice, mob, true);
    mob.alive = false;
    detail::restored.clear();
    setHidden(alice, mob, false);
    assert(detail::restored.empty());
    mob.alive = true;

    setHidden(alice, mob, true);
    detail::restored.clear();
    mob.dimension = 8;
    setHidden(alice, mob, false);
    assert(detail::restored.empty());
    mob.dimension = 7;

    setHidden(alice, mob, true);
    detail::restored.clear();
    alice.mNearbyActors.erase({100});
    setHidden(alice, mob, false);
    assert(detail::restored.empty());
    ServerPlayer::NearbyActor trackAgain;
    trackAgain.state = ServerPlayer::NearbyActor::State::Exist;
    alice.mNearbyActors[{100}] = trackAgain;

    setHidden(alice, mob, true);
    detail::removed.clear();

    // Unhiding restores the pair and lets subsequent packets through.
    detail::restored.clear();
    setHidden(alice, mob, false);
    assert(detail::restored.size() == 1);
    assert((detail::restored.back() == std::pair<std::int64_t, std::int64_t>{1, 100}));
    {
        TestPacket<MinecraftPacketIds::MoveAbsoluteActor, MoveActorAbsolutePacketPayload> p;
        body(p).mMoveData.mRuntimeId = {1500};
        assert(!dropped(alice, p));
    }
    detail::restored.clear();
    setHidden(alice, victim, false);
    assert(detail::restored.size() == 1);
    assert((detail::restored.back() == std::pair<std::int64_t, std::int64_t>{1, 300}));

    // forget() drops mappings without restoration packets.
    setHidden(alice, mob, true);
    detail::removed.clear();
    detail::restored.clear();
    forget(100);
    assert(detail::restored.empty());
    assert(!recipientTracked(alice.network, alice.subId));
    {
        TestPacket<MinecraftPacketIds::SetActorData, SetActorDataPacketPayload> p;
        body(p).mId = {1500};
        assert(!dropped(alice, p));
    }

    // clear() restores every live pair and then clears the cache.
    setHidden(alice, mob, true);
    setHidden(alice, victim, true);
    setHidden(alice, other, true);
    setHidden(bob, mob, true);
    detail::restored.clear();
    clear();
    assert(detail::restored.size() == 3);
    assert(!recipientTracked(alice.network, alice.subId));
    assert(!recipientTracked(bob.network, bob.subId));
    {
        TestPacket<MinecraftPacketIds::SetActorData, SetActorDataPacketPayload> p;
        body(p).mId = {1500};
        assert(!dropped(alice, p));
    }

    // disable() restores hidden pairs, uninstalls hooks and clears state.
    detail::restored.clear();
    setHidden(alice, mob, true);
    detail::restored.clear();
    detail::enabledAtRestore = false;
    disable();
    assert(detail::enabledAtRestore); // restoration runs before hooks and enable state unwind
    assert(detail::restored.size() == 1);
    assert((detail::restored.back() == std::pair<std::int64_t, std::int64_t>{1, 100}));
    {
        TestPacket<MinecraftPacketIds::SetActorData, SetActorDataPacketPayload> p;
        body(p).mId = {1500};
        assert(!dropped(alice, p));
    }
    assert(enable());

    // dispose cleanly
    disable();
    std::puts("PASS: packet visibility per-observer filtering, sub-client isolation, native tracking, respawn, restore and lifecycle");
    return 0;
}
