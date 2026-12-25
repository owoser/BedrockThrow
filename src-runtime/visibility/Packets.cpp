// SPDX-License-Identifier: GPL-3.0-only
#include "Packets.h"

#ifndef BT_PACKET_VISIBILITY_UNIT_TEST
#include "ll/api/event/EventBus.h"
#include "ll/api/event/player/PlayerDisconnectEvent.h"
#include "ll/api/event/world/ServerLevelTickEvent.h"
#include "ll/api/memory/Hook.h"
#include "ll/api/service/Bedrock.h"
#include "mc/common/SubClientId.h"
#include "mc/legacy/ActorRuntimeID.h"
#include "mc/legacy/ActorUniqueID.h"
#include "mc/network/LoopbackPacketSender.h"
#include "mc/network/MinecraftPacketIds.h"
#include "mc/network/MinecraftPackets.h"
#include "mc/network/NetworkIdentifier.h"
#include "mc/network/NetworkIdentifierWithSubId.h"
#include "mc/network/NetworkSystem.h"
#include "mc/network/Packet.h"
#include "mc/network/packet/ActorEventPacketPayload.h"
#include "mc/network/packet/AddActorPacketPayload.h"
#include "mc/network/packet/AddItemActorPacketPayload.h"
#include "mc/network/packet/AddPaintingPacketPayload.h"
#include "mc/network/packet/AddPlayerPacketPayload.h"
#include "mc/network/packet/AgentAnimationPacketPayload.h"
#include "mc/network/packet/AnimatePacketPayload.h"
#include "mc/network/packet/BossEventPacketPayload.h"
#include "mc/network/packet/ChangeMobPropertyPacketPayload.h"
#include "mc/network/packet/EmoteListPacketPayload.h"
#include "mc/network/packet/EmotePacketPayload.h"
#include "mc/network/packet/MobArmorEquipmentPacketPayload.h"
#include "mc/network/packet/MobEffectPacketPayload.h"
#include "mc/network/packet/MobEquipmentPacket.h"
#include "mc/network/packet/MobEquipmentPacketPayload.h"
#include "mc/network/packet/MotionPredictionHintsPacketPayload.h"
#include "mc/network/packet/MoveActorAbsolutePacketPayload.h"
#include "mc/network/packet/MoveActorDeltaPacketPayload.h"
#include "mc/network/packet/MovePlayerPacketPayload.h"
#include "mc/network/packet/PlayerActionPacketPayload.h"
#include "mc/network/packet/PlayerLocationPacketPayload.h"
#include "mc/network/packet/PlayerUpdateEntityOverridesPacketPayload.h"
#include "mc/network/packet/RemoveActorPacket.h"
#include "mc/network/packet/SetActorDataPacket.h"
#include "mc/network/packet/SetActorDataPacketPayload.h"
#include "mc/network/packet/SetActorLinkPacketPayload.h"
#include "mc/network/packet/SetActorMotionPacketPayload.h"
#include "mc/network/packet/SetPassengerOfBlockPacketPayload.h"
#include "mc/network/packet/SpawnParticleEffectPacketPayload.h"
#include "mc/network/packet/TakeItemActorPacketPayload.h"
#include "mc/network/packet/UpdateAttributesPacketPayload.h"
#include "mc/network/packet/UpdateEquipPacketPayload.h"
#include "mc/platform/UUID.h"
#include "mc/server/ServerPlayer.h"
#include "mc/world/ContainerID.h"
#include "mc/world/actor/Actor.h"
#include "mc/world/actor/ActorCategory.h"
#include "mc/world/actor/Mob.h"
#include "mc/world/actor/player/Player.h"
#include "mc/world/actor/state/PropertyComponent.h"
#include "mc/world/level/Level.h"
#endif

#include <algorithm>
#include <atomic>
#include <bitset>
#include <cstdint>
#include <memory>
#include <mutex>
#include <shared_mutex>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace bt::visibility::packets {

namespace detail {
void sendRemoveActor(::Player& viewer, std::int64_t targetUniqueId);
void sendRestoreActor(::Player& viewer, ::Actor& target);
} // namespace detail

namespace {

template <class T>
constexpr decltype(auto) unwrap(T const& value) {
    if constexpr (requires { value.get(); }) {
        return (value.get());
    } else {
        return (value);
    }
}

template <class T>
constexpr decltype(auto) unwrap(T& value) {
    if constexpr (requires { value.get(); }) {
        return (value.get());
    } else {
        return (value);
    }
}

template <class PayloadT>
PayloadT const& payloadOf(::Packet const& packet) {
    return static_cast<PayloadT const&>(static_cast<ll::PayloadPacket<PayloadT> const&>(packet));
}

struct RecipientKey {
    ::NetworkIdentifier network;
    ::SubClientId subId;

    RecipientKey() = delete;
    RecipientKey(::NetworkIdentifier const& net, ::SubClientId sub) : network(net), subId(sub) {}

    bool operator==(RecipientKey const&) const = default;
};

struct RecipientKeyHash {
    std::size_t operator()(RecipientKey const& key) const noexcept {
        auto const base = std::hash<::NetworkIdentifier>{}(key.network);
        auto const sub = static_cast<std::size_t>(static_cast<unsigned char>(key.subId));
        return base ^ (sub * static_cast<std::size_t>(0x9e3779b97f4a7c15ull) + (base << 6) + (base >> 2));
    }
};

struct HiddenTarget {
    std::int64_t uniqueId = 0;
    std::uint64_t runtimeId = 0;
    bool flight = false;
    bool player = false;
    bool hasUuid = false;
    ::mce::UUID uuid{};
    std::string name;
};

struct ViewerState {
    std::int64_t uniqueId = 0;
    std::uint64_t runtimeId = 0;
    std::unordered_map<std::int64_t, HiddenTarget> targets;
    std::unordered_map<std::uint64_t, std::int64_t> byRuntime;
};

struct SyncRestoreState {
    bool active = false;
    RecipientKey const* viewer = nullptr;
    std::uint64_t runtimeId = 0;
};

thread_local SyncRestoreState syncRestore{};

struct ScopedRestoreScope {
    SyncRestoreState previous;

    ScopedRestoreScope(RecipientKey const& recipient, std::uint64_t targetRuntimeId) : previous(syncRestore) {
        syncRestore = SyncRestoreState{true, &recipient, targetRuntimeId};
    }

    ~ScopedRestoreScope() { syncRestore = previous; }

    ScopedRestoreScope(ScopedRestoreScope const&) = delete;
    ScopedRestoreScope& operator=(ScopedRestoreScope const&) = delete;
};

std::shared_mutex cacheMutex;
std::unordered_map<RecipientKey, ViewerState, RecipientKeyHash> viewers;
std::uint64_t hiddenPairs = 0;
std::atomic_bool enabledFlag{false};
std::atomic_bool cacheNonEmpty{false};

template <class UniqueMatch, class RuntimeMatch>
bool packetTargetsActor(::Packet const& packet, UniqueMatch&& uniqueMatch, RuntimeMatch&& runtimeMatch) {
    switch (packet.getId()) {
    case ::MinecraftPacketIds::AddActor: {
        auto const& p = payloadOf<::AddActorPacketPayload>(packet);
        return uniqueMatch(unwrap(p.mEntityId).rawID) || runtimeMatch(unwrap(p.mRuntimeId).rawID);
    }
    case ::MinecraftPacketIds::AddItemActor: {
        auto const& p = payloadOf<::AddItemActorPacketPayload>(packet);
        return uniqueMatch(unwrap(p.mId).rawID) || runtimeMatch(unwrap(p.mRuntimeId).rawID);
    }
    case ::MinecraftPacketIds::AddPainting: {
        auto const& p = payloadOf<::AddPaintingPacketPayload>(packet);
        return uniqueMatch(unwrap(p.mEntityId).rawID) || runtimeMatch(unwrap(p.mRuntimeId).rawID);
    }
    case ::MinecraftPacketIds::AddPlayer: {
        auto const& p = payloadOf<::AddPlayerPacketPayload>(packet);
        return runtimeMatch(unwrap(p.mRuntimeId).rawID);
    }
    case ::MinecraftPacketIds::MoveAbsoluteActor: {
        auto const& p = payloadOf<::MoveActorAbsolutePacketPayload>(packet);
        return runtimeMatch(unwrap(unwrap(p.mMoveData).mRuntimeId).rawID);
    }
    case ::MinecraftPacketIds::MoveDeltaActor: {
        auto const& p = payloadOf<::MoveActorDeltaPacketPayload>(packet);
        return runtimeMatch(unwrap(unwrap(p.mMoveData).mRuntimeId).rawID);
    }
    case ::MinecraftPacketIds::MovePlayer: {
        auto const& p = payloadOf<::MovePlayerPacketPayload>(packet);
        return runtimeMatch(unwrap(p.mPlayerID).rawID);
    }
    case ::MinecraftPacketIds::SetActorMotion: {
        auto const& p = payloadOf<::SetActorMotionPacketPayload>(packet);
        return runtimeMatch(unwrap(p.mRuntimeId).rawID);
    }
    case ::MinecraftPacketIds::MotionPredictionHints: {
        auto const& p = payloadOf<::MotionPredictionHintsPacketPayload>(packet);
        return runtimeMatch(unwrap(p.mRuntimeId).rawID);
    }
    case ::MinecraftPacketIds::SetActorData: {
        auto const& p = payloadOf<::SetActorDataPacketPayload>(packet);
        return runtimeMatch(unwrap(p.mId).rawID);
    }
    case ::MinecraftPacketIds::UpdateAttributes: {
        auto const& p = payloadOf<::UpdateAttributesPacketPayload>(packet);
        return runtimeMatch(unwrap(p.mRuntimeId).rawID);
    }
    case ::MinecraftPacketIds::MobEffect: {
        auto const& p = payloadOf<::MobEffectPacketPayload>(packet);
        return runtimeMatch(unwrap(p.mRuntimeId).rawID);
    }
    case ::MinecraftPacketIds::ChangeMobProperty: {
        auto const& p = payloadOf<::ChangeMobPropertyPacketPayload>(packet);
        return uniqueMatch(unwrap(p.mActorId).rawID);
    }
    case ::MinecraftPacketIds::BossEvent: {
        auto const& p = payloadOf<::BossEventPacketPayload>(packet);
        return uniqueMatch(unwrap(p.mBossID).rawID);
    }
    case ::MinecraftPacketIds::PlayerEquipment: {
        auto const& p = payloadOf<::MobEquipmentPacketPayload>(packet);
        return runtimeMatch(unwrap(p.mRuntimeId).rawID);
    }
    case ::MinecraftPacketIds::MobArmorEquipment: {
        auto const& p = payloadOf<::MobArmorEquipmentPacketPayload>(packet);
        return runtimeMatch(unwrap(p.mRuntimeId).rawID);
    }
    case ::MinecraftPacketIds::UpdateEquip: {
        auto const& p = payloadOf<::UpdateEquipPacketPayload>(packet);
        return uniqueMatch(unwrap(p.mEntityUniqueID).rawID);
    }
    case ::MinecraftPacketIds::Animate: {
        auto const& p = payloadOf<::AnimatePacketPayload>(packet);
        return runtimeMatch(unwrap(p.mRuntimeId).rawID);
    }
    case ::MinecraftPacketIds::ActorEvent: {
        auto const& p = payloadOf<::ActorEventPacketPayload>(packet);
        return runtimeMatch(unwrap(p.mRuntimeId).rawID);
    }
    case ::MinecraftPacketIds::PlayerAction: {
        auto const& p = payloadOf<::PlayerActionPacketPayload>(packet);
        return runtimeMatch(unwrap(p.mRuntimeId).rawID);
    }
    case ::MinecraftPacketIds::Emote: {
        auto const& p = payloadOf<::EmotePacketPayload>(packet);
        return runtimeMatch(unwrap(p.mRuntimeId).rawID);
    }
    case ::MinecraftPacketIds::EmoteList: {
        auto const& p = payloadOf<::EmoteListPacketPayload>(packet);
        return runtimeMatch(unwrap(p.mRuntimeId).rawID);
    }
    case ::MinecraftPacketIds::AgentAnimation: {
        auto const& p = payloadOf<::AgentAnimationPacketPayload>(packet);
        return runtimeMatch(unwrap(p.mRuntimeId).rawID);
    }
    case ::MinecraftPacketIds::SpawnParticleEffect: {
        auto const& p = payloadOf<::SpawnParticleEffectPacketPayload>(packet);
        return uniqueMatch(unwrap(p.mActorId).rawID);
    }
    case ::MinecraftPacketIds::SetActorLink: {
        auto const& p = payloadOf<::SetActorLinkPacketPayload>(packet);
        auto const& link = unwrap(p.mLink);
        return uniqueMatch(unwrap(link.A).rawID) || uniqueMatch(unwrap(link.B).rawID);
    }
    case ::MinecraftPacketIds::SetPassengerOfBlock: {
        auto const& p = payloadOf<::SetPassengerOfBlockPacketPayload>(packet);
        return uniqueMatch(unwrap(p.mPassenger).rawID);
    }
    case ::MinecraftPacketIds::TakeItemActor: {
        auto const& p = payloadOf<::TakeItemActorPacketPayload>(packet);
        return runtimeMatch(unwrap(p.mItemId).rawID) || runtimeMatch(unwrap(p.mActorId).rawID);
    }
    case ::MinecraftPacketIds::PlayerLocation: {
        auto const& p = payloadOf<::PlayerLocationPacketPayload>(packet);
        return uniqueMatch(unwrap(p.mId).rawID);
    }
    case ::MinecraftPacketIds::PlayerUpdateEntityOverridesPacket: {
        auto const& p = payloadOf<::PlayerUpdateEntityOverridesPacketPayload>(packet);
        return uniqueMatch(unwrap(p.mId).rawID);
    }
    default:
        return false;
    }
}

bool hidePlayerIdentity(ViewerState const& viewer, ::mce::UUID const& uuid, std::string const& name) {
    for (auto const& [id, target] : viewer.targets) {
        (void)id;
        if (!target.player) continue;
        if (target.hasUuid && target.uuid == uuid) return true;
        if (!target.name.empty() && target.name == name) return true;
    }
    return false;
}

bool shouldDropLocked(ViewerState const& viewer, ::Packet const& packet) {
    auto hiddenUnique = [&](std::int64_t id) { return viewer.targets.find(id) != viewer.targets.end(); };
    auto hiddenRuntime = [&](std::uint64_t id) {
        return id != 0 && viewer.byRuntime.find(id) != viewer.byRuntime.end();
    };
    if (packetTargetsActor(packet, hiddenUnique, hiddenRuntime)) return true;
    if (packet.getId() == ::MinecraftPacketIds::AddPlayer) {
        auto const& p = payloadOf<::AddPlayerPacketPayload>(packet);
        return hidePlayerIdentity(viewer, unwrap(p.mUuid), unwrap(p.mName));
    }
    return false;
}

bool isScopedArmorRecoveryPacket(::Packet const& packet) {
    if (!syncRestore.active) return false;
    if (packet.getId() != ::MinecraftPacketIds::MobArmorEquipment) return false;
    auto const& p = payloadOf<::MobArmorEquipmentPacketPayload>(packet);
    return unwrap(p.mRuntimeId).rawID == syncRestore.runtimeId;
}

bool nativelyTracked(::Player& viewer, ::Actor& target) {
    auto* serverPlayer = ::ServerPlayer::tryGetFromEntity(viewer.getEntityContext(), false);
    if (!serverPlayer) return false;
    auto const targetId = unwrap(target.getOrCreateUniqueID()).rawID;
    if (targetId == 0) return false;
    auto const& nearby = unwrap(serverPlayer->mNearbyActors);
    auto const it = nearby.find(::ActorUniqueID{targetId});
    if (it == nearby.end()) return false;
    auto const state = unwrap(it->second.state);
    return state == ::ServerPlayer::NearbyActor::State::New || state == ::ServerPlayer::NearbyActor::State::Exist;
}

bool canRestore(::Player& viewer, ::Actor& target) {
    if (&viewer == &target) return false;
    if (viewer.isClientSide() || target.isClientSide() || !target.isInWorld() || !target.isAlive()) return false;
    if (static_cast<int>(viewer.getDimensionId()) != static_cast<int>(target.getDimensionId())) return false;
    auto const viewerId = unwrap(viewer.getOrCreateUniqueID()).rawID;
    auto const targetId = unwrap(target.getOrCreateUniqueID()).rawID;
    if (viewerId != 0 && viewerId == targetId) return false;
    return nativelyTracked(viewer, target);
}

bool filterOutbound(::NetworkIdentifier const& recipient, ::SubClientId subId, ::Packet const& packet) {
    if (!enabledFlag.load(std::memory_order_relaxed)) return false;
    RecipientKey key{recipient, subId};

    if (isScopedArmorRecoveryPacket(packet)) {
        if (key == *syncRestore.viewer) {
            // The restored observer gets the armor packet; keep normal hidden
            // filtering only for any other target still hidden for this viewer.
        } else {
            return true;
        }
    }

    if (!cacheNonEmpty.load(std::memory_order_relaxed)) return false;
    std::shared_lock lock(cacheMutex);
    auto it = viewers.find(key);
    if (it == viewers.end() || it->second.targets.empty()) return false;
    return shouldDropLocked(it->second, packet);
}

[[maybe_unused]] bool recipientTracked(::NetworkIdentifier const& recipient, ::SubClientId subId) {
    if (!enabledFlag.load(std::memory_order_relaxed)) return false;
    if (!cacheNonEmpty.load(std::memory_order_relaxed)) return false;
    RecipientKey key{recipient, subId};
    std::shared_lock lock(cacheMutex);
    auto it = viewers.find(key);
    return it != viewers.end() && !it->second.targets.empty();
}

bool needsRecipientFiltering(::Packet const& packet) {
    if (!enabledFlag.load(std::memory_order_relaxed)) return false;
    return isScopedArmorRecoveryPacket(packet) || cacheNonEmpty.load(std::memory_order_relaxed);
}

std::vector<::NetworkIdentifierWithSubId> filterRecipients(
    ::std::vector<::NetworkIdentifierWithSubId> const& ids,
    ::Packet const& packet
) {
    std::vector<::NetworkIdentifierWithSubId> allowed;
    allowed.reserve(ids.size());
    for (auto const& entry : ids) {
        if (!filterOutbound(entry.id, entry.subClientId, packet)) allowed.push_back(entry);
    }
    return allowed;
}

void refreshEmptyLocked() { cacheNonEmpty.store(hiddenPairs != 0, std::memory_order_relaxed); }

void syncLevel(::Level& level) {
    if (!enabledFlag.load(std::memory_order_relaxed) || !cacheNonEmpty.load(std::memory_order_relaxed)) return;

    struct Entry {
        RecipientKey key;
        std::int64_t uniqueId = 0;
    };
    std::vector<Entry> entries;
    {
        std::shared_lock lock(cacheMutex);
        for (auto const& [key, viewer] : viewers) {
            for (auto const& [uniqueId, target] : viewer.targets) {
                (void)target;
                entries.push_back(Entry{key, uniqueId});
            }
        }
    }
    if (entries.empty()) return;

    struct Update {
        RecipientKey key;
        std::int64_t uniqueId = 0;
        std::uint64_t runtimeId = 0;
        bool alive = false;
        bool player = false;
        bool hasUuid = false;
        ::mce::UUID uuid{};
        std::string name;

        Update(RecipientKey const& keyRef, std::int64_t id) : key(keyRef), uniqueId(id) {}
    };
    std::vector<Update> updates;
    updates.reserve(entries.size());
    for (auto const& entry : entries) {
        Update update{entry.key, entry.uniqueId};
        if (auto* actor = level.fetchEntity(::ActorUniqueID{entry.uniqueId}, false)) {
            update.alive = true;
            update.runtimeId = unwrap(actor->getRuntimeID()).rawID;
            if (actor->isPlayer()) {
                auto& player = static_cast<::Player&>(*actor);
                update.player = true;
                update.uuid = player.getUuid();
                update.hasUuid = update.uuid.a != 0 || update.uuid.b != 0;
                update.name = player.getRealName();
            }
        }
        updates.push_back(std::move(update));
    }

    std::unique_lock lock(cacheMutex);
    for (auto& update : updates) {
        auto viewerIt = viewers.find(update.key);
        if (viewerIt == viewers.end()) continue;
        auto& viewer = viewerIt->second;
        auto targetIt = viewer.targets.find(update.uniqueId);
        if (targetIt == viewer.targets.end()) continue;
        auto& target = targetIt->second;
        if (!update.alive) {
            if (target.runtimeId != 0) {
                auto runtimeIt = viewer.byRuntime.find(target.runtimeId);
                if (runtimeIt != viewer.byRuntime.end() && runtimeIt->second == target.uniqueId) {
                    viewer.byRuntime.erase(runtimeIt);
                }
                target.runtimeId = 0;
            }
            continue;
        }
        if (target.runtimeId != update.runtimeId) {
            if (target.runtimeId != 0) {
                auto runtimeIt = viewer.byRuntime.find(target.runtimeId);
                if (runtimeIt != viewer.byRuntime.end() && runtimeIt->second == target.uniqueId) {
                    viewer.byRuntime.erase(runtimeIt);
                }
            }
            target.runtimeId = update.runtimeId;
            if (update.runtimeId != 0) viewer.byRuntime[update.runtimeId] = target.uniqueId;
        }
        if (update.player) {
            target.player = true;
            target.uuid = update.uuid;
            target.hasUuid = update.hasUuid;
            target.name = std::move(update.name);
        }
    }
}

[[maybe_unused]] void onPlayerDisconnect(::Player& player) {
    RecipientKey key{player.getNetworkIdentifier(), player.getClientSubId()};
    auto const uniqueId = unwrap(player.getOrCreateUniqueID()).rawID;

    std::unique_lock lock(cacheMutex);
    if (auto viewerIt = viewers.find(key); viewerIt != viewers.end()) {
        hiddenPairs -= viewerIt->second.targets.size();
        viewers.erase(viewerIt);
    }
    for (auto it = viewers.begin(); it != viewers.end();) {
        auto& viewer = it->second;
        if (viewer.uniqueId == uniqueId) {
            hiddenPairs -= viewer.targets.size();
            it = viewers.erase(it);
            continue;
        }
        if (auto targetIt = viewer.targets.find(uniqueId); targetIt != viewer.targets.end()) {
            if (targetIt->second.runtimeId != 0) {
                auto runtimeIt = viewer.byRuntime.find(targetIt->second.runtimeId);
                if (runtimeIt != viewer.byRuntime.end() && runtimeIt->second == uniqueId) {
                    viewer.byRuntime.erase(runtimeIt);
                }
            }
            viewer.targets.erase(targetIt);
            if (hiddenPairs) --hiddenPairs;
        }
        for (auto runtimeIt = viewer.byRuntime.begin(); runtimeIt != viewer.byRuntime.end();) {
            if (runtimeIt->second == uniqueId) {
                runtimeIt = viewer.byRuntime.erase(runtimeIt);
            } else {
                ++runtimeIt;
            }
        }
        if (viewer.targets.empty()) {
            it = viewers.erase(it);
        } else {
            ++it;
        }
    }
    refreshEmptyLocked();
}

} // namespace

#ifndef BT_PACKET_VISIBILITY_UNIT_TEST

namespace detail {

void sendRemoveActor(::Player& viewer, std::int64_t targetUniqueId) {
    auto raw = ::MinecraftPackets::createPacket(::MinecraftPacketIds::RemoveActor);
    if (!raw) return;
    auto* packet = static_cast<::RemoveActorPacket*>(raw.get());
    unwrap(packet->mEntityId) = ::ActorUniqueID{targetUniqueId};
    raw->sendTo(viewer);
}

void sendRestoreActor(::Player& viewer, ::Actor& target) {
    if (!canRestore(viewer, target)) return;

    RecipientKey const viewerKey{viewer.getNetworkIdentifier(), viewer.getClientSubId()};
    auto const runtimeId = unwrap(target.getRuntimeID()).rawID;

    if (auto spawn = target.tryCreateAddActorPacket()) {
        spawn->sendTo(viewer);
    }

    auto property = target.getEntityContext().tryGetComponent<::PropertyComponent>();
    ::SetActorDataPacket dataPacket{
        target.getRuntimeID(), unwrap(target.mEntityData), property.as_ptr(), std::uint64_t{0}, true};
    dataPacket.sendTo(viewer);

    int selectedSlot = 0;
    if (target.isPlayer()) {
        selectedSlot = static_cast<::Player const&>(target).getSelectedItemSlot();
    }
    ::MobEquipmentPacket mainHand{
        target.getRuntimeID(), target.getCarriedItem(), selectedSlot, selectedSlot, ::ContainerID::Inventory};
    mainHand.sendTo(viewer);
    ::MobEquipmentPacket offHand{
        target.getRuntimeID(), target.getOffhandSlot(), 0, 0, ::ContainerID::Offhand};
    offHand.sendTo(viewer);

    if (target.isPlayer() || target.hasCategory(::ActorCategory::Mob)) {
        ScopedRestoreScope scope{viewerKey, runtimeId};
        static_cast<::Mob&>(target).sendArmor(::std::bitset<5>{0x1F});
    }
}

} // namespace detail

namespace {

LL_TYPE_INSTANCE_HOOK(
    PacketVisibilityNetSend,
    ll::memory::HookPriority::Normal,
    ::NetworkSystem,
    &::NetworkSystem::send,
    void,
    ::NetworkIdentifier const& id,
    ::Packet const& packet,
    ::SubClientId recipientSubId
) {
    if (filterOutbound(id, recipientSubId, packet)) return;
    origin(id, packet, recipientSubId);
}

LL_TYPE_INSTANCE_HOOK(
    PacketVisibilitySendToClients,
    ll::memory::HookPriority::Normal,
    ::LoopbackPacketSender,
    &::LoopbackPacketSender::$sendToClients,
    void,
    ::std::vector<::NetworkIdentifierWithSubId> const& ids,
    ::Packet const& packet
) {
    if (!needsRecipientFiltering(packet)) {
        origin(ids, packet);
        return;
    }
    auto allowed = filterRecipients(ids, packet);
    if (allowed.empty()) return;
    if (allowed.size() == ids.size()) {
        origin(ids, packet);
        return;
    }
    origin(allowed, packet);
}

ll::event::ListenerPtr tickListener;
ll::event::ListenerPtr disconnectListener;
bool hooksInstalled = false;

} // namespace

bool enable() {
    if (enabledFlag.load(std::memory_order_acquire)) return true;
    if (PacketVisibilityNetSend::hook() != 0) return false;
    if (PacketVisibilitySendToClients::hook() != 0) {
        PacketVisibilityNetSend::unhook();
        return false;
    }

    auto& bus = ll::event::EventBus::getInstance();
    tickListener = bus.emplaceListener<ll::event::ServerLevelTickEvent>([](ll::event::ServerLevelTickEvent& event) {
        syncLevel(event.level());
    });
    disconnectListener =
        bus.emplaceListener<ll::event::PlayerDisconnectEvent>([](ll::event::PlayerDisconnectEvent& event) {
            onPlayerDisconnect(event.self());
        });
    if (!tickListener || !disconnectListener) {
        if (tickListener) bus.removeListener(tickListener);
        tickListener.reset();
        if (disconnectListener) bus.removeListener(disconnectListener);
        disconnectListener.reset();
        PacketVisibilitySendToClients::unhook();
        PacketVisibilityNetSend::unhook();
        return false;
    }
    hooksInstalled = true;
    enabledFlag.store(true, std::memory_order_release);
    return true;
}

void disable() {
    if (hooksInstalled) {
        auto& bus = ll::event::EventBus::getInstance();
        if (tickListener) bus.removeListener(tickListener);
        tickListener.reset();
        if (disconnectListener) bus.removeListener(disconnectListener);
        disconnectListener.reset();
        // Restore while packet hooks are still active so per-viewer restores
        // never broadcast to other clients.
        clear();
        PacketVisibilitySendToClients::unhook();
        PacketVisibilityNetSend::unhook();
        hooksInstalled = false;
    } else {
        clear();
    }
    enabledFlag.store(false, std::memory_order_release);
}

#else // BT_PACKET_VISIBILITY_UNIT_TEST

bool enable() {
    enabledFlag.store(true, std::memory_order_release);
    return true;
}

void disable() {
    clear();
    enabledFlag.store(false, std::memory_order_release);
}

#endif

static void updateHidden(::Player& viewer, ::Actor& target, bool hidden, bool flight) {
    if (&viewer == &target) return;
    auto const viewerUniqueId = unwrap(viewer.getOrCreateUniqueID()).rawID;
    auto const targetUniqueId = unwrap(target.getOrCreateUniqueID()).rawID;
    if (viewerUniqueId != 0 && viewerUniqueId == targetUniqueId) return;

    RecipientKey key{viewer.getNetworkIdentifier(), viewer.getClientSubId()};
    auto const targetRuntimeId = unwrap(target.getRuntimeID()).rawID;

    if (!hidden) {
        bool wasHidden = false;
        bool viewerMatches = false;
        {
            std::unique_lock lock(cacheMutex);
            if (auto viewerIt = viewers.find(key); viewerIt != viewers.end()) {
                auto& state = viewerIt->second;
                viewerMatches = state.uniqueId == 0 || state.uniqueId == viewerUniqueId;
                if (auto targetIt = state.targets.find(targetUniqueId); targetIt != state.targets.end()) {
                    if (targetIt->second.flight != flight) return;
                    if (targetIt->second.runtimeId != 0) {
                        auto runtimeIt = state.byRuntime.find(targetIt->second.runtimeId);
                        if (runtimeIt != state.byRuntime.end() && runtimeIt->second == targetUniqueId) {
                            state.byRuntime.erase(runtimeIt);
                        }
                    }
                    state.targets.erase(targetIt);
                    wasHidden = true;
                    if (hiddenPairs) --hiddenPairs;
                }
                for (auto runtimeIt = state.byRuntime.begin(); runtimeIt != state.byRuntime.end();) {
                    if (runtimeIt->second == targetUniqueId) {
                        runtimeIt = state.byRuntime.erase(runtimeIt);
                    } else {
                        ++runtimeIt;
                    }
                }
                if (state.targets.empty()) viewers.erase(viewerIt);
            }
            refreshEmptyLocked();
        }
        if (wasHidden && viewerMatches &&
            viewer.getNetworkIdentifier() == key.network && viewer.getClientSubId() == key.subId &&
            canRestore(viewer, target)) {
            detail::sendRestoreActor(viewer, target);
        }
        return;
    }

    HiddenTarget info;
    info.flight = flight;
    info.uniqueId = targetUniqueId;
    info.runtimeId = targetRuntimeId;
    if (target.isPlayer()) {
        auto& player = static_cast<::Player&>(target);
        info.player = true;
        info.uuid = player.getUuid();
        info.hasUuid = info.uuid.a != 0 || info.uuid.b != 0;
        info.name = player.getRealName();
    }

    bool sendRemove = false;
    {
        std::unique_lock lock(cacheMutex);
        auto& state = viewers[key];
        if (state.uniqueId == 0) {
            state.uniqueId = viewerUniqueId;
            state.runtimeId = unwrap(viewer.getRuntimeID()).rawID;
        }
        if (auto targetIt = state.targets.find(targetUniqueId); targetIt != state.targets.end()) {
            if (flight) targetIt->second.flight = true;
            if (targetIt->second.runtimeId != targetRuntimeId) {
                if (targetIt->second.runtimeId != 0) {
                    auto runtimeIt = state.byRuntime.find(targetIt->second.runtimeId);
                    if (runtimeIt != state.byRuntime.end() && runtimeIt->second == targetUniqueId) {
                        state.byRuntime.erase(runtimeIt);
                    }
                }
                targetIt->second.runtimeId = targetRuntimeId;
                if (targetRuntimeId != 0) state.byRuntime[targetRuntimeId] = targetUniqueId;
                sendRemove = true;
            }
            if (info.player) {
                targetIt->second.player = true;
                targetIt->second.uuid = info.uuid;
                targetIt->second.hasUuid = info.hasUuid;
                targetIt->second.name = std::move(info.name);
            }
        } else {
            state.targets.emplace(targetUniqueId, std::move(info));
            if (targetRuntimeId != 0) state.byRuntime[targetRuntimeId] = targetUniqueId;
            ++hiddenPairs;
            sendRemove = true;
        }
        refreshEmptyLocked();
    }
    if (sendRemove) detail::sendRemoveActor(viewer, targetUniqueId);
}

void setHidden(::Player& viewer, ::Actor& target, bool hidden) {
    updateHidden(viewer, target, hidden, false);
}
void setFlightHidden(::Player& viewer, ::Actor& target, bool hidden) {
    updateHidden(viewer, target, hidden, true);
}

void forget(std::int64_t actorId) {
    if (actorId == 0) return;
    std::unique_lock lock(cacheMutex);
    for (auto viewerIt = viewers.begin(); viewerIt != viewers.end();) {
        auto& state = viewerIt->second;
        if (state.uniqueId == actorId) {
            hiddenPairs -= state.targets.size();
            viewerIt = viewers.erase(viewerIt);
            continue;
        }
        if (auto targetIt = state.targets.find(actorId); targetIt != state.targets.end()) {
            if (targetIt->second.runtimeId != 0) {
                auto runtimeIt = state.byRuntime.find(targetIt->second.runtimeId);
                if (runtimeIt != state.byRuntime.end() && runtimeIt->second == actorId) {
                    state.byRuntime.erase(runtimeIt);
                }
            }
            state.targets.erase(targetIt);
            if (hiddenPairs) --hiddenPairs;
        }
        for (auto runtimeIt = state.byRuntime.begin(); runtimeIt != state.byRuntime.end();) {
            if (runtimeIt->second == actorId) {
                runtimeIt = state.byRuntime.erase(runtimeIt);
            } else {
                ++runtimeIt;
            }
        }
        if (state.targets.empty()) {
            viewerIt = viewers.erase(viewerIt);
        } else {
            ++viewerIt;
        }
    }
    refreshEmptyLocked();
}

static void restoreHidden(bool keepFlights) {
    std::unordered_map<RecipientKey, ViewerState, RecipientKeyHash> snapshot;
    {
        std::unique_lock lock(cacheMutex);
        if (!keepFlights) {
            snapshot.swap(viewers);
            hiddenPairs = 0;
        } else {
            for (auto& [key, state] : viewers) {
                std::erase_if(state.targets, [&](auto const& entry) {
                    auto const& [id, target] = entry;
                    if (target.flight) return false;
                    auto& restore = snapshot[key];
                    restore.uniqueId = state.uniqueId;
                    restore.targets.emplace(id, target);
                    state.byRuntime.erase(target.runtimeId);
                    --hiddenPairs;
                    return true;
                });
            }
            std::erase_if(viewers, [](auto const& entry) { return entry.second.targets.empty(); });
        }
        refreshEmptyLocked();
    }
    if (snapshot.empty()) return;

    if (auto level = ll::service::getLevel()) {
        for (auto const& [key, state] : snapshot) {
            ::Player* viewer = nullptr;
            level->forEachPlayer([&](::Player& player) -> bool {
                if (player.getNetworkIdentifier() == key.network && player.getClientSubId() == key.subId &&
                    (state.uniqueId == 0 || unwrap(player.getOrCreateUniqueID()).rawID == state.uniqueId)) {
                    viewer = &player;
                    return false;
                }
                return true;
            });
            if (!viewer) continue;
            for (auto const& [uniqueId, target] : state.targets) {
                (void)target;
                if (auto* actor = level->fetchEntity(::ActorUniqueID{uniqueId}, false)) {
                    if (canRestore(*viewer, *actor)) detail::sendRestoreActor(*viewer, *actor);
                }
            }
        }
    }
}

void clear() { restoreHidden(false); }
void clearSmoke() { restoreHidden(true); }

std::vector<std::int64_t> tracked(::Player& viewer) {
    std::vector<std::int64_t> result;
    if (viewer.isClientSide()) return result;
    auto* serverPlayer = ::ServerPlayer::tryGetFromEntity(viewer.getEntityContext(), false);
    if (!serverPlayer) return result;

    auto const viewerUniqueId = unwrap(viewer.getOrCreateUniqueID()).rawID;
    auto const viewerDimension = static_cast<int>(viewer.getDimensionId());
    auto const& nearby = unwrap(serverPlayer->mNearbyActors);
    if (nearby.empty()) return result;

    auto& level = viewer.getLevel();
    result.reserve(nearby.size());
    for (auto const& [uniqueId, entry] : nearby) {
        auto const state = unwrap(entry.state);
        if (state != ::ServerPlayer::NearbyActor::State::New &&
            state != ::ServerPlayer::NearbyActor::State::Exist) {
            continue;
        }
        if (uniqueId.rawID == 0 || uniqueId.rawID == viewerUniqueId) continue;
        auto* actor = level.fetchEntity(uniqueId, false);
        if (!actor || actor->isClientSide() || !actor->isInWorld() || !actor->isAlive()) continue;
        if (static_cast<int>(actor->getDimensionId()) != viewerDimension) continue;
        if (!actor->isPlayer() && !actor->hasCategory(::ActorCategory::Mob)) continue;
        result.push_back(uniqueId.rawID);
    }
    return result;
}

} // namespace bt::visibility::packets
