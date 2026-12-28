// SPDX-License-Identifier: GPL-3.0-only
#include "LoaderVersion.h"
#include "protocol/Input.h"
#include "protocol/Settings.h"
#include "protocol/BottlePose.h"
#include "pack/Host.h"
#include <nlohmann/json.hpp>
#include "pack/Registry.h"
#include "state/Action.h"
#include "state/Bottle.h"
#include "state/FirePrefs.h"
#include "state/Presentation.h"
#include "state/RingSwing.h"
#include "Audio.h"
#include "ClientLifecycle.h"
#include "ClientWorld.h"
#include "FireView.h"
#include "FlashView.h"
#include "SmokeView.h"
#include "SmokePolicy.h"
#include "LocalPrefs.h"
#include "../ui/Overlay.h"
#include "Foley.h"
#include "ll/api/event/EventBus.h"
#include "ll/api/event/client/ClientCancelJoinLevelEvent.h"
#include "ll/api/event/client/ClientExitLevelEvent.h"
#include "ll/api/event/client/ClientJoinLevelEvent.h"
#include "ll/api/event/client/ClientStartJoinLevelEvent.h"
#include "ll/api/event/input/KeyInputEvent.h"
#include "ll/api/event/input/MouseInputEvent.h"
#include "ll/api/event/world/ClientLevelTickEvent.h"
#include "ll/api/memory/Hook.h"
#include "ll/api/mod/NativeMod.h"
#include "ll/api/mod/RegisterHelper.h"
#include "ll/api/service/TargetedBedrock.h"
#include "mc/client/game/ClientInstance.h"
#include "mc/client/game/MinecraftGame.h"
#include "mc/client/model/models/DataDrivenModel.h"
#include "mc/client/network/LegacyClientNetworkHandler.h"
#include "mc/client/player/LocalPlayer.h"
#include "mc/deps/input/MouseAction.h"
#include "mc/network/ClientNetworkSystem.h"
#include "mc/network/NetworkIdentifier.h"
#include "mc/network/packet/AddActorPacket.h"
#include "mc/util/MolangScriptArg.h"
#include "mc/util/Timer.h"
#include "mc/client/renderer/actor/v2/DataDrivenRendererV2.h"
#include "mc/deps/minecraft_renderer/game/ShadowContext.h"
#include "mc/world/actor/player/PlayerInventory.h"
#include "mc/world/item/ItemStack.h"
#include "mc/world/level/Level.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdlib>
#include <mutex>
#include <optional>
#include <string>
#include <unordered_map>
#include <Windows.h>

namespace bt {
bool startIntegrated();
void stopIntegrated();
namespace {
std::atomic_bool focused = true, focusInterrupted = false, menuKeyDown = false;
void display(float alpha);
bool defer(PlayerInventory&, int);
// Limit deferral to a local HUD keyboard/wheel intent on the input thread.
// Network inventory updates, containers and the integrated server pass through.
thread_local uint64_t hotbarIntent = 0;

bool debugEnabled() {
    static bool const enabled = [] {
        char* value = nullptr;
        if (_dupenv_s(&value, nullptr, "BT_SMOKE_DEBUG") != 0) return false;
        bool result = value && *value && *value != '0';
        std::free(value);
        return result;
    }();
    return enabled;
}

char const* networkType(NetworkIdentifier const& id) noexcept {
    switch (id.mType) {
    case NetworkIdentifier::Type::RakNet: return "raknet";
    case NetworkIdentifier::Type::Address: return "address";
    case NetworkIdentifier::Type::Address6: return "address6";
    case NetworkIdentifier::Type::NetherNet: return "nether";
    case NetworkIdentifier::Type::Invalid: return "invalid";
    default: return "unknown";
    }
}

char const* phaseName(clientlifecycle::Phase phase) noexcept {
    switch (phase) {
    case clientlifecycle::Phase::Idle: return "idle";
    case clientlifecycle::Phase::Joining: return "joining";
    case clientlifecycle::Phase::InLevel: return "in_level";
    default: return "unknown";
    }
}

char const* greetingName(clientlifecycle::Greeting greeting) noexcept {
    switch (greeting) {
    case clientlifecycle::Greeting::Rejected: return "rejected";
    case clientlifecycle::Greeting::Staged: return "staged";
    case clientlifecycle::Greeting::Duplicate: return "duplicate";
    case clientlifecycle::Greeting::Renewed: return "renewed";
    default: return "unknown";
    }
}

char const* greetingReasonName(clientlifecycle::GreetingReason reason) noexcept {
    switch (reason) {
    case clientlifecycle::GreetingReason::None: return "none";
    case clientlifecycle::GreetingReason::NoSerial: return "no_serial";
    case clientlifecycle::GreetingReason::Idle: return "idle";
    case clientlifecycle::GreetingReason::WrongRequest: return "wrong_request";
    case clientlifecycle::GreetingReason::Retired: return "retired";
    case clientlifecycle::GreetingReason::WrongSource: return "wrong_source";
    case clientlifecycle::GreetingReason::Superseded: return "superseded";
    default: return "unknown";
    }
}

char const* packStatusName(pack::ReceiveStatus status) noexcept {
    switch (status) {
    case pack::ReceiveStatus::Published: return "published";
    case pack::ReceiveStatus::Stale: return "stale_revision";
    case pack::ReceiveStatus::Invalid: return "invalid_catalog";
    case pack::ReceiveStatus::Incomplete: return "incomplete_catalog";
    default: return "unknown";
    }
}

char const* packetStatusName(clientlifecycle::PacketStatus status) noexcept {
    switch (status) {
    case clientlifecycle::PacketStatus::AcceptedActive: return "accepted_active";
    case clientlifecycle::PacketStatus::AcceptedPending: return "accepted_pending";
    case clientlifecycle::PacketStatus::NoSerial: return "no_serial";
    case clientlifecycle::PacketStatus::Idle: return "idle";
    case clientlifecycle::PacketStatus::Retired: return "retired";
    case clientlifecycle::PacketStatus::WrongSource: return "wrong_source";
    case clientlifecycle::PacketStatus::WrongSession: return "wrong_session";
    case clientlifecycle::PacketStatus::NoCandidate: return "no_candidate";
    default: return "unknown";
    }
}

char const* opName(Op op) noexcept {
    switch (op) {
    case Op::Begin: return "begin";
    case Op::Arm: return "arm";
    case Op::Release: return "release";
    case Op::Cancel: return "cancel";
    default: return "unknown";
    }
}

struct DebugRate {
    std::atomic<uint64_t> next{0};
    bool ready(uint64_t now, uint64_t gap) noexcept {
        auto expected = next.load(std::memory_order_relaxed);
        if (expected && now < expected) return false;
        return next.compare_exchange_strong(expected, now + gap, std::memory_order_relaxed);
    }
};

// Main-thread diagnostic only. Never used for handshake activation.
std::optional<NetworkIdentifier> localNetworkForDebug() {
    auto ci = ll::service::getClientInstance();
    if (!ci) return std::nullopt;
    return ci->getClientNetworkSystem().tryGetLocalNetworkId();
}

std::size_t catalogItems() {
    auto catalog = pack::view();
    return catalog ? catalog->items.size() : 0;
}

Rules effectiveRules(Rules global, pack::Item const& def) {
    Rules result = def.rules;
    for (auto field : rule::fields)
        if (field.page == rule::General || field.page == rule::Debug) result[field.key] = global[field.key];
    return result;
}
struct Chosen {
    std::shared_ptr<pack::Catalog const> catalog;
    pack::Item const* item = nullptr;
    Rules rules{};
    explicit operator bool() const { return item != nullptr; }
};
Chosen choose(Player& p, Rules const& global) {
    Chosen result;
    result.catalog = pack::view();
    auto const& stack = p.getSelectedItem();
    if (!result.catalog || stack.isNull()) return result;
    result.item = pack::find(*result.catalog, stack.getTypeName());
    if (result.item) result.rules = effectiveRules(global, *result.item);
    return result;
}
pack::Item const* findFlight(pack::Catalog const& catalog, std::string_view name) {
    for (auto const& item : catalog.items)
        if (item.flight == name) return &item;
    return nullptr;
}
bool canCook(pack::Item const& def, Rules const& rules) {
    auto trigger = def.trigger.empty() ? (def.kind == Bottle ? "impact" : "timer") : def.trigger;
    return trigger == "timer" && rules.canCook(def.kind);
}
float lightNumber(nlohmann::json const& j, char const* key, float fallback) {
    if (!j.is_object()) return fallback;
    auto it = j.find(key);
    if (it == j.end() || !it->is_number()) return fallback;
    float value = it->get<float>();
    return std::isfinite(value) ? value : fallback;
}
int lightLevel(pack::Item const& def, Rules const&, float pose, float cancel, bool flight) {
    auto const& effects = def.effects;
    if (!effects.is_object() || effects.empty()) {
        if (def.kind != Bottle) return 0;
        return flight ? wickLevel : int(bottleLight(pose, cancel));
    }
    auto it = effects.find("light");
    if (it == effects.end() || it->is_null() || (it->is_boolean() && !it->get<bool>())) return 0;
    float high = wickLevel, low = lighterLevel;
    float offAt = .25f, highAt = .365f, cancelOff = .59f;
    if (it->is_number()) {
        high = low = it->get<float>();
    } else if (it->is_object()) {
        high = lightNumber(*it, "level", lightNumber(*it, "high", lightNumber(*it, "intensity", high)));
        low = lightNumber(*it, "low", lightNumber(*it, "lowLevel", std::min(high, low)));
        offAt = lightNumber(*it, "lowAt", offAt);
        highAt = lightNumber(*it, "highAt", highAt);
        cancelOff = lightNumber(*it, "cancelAt", cancelOff);
        if (auto levels = it->find("levels"); levels != it->end() && levels->is_array() && levels->size() >= 3) {
            if ((*levels)[1].is_number()) low = (*levels)[1].get<float>();
            if ((*levels)[2].is_number()) high = (*levels)[2].get<float>();
        }
        if (flight) high = lightNumber(*it, "flight", high);
    }
    if (flight) return std::clamp(int(std::lround(high)), 0, 15);
    if (pose >= 1.f || cancel < 0.f || cancel >= cancelOff) return 0;
    if (pose >= highAt) return std::clamp(int(std::lround(high)), 0, 15);
    if (pose >= offAt) return std::clamp(int(std::lround(low)), 0, 15);
    return 0;
}
std::string soundOverride(pack::Item const* def, audio::Cue cue) { return def ? foley::event(*def, cue) : std::string{}; }

// Render-only stacks never enter the inventory, hand queries, HUD or outgoing packets.
// Keep a shared reference through both native passes, even if the world unloads.
struct HandVisual {
    uint32_t action;
    std::string id;
    std::shared_ptr<ItemStack> stack;
};
std::mutex handLock;
std::unordered_map<ActorUniqueID, HandVisual> hands;
std::atomic_bool anyHands = false;
void clearHands() {
    std::lock_guard guard(handLock);
    hands.clear();
    anyHands = false;
}
void showHand(ActorUniqueID owner, uint32_t action, std::string const& id, bool visible) {
    if (!visible && !anyHands) return;
    std::lock_guard guard(handLock);
    if (visible) {
        auto it = hands.find(owner);
        if (it != hands.end() && it->second.action == action && it->second.id == id) return;
        auto stack = std::make_shared<ItemStack>();
        stack->reinit(id, 1, 0);
        if (stack->isNull()) return;
        hands.insert_or_assign(owner, HandVisual{action, id, std::move(stack)});
    } else {
        hands.erase(owner);
    }
    anyHands = !hands.empty();
}
std::shared_ptr<ItemStack const> handFor(Actor& actor, AttachableSlotIndex slot, ItemStack const& item) {
    if (!anyHands || slot != AttachableSlotIndex::CarriedItem || !item.isNull() || !actor.isPlayer()) return {};
    auto id = actor.getOrCreateUniqueID();
    std::lock_guard guard(handLock);
    auto it = hands.find(id);
    return it == hands.end() ? nullptr : it->second.stack;
}
// V2 extracts equipment directly from inventory. Only affected actors need the
// regular attachable pass, which accepts the presentation-only main hand.
LL_TYPE_INSTANCE_HOOK(HandPass, ll::memory::HookPriority::Normal, DataDrivenRendererV2,
                      &DataDrivenRendererV2::tryAddActor, bool, Actor& actor,
                      std::shared_ptr<ActorRenderer> const& renderer, ShadowContext shadow) {
    if (anyHands && actor.isPlayer()) {
        auto owner = actor.getOrCreateUniqueID();
        std::lock_guard guard(handLock);
        if (hands.contains(owner)) return false;
    }
    return origin(actor, renderer, shadow);
}
LL_TYPE_INSTANCE_HOOK(SetupHand, ll::memory::HookPriority::Normal, DataDrivenModel,
                      &DataDrivenModel::setupAttachable, void, ItemStack const& item,
                      AttachableSlotIndex const& slot, RenderParams& params, Actor& actor) {
    auto hand = handFor(actor, slot, item);
    origin(hand ? *hand : item, slot, params, actor);
}
LL_TYPE_INSTANCE_HOOK(RenderHand, ll::memory::HookPriority::Normal, DataDrivenModel,
                      &DataDrivenModel::renderAttachable, void, ItemStack const& item,
                      AttachableSlotIndex const& slot, RenderParams& params, Actor& actor) {
    auto hand = handFor(actor, slot, item);
    origin(hand ? *hand : item, slot, params, actor);
}

LL_TYPE_INSTANCE_HOOK(Hotbar, ll::memory::HookPriority::Normal, PlayerInventory, &PlayerInventory::selectSlot,
                      bool, int slot, ContainerID container) {
    if (container == ContainerID::Inventory && slot >= 0 && slot < 9 && hotbarIntent && millis() <= hotbarIntent &&
        defer(*this, slot))
        return false;
    return origin(slot, container);
}
LL_TYPE_INSTANCE_HOOK(Graphics, ll::memory::HookPriority::Normal, MinecraftGame, &MinecraftGame::updateGraphics,
                      void, Bedrock::NotNullNonOwnerPtr<IClientInstance> const& ci, Timer const& timer) {
    display(timer.mAlpha);
    origin(ci, timer);
}
LL_TYPE_INSTANCE_HOOK(FocusLost, ll::memory::HookPriority::Normal, MinecraftGame, &MinecraftGame::$onAppFocusLost,
                      void) {
    focused = false;
    focusInterrupted = true;
    menuKeyDown.store(false, std::memory_order_relaxed);
    origin();
}
LL_TYPE_INSTANCE_HOOK(FocusGained, ll::memory::HookPriority::Normal, MinecraftGame,
                      &MinecraftGame::$onAppFocusGained, void) {
    origin();
    focused = true;
}
bool playable(IClientInstance& ci) {
    return !overlay::capturesInput() && inWorldInput(focused, ci.isInGameInputEnabled(), ci.getMouseGrabbed(),
                                                     ci.isShowingMenu(), ci.getTopScreenName());
}
struct PendingFlight {
    ActorUniqueID id;
    pack::Item item;
};
// Queue only known BT flight IDs and immutable item definitions, never actor pointers.
std::mutex spawnMutex;
std::vector<PendingFlight> pendingSpawns;
using SpawnHandler = void (LegacyClientNetworkHandler::*)(NetworkIdentifier const&, AddActorPacket const&);
LL_TYPE_INSTANCE_HOOK(ObserveFlight, ll::memory::HookPriority::Normal, LegacyClientNetworkHandler,
                      static_cast<SpawnHandler>(&LegacyClientNetworkHandler::$handle), void,
                      NetworkIdentifier const& source, AddActorPacket const& pkt) {
    origin(source, pkt);
    auto catalog = pack::view();
    if (!catalog) return;
    auto const& name = pkt.mActorType.get();
    if (auto* item = findFlight(*catalog, name)) {
        std::lock_guard guard(spawnMutex);
        if (pendingSpawns.size() < 256) pendingSpawns.push_back({pkt.mEntityId.get(), *item});
    }
}
struct FlightSample {
    Vec3 pos;
    Vec2 rotation;
    bool ready = false;
};
struct FlightTrack {
    FlightSample sample;
    pack::Item item;
};
} // namespace
class Client {
    ll::event::ListenerPtr mouse, key, exit, tick, startJoin, joined, cancelJoin;
    Input current;
    std::mutex lock;
    Rules rules, heldRules;
    pack::Item heldItem;
    std::string itemId;
    Kind kind = Unknown;
    std::atomic<unsigned> preferences{'B' + 256 + 512 + visual::defaults};
    unsigned appliedPreferences = 0;
    bool hasAppliedPreferences = false;
    clientlifecycle::SerializedState<NetworkIdentifier> lifecycle;
    clientlifecycle::CatalogSync catalogSync;
    std::atomic<std::uint32_t> viewSession{0};
    std::atomic<std::uint32_t> joinRequest{0};
    std::atomic<std::uint32_t> requestCounter{0};
    std::atomic<std::uint64_t> ackRetryAt{0};
    std::mutex handshakeLock;
    std::mutex viewLock;
    clientlifecycle::AckWindow ackWindow;
    DebugRate debugGreetingRate, debugJoinRate, debugPromoteRate, debugSettingsRate, debugResyncRate,
        debugClickRate, debugActionRate;
    std::uint32_t nextJoinRequest() {
        for (int i = 0; i < 2; ++i) {
            auto value = requestCounter.fetch_add(1, std::memory_order_relaxed) + 1;
            if (value) return value;
        }
        requestCounter.store(1, std::memory_order_relaxed);
        return 1;
    }
    void resetWorldState() {
        readyAt = 0;
        creativeEditor = false;
        {
            std::lock_guard guard(lock);
            rules = {};
            pending.clear();
            observers.clear();
            poseSerials.clear();
            clearHands();
            cancelAt = 0;
        }
        {
            std::lock_guard viewGuard(viewLock);
            viewSession.store(0, std::memory_order_relaxed);
            catalogSync.reset();
            pack::clearView();
            applySmokeRules();
        }
        fireview::clear();
        smokeview::clear();
        flashview::clear();
        overlay::leave();
        clearFlights();
        audio::clear();
        switchTo = previousSlot = -1;
        previousKind = Unknown;
        previousId.clear();
        itemId.clear();
        heldItem = {};
        hotbarIntent = 0;
        equipped = false;
        menuKeyDown.store(false, std::memory_order_relaxed);
        press = armAt = releaseAt = 0;
        holding = rDown = false;
    }
    void applyLocalPreferences(bool force = false) {
        unsigned value = preferences.load();
        if (!force && hasAppliedPreferences && value == appliedPreferences) return;
        appliedPreferences = value;
        hasAppliedPreferences = true;
        smokeview::prefs(local::quality(value), local::particlesOnly(value));
        flashview::prefs(local::darkFlash(value), local::noShake(value), local::noRing(value));
    }
    void applySmokeRules() {
        auto policy = smokeview::nameplateRule(pack::view());
        smokeview::rules(policy.hide, policy.thickness);
    }
    Rules snapshot() {
        std::lock_guard guard(lock);
        return rules;
    }
    uint64_t press = 0;
    uint32_t nextAction = 0;
    bool holding = false, rDown = false;
    uint64_t releaseAt = 0, armAt = 0, readyAt = 0;
    std::atomic_bool creativeEditor = false;
    std::vector<fireview::Lamp> lamps;
    bool equipped = false;
    Slosh liquid;
    unsigned releasedMs = 30000;
    uint64_t cancelAt = 0;
    float cancelFrom = 0;
    unsigned returnMs() const { return returnDuration(cancelFrom, kind == Bottle); }
    int switchTo = -1;
    uint64_t drawnAt = 0, nextMotion = 0;
    ArmMotion motion;
    float prevLift = 0, prevSway = 0;
    bool sleeve = false;
    void completeSwitch(Player& p) {
        int target = std::exchange(switchTo, -1);
        hotbarIntent = 0;
        if (target >= 0 && lifecycle.session() == current.session && p.isAlive() &&
            p.getSelectedItemSlot() == current.slot && p.getSelectedItem().getTypeName() == itemId)
            p.mInventory->selectSlot(target, ContainerID::Inventory);
        cancelAt = 0;
    }
    struct Remote {
        BottlePose::Data data;
        uint64_t received = 0;
        pack::Item item;
        Rules rules;
    };
    std::unordered_map<ActorUniqueID, Remote> pending, observers;
    std::unordered_map<ActorUniqueID, uint32_t> poseSerials;
    RingSwing ring;
    SwingSamples swingSamples;
    std::unordered_map<ActorUniqueID, FlightTrack> samples;
    void clearFlights() {
        std::lock_guard guard(spawnMutex);
        pendingSpawns.clear();
        samples.clear();
    }
    void sampleFlights(Level& level, int dimension) {
        if (!level.isClientSide() || !lifecycle.session()) return;
        {
            std::lock_guard guard(spawnMutex);
            for (auto const& pending : pendingSpawns)
                if (samples.size() < 256) samples.insert_or_assign(pending.id, FlightTrack{{}, pending.item});
            pendingSpawns.clear();
        }
        auto global = snapshot();
        for (auto it = samples.begin(); it != samples.end();) {
            auto* a = level.fetchEntity(it->first, false);
            auto const& item = it->second.item;
            if (!a || a->getTypeName() != item.flight) {
                it = samples.erase(it);
                continue;
            }
            auto pos = a->getPosition();
            auto brightness = lightLevel(item, effectiveRules(global, item), 0.f, 0.f, true);
            if (brightness > 0 && !a->mRemoved && int(a->getDimensionId()) == dimension)
                lamps.push_back({pos.x, pos.y + .25f, pos.z, brightness});
            auto rot = a->getRotation();
            auto& sample = (it++)->second.sample;
            if (!sample.ready) {
                sample = {pos, rot, true};
                if (global[rule::numbers])
                    ll::mod::NativeMod::current()->getLogger().info("BT test flight tracked id={}", item.id);
                continue;
            }
            auto last = sample;
            sample = {pos, rot, true};
            auto delta = pos - last.pos;
            if (delta.x * delta.x + delta.y * delta.y + delta.z * delta.z > 16.f) continue;
            auto& prev = a->mBuiltInComponents->mStateVectorComponent->mPosPrev.get();
            if (prev.x == pos.x && prev.y == pos.y && prev.z == pos.z) prev = last.pos;
            auto& yaw = a->mBuiltInComponents->mActorRotationComponent->mRotPrev.get().y;
            if (yaw == rot.y) yaw = rot.y - std::remainder(rot.y - last.rotation.y, 360.f);
        }
    }
    void interrupt() {
        if (holding && !armAt && press) {
            cancelAt = millis();
            cancelFrom = kind == Bottle ? bottlePose(unsigned(cancelAt - press)) : poseTime(cancelAt, press, 0, 0);
        }
        if (holding && current.session == lifecycle.session()) send(Op::Cancel);
        holding = rDown = false;
        press = armAt = releaseAt = 0;
    }
    unsigned displayFrames = 0;
    std::string previousId;
    Kind previousKind = Unknown;
    int previousSlot = -1, pressDimension = -1;

    static void publish(MolangVariableMap& map, HashedString const& name, float value) {
        map.setMolangVariable(name, MolangScriptArg(value));
        auto* var = map._getOrAddMolangVariable(MolangVariable::getVariableIndex(name.getHash()));
        if (!var) return;
        var->mSettings->mAccessSpecifier = MolangVariableSetting_AccessSpecifier::Public;
        map.mHasPublicVariables = true;
        if (!var->mPublicValue)
            var->mPublicValue = std::make_unique<MolangScriptArg>(value);
        else
            *var->mPublicValue = MolangScriptArg(value);
    }

    static void clock(Player& player, float pose, float cancel, float force, float hand = 0) {
        auto& map = *player.mMolangVariables;
        static const HashedString state("variable.bt_clock"), shortName("bt_clock"), c("variable.bt_cancel"),
            cs("bt_cancel"), power("variable.bt_power"), ps("bt_power");
        static const HashedString handName("variable.bt_hand");
        publish(map, handName, hand);
        publish(map, state, pose);
        publish(map, shortName, pose);
        publish(map, c, cancel);
        publish(map, cs, cancel);
        publish(map, power, force);
        publish(map, ps, force);
    }
    void others(Player& local, Level& level, bool simulation) {
        {
            std::lock_guard guard(lock);
            for (auto& [id, remote] : pending) observers.insert_or_assign(id, std::move(remote));
            pending.clear();
        }
        auto now = millis();
        for (auto it = observers.begin(); it != observers.end();) {
            auto& remote = it->second;
            auto& data = remote.data;
            auto& arrival = remote.received;
            auto* p = level.getPlayer(it->first);
            auto age = now - arrival;
            auto phase = data.phase;
            bool self = it->first == local.getOrCreateUniqueID();
            bool empty = p && p->getSelectedItem().isNull();
            bool sameWorld = data.dimension == int(local.getDimensionId());
            bool armedPose = data.lastItem && phase == BottlePose::Preparing;
            bool expired = armedPose && !liveHand(age, data.remainingTicks);
            bool virtualHand = armedPose && empty && !expired;
            auto elapsed = data.age + (phase == BottlePose::Preparing ? unsigned(age) : 0u);
            bool bottle = remote.item.kind == Bottle;
            auto pose = bottle ? bottlePose(elapsed, data.held)
                               : poseTime(elapsed + 1, 1, data.armed ? data.armed + 1 : 0, 0);
            unsigned duration = returnDuration(pose, bottle);
            bool done = age > 1500 || data.session != lifecycle.session() ||
                        (phase == BottlePose::Throw && age >= recoveryMs) ||
                        (phase == BottlePose::Cancel && age >= duration);
            bool recovering = empty && phase == BottlePose::Throw;
            if (!sameWorld || (phase == BottlePose::Cancel && data.armed) ||
                expired ||
                (p && (p->getDimensionId() != local.getDimensionId() || !p->isAlive() ||
                       (!virtualHand && !recovering && p->getSelectedItem().getTypeName() != remote.item.id))))
                done = true;
            if (self) {
                if (data.action != current.action || data.slot != current.slot || remote.item.id != itemId ||
                    local.getSelectedItemSlot() != current.slot)
                    done = true;
                else if (data.armed && phase == BottlePose::Cancel) {
                    holding = rDown = false;
                    press = armAt = releaseAt = 0;
                    overlay::trackCharge(data.session, 0);
                }
            } else {
                showHand(it->first, data.action, remote.item.id, virtualHand && !done);
            }
            if (simulation && !done && p && phase != BottlePose::Throw) {
                float cancel = phase == BottlePose::Cancel ? (pose < .365f ? -1.f : float(age) / duration) : 0.f;
                auto brightness = lightLevel(remote.item, remote.rules, pose, cancel, false);
                auto at = p->getEyePos() + p->getViewVector(1.f) * .36f;
                if (brightness) lamps.push_back({at.x, at.y - .25f, at.z, brightness});
            }
            // An observer can expire on a game tick before its next render frame.
            // Reset its published pose before dropping the record in either path.
            if (p && p != &local && (!simulation || done)) {
                float cancel = 0;
                if (phase == BottlePose::Throw) pose = 1.f + age * .001f;
                if (phase == BottlePose::Cancel) {
                    if (data.armed) done = true;
                    cancel = float(age) / duration;
                    bool unlit = bottle && pose < .365f;
                    pose = retract(pose, cancel, bottle);
                    if (unlit) cancel = -cancel;
                }
                clock(*p, done ? 0.f : pose, done ? 0.f : cancel,
                      done ? 0.f : Action::progress(std::min(elapsed, data.held)),
                      !done && (virtualHand || recovering) ? (bottle ? 2.f : 1.f) : 0.f);
            }
            if (done)
                it = observers.erase(it);
            else
                ++it;
        }
    }
    // Presentation only. The server owns inventory, fuse and flight.
    void animate(bool simulation, float alpha) {
        auto ci = ll::service::getClientInstance();
        auto* p = ci ? ci->getLocalPlayer() : nullptr;
        auto* level = ci ? clientworld::clientLevel(*ci) : nullptr;
        if (!p || !level || !clientworld::usable(*p, *level)) {
            if (holding) interrupt();
            clearHands();
            return;
        }
        others(*p, *level, simulation);
        auto global = snapshot();
        auto activeSession = lifecycle.session();
        if (simulation && activeSession) audio::tick(*p, activeSession, global[rule::numbers]);
        if (switchTo >= 0 && (millis() >= cancelAt + returnMs() || !playable(*ci))) completeSwitch(*p);
        // A menu/focus change cannot cancel a committed fuse. Do not discard its pose.
        if ((focusInterrupted.exchange(false) || (holding && !playable(*ci))) && !armAt) interrupt();
        auto chosen = choose(*p, global);
        auto now = millis();
        auto owner = p->getOrCreateUniqueID();
        auto ack = observers.find(owner);
        bool confirmed = ack != observers.end() && ack->second.data.action == current.action &&
                         ack->second.data.lastItem && ack->second.data.phase == BottlePose::Preparing;
        bool terminal = ack != observers.end() && ack->second.data.action == current.action &&
                        ack->second.data.phase == BottlePose::Throw;
        bool originalSlot = current.session == activeSession && p->isAlive() &&
                            p->getSelectedItemSlot() == current.slot && int(p->getDimensionId()) == pressDimension;
        bool empty = originalSlot && p->getSelectedItem().isNull();
        bool committed = armAt || releaseAt;
        if (releaseAt && now >= releaseAt + recoveryMs) press = armAt = releaseAt = 0;
        // Inventory sync can arrive one frame before the pose. Predict briefly for the owner only.
        bool lastArmed = empty && showArmedHand(now, armAt, releaseAt, confirmed, terminal);
        bool followThrough = empty && releaseAt && now >= releaseAt;
        if (press && (!originalSlot || (!lastArmed && !followThrough && (!chosen || chosen.item->id != itemId)) ||
                      (armAt && !releaseAt && !confirmed && now >= armAt + heldRules.fuseFor(kind) * 50) ||
                      (!releaseAt && now > press + 30000))) {
            interrupt();
            lastArmed = followThrough = false;
        }
        showHand(owner, current.action, itemId, lastArmed);
        bool virtualPose = lastArmed || followThrough;
        auto selectedId = virtualPose ? itemId : (chosen ? chosen.item->id : std::string{});
        auto selectedKind = virtualPose ? kind : (chosen ? chosen.item->kind : Unknown);
        bool active = activeSession && (chosen || virtualPose);
        if (!active && !equipped && !press) return;
        float frame = poseTime(now, press, armAt, releaseAt);
        Kind shownKind = chosen ? selectedKind : kind;
        if ((!chosen || selectedId != itemId) || now >= cancelAt + returnMs()) cancelAt = 0;
        float cancel = cancelAt ? float(now - cancelAt) / returnMs() : 0;
        if (cancelAt)
            frame = retract(cancelFrom, cancel, shownKind == Bottle);
        else if (chosen && selectedKind == Bottle && press && (!releaseAt || now < releaseAt))
            frame = bottlePose(unsigned(now - press), releasedMs);
        static const HashedString swing("variable.bt_ring");
        static const HashedString swingShort("bt_ring");
        if (previousSlot != p->getSelectedItemSlot() || selectedId != previousId) {
            using audio::Cue;
            if (activeSession && !previousId.empty() && previousKind != Unknown && !lastArmed && !committed &&
                p->isAlive()) {
                Kind old = previousKind;
                Cue cue = Cue(unsigned(Cue::StowFrag) + old);
                auto const* oldDef = chosen.catalog ? pack::find(*chosen.catalog, previousId) : nullptr;
                audio::play(cue, p->getEyePos(), .47f, 1.f, soundOverride(oldDef, cue));
            }
            if (chosen && p->isAlive()) {
                Cue cue = Cue(unsigned(Cue::DrawFrag) + selectedKind);
                audio::play(cue, p->getEyePos(), .64f, 1.f, soundOverride(chosen.item, cue));
            }
            drawnAt = now;
            nextMotion = now + 360;
            motion = {};
            prevLift = prevSway = 0;
            ring = {};
            swingSamples = {};
            liquid = {};
        }
        previousId = selectedId;
        previousKind = selectedKind;
        previousSlot = p->getSelectedItemSlot();
        bool showRing = active && selectedKind != Bottle && (preferences.load() & 256);
        if (simulation) {
            const auto velocity = p->getVelocity();
            prevLift = motion.lift;
            prevSway = motion.sway;
            motion.step(velocity.x, velocity.y, velocity.z, p->getRotation().y, p->isSprinting(), p->isSneaking());
            if (active && selectedKind == Bottle)
                liquid.step(velocity.x, velocity.y, velocity.z, p->getRotation().y, p->getRotation().x);
            if (showRing)
                swingSamples.push(ring.step(velocity.x, velocity.z, p->getRotation().y, frame));
            else {
                ring = {};
                swingSamples = {};
            }
            if (holding && !sleeve && now >= press + thresholdMs) {
                sleeve = true;
                auto const* soundItem = chosen ? chosen.item : (itemId.empty() ? nullptr : &heldItem);
                audio::play(audio::Cue::Sleeve, p->getEyePos(), .37f, 1.f,
                            soundOverride(soundItem, audio::Cue::Sleeve));
            }
            if (active && p->isAlive() && now >= nextMotion && !cancelAt && !releaseAt && playable(*ci)) {
                bool bottle = selectedKind == Bottle;
                float impulse = bottle ? std::hypot(liquid.side.rate, liquid.forward.rate) : std::abs(ring.rate);
                if ((bottle || showRing) && impulse > (bottle ? 16.f : 19.f)) {
                    auto cue = bottle ? audio::Cue::Slosh : audio::Cue::Jingle;
                    auto const* soundItem = chosen ? chosen.item : (itemId.empty() ? nullptr : &heldItem);
                    audio::play(cue, p->getEyePos(), std::min(.8f, impulse * .012f), 1.f,
                                soundOverride(soundItem, cue));
                    nextMotion = now + (bottle ? 540 : 430) + now % 170;
                }
            }
            if (active) return;
        }
        if (holding) ++displayFrames;
        float angle = showRing ? swingSamples.render(alpha, frame) : 0;
        auto& map = *p->mMolangVariables;
        float power = press ? Action::progress(std::min(unsigned(now - press), releasedMs)) : 0;
        clock(*p, frame, shownKind == Bottle && cancelFrom < .365f ? -cancel : cancel, power,
              virtualPose ? (shownKind == Bottle ? 2.f : 1.f) : 0.f);
        static const HashedString draw("variable.bt_draw"), sway("variable.bt_sway"), lift("variable.bt_lift");
        float t = std::clamp(alpha, 0.f, 1.f);
        float lower = cancelAt ? smooth((cancel - .68f) / .32f) : 1 - smooth(float(now - drawnAt) / 235);
        publish(map, draw, active ? lower : 0.f);
        publish(map, sway, active ? std::lerp(prevSway, motion.sway, t) : 0.f);
        publish(map, lift, active ? std::lerp(prevLift, motion.lift, t) : 0.f);
        if (shownKind == Bottle) {
            static const HashedString x("variable.bt_wave_x"), z("variable.bt_wave_z"), sx("bt_wave_x"),
                sz("bt_wave_z");
            auto side = liquid.side.sample(alpha), forward = liquid.forward.sample(alpha);
            publish(map, x, side);
            publish(map, sx, side);
            publish(map, z, forward);
            publish(map, sz, forward);
        }
        publish(map, swing, angle);
        publish(map, swingShort, angle);
        equipped = active;
    }

    void clearActiveViewLocked() {
        pack::clearView();
        catalogSync.reset();
        {
            std::lock_guard guard(lock);
            rules = {};
            creativeEditor = false;
            pending.clear();
            observers.clear();
            poseSerials.clear();
            clearHands();
        }
        applySmokeRules();
    }

    void ensureViewSession(std::uint32_t session) {
        if (!session) return;
        std::lock_guard viewGuard(viewLock);
        if (viewSession.load(std::memory_order_relaxed) == session) return;
        clearActiveViewLocked();
        viewSession.store(session, std::memory_order_relaxed);
    }

    void sendGreetingAck(std::uint32_t request, std::uint32_t serial) {
        Hello reply;
        reply.setOp(Hello::OpAck);
        reply.setSerial(serial);
        reply.setRequestId(request);
        reply.sendToServer();
    }

    void retryGreeting() {
        if (lifecycle.session()) return;
        std::array<uint32_t, clientlifecycle::AckWindow::MaxSerials> serials{};
        std::size_t count = 0;
        std::uint32_t request = 0;
        {
            std::lock_guard guard(handshakeLock);
            request = joinRequest.load(std::memory_order_relaxed);
            if (!request || !ackWindow.awaiting() || ackWindow.request() != request) return;
            serials = ackWindow.serials();
            count = ackWindow.count();
        }
        if (!count) return;
        auto now = millis();
        auto due = ackRetryAt.load(std::memory_order_relaxed);
        if (!due) {
            auto expected = uint64_t{0};
            ackRetryAt.compare_exchange_strong(expected, now + 500, std::memory_order_relaxed);
            return;
        }
        if (now < due) return;
        auto expected = due;
        if (!ackRetryAt.compare_exchange_strong(expected, now + 500, std::memory_order_relaxed)) return;
        for (std::size_t i = 0; i < count; ++i) sendGreetingAck(request, serials[i]);
        if (debugEnabled() && debugGreetingRate.ready(now, 500)) {
            ll::mod::NativeMod::current()->getLogger().info(
                "BT input debug greeting retry count={} request={} session={} gen={}",
                count, request, lifecycle.session(), lifecycle.currentGeneration());
        }
    }

    void traceClick(char const* result, uint64_t now, char const* detail = nullptr) {
        if (!debugEnabled() || !debugClickRate.ready(now, 400)) return;
        ll::mod::NativeMod::current()->getLogger().info(
            "BT input debug click result={} detail={} session={} viewItems={} holding={}", result,
            detail ? detail : "none", lifecycle.session(), catalogItems(), holding);
    }

    void traceNotPlayable(IClientInstance& ci, uint64_t now) {
        if (!debugEnabled() || !debugClickRate.ready(now, 400)) return;
        bool overlayCapture = overlay::capturesInput();
        bool focusOk = focused.load(std::memory_order_relaxed);
        bool enabled = ci.isInGameInputEnabled();
        bool grabbed = ci.getMouseGrabbed();
        bool menu = ci.isShowingMenu();
        bool hud = ci.getTopScreenName() == "hud_screen";
        char const* detail = overlayCapture ? "overlay"
                             : !focusOk      ? "focus"
                             : !enabled      ? "enabled"
                             : !grabbed      ? "grabbed"
                             : menu          ? "menu"
                             : !hud          ? "hud"
                                             : "ready";
        ll::mod::NativeMod::current()->getLogger().info(
            "BT input debug click result=not-playable detail={} focus={} enabled={} grabbed={} menu={} hud={} "
            "overlay={} session={} viewItems={} holding={}",
            detail, focusOk, enabled, grabbed, menu, hud, overlayCapture, lifecycle.session(), catalogItems(),
            holding);
    }

    void maybeRequestCatalog(std::uint32_t session, uint64_t now) {
        if (!session) return;
        if (!catalogSync.due(session, now)) return;
        Change packet;
        packet.data = {};
        packet.data.session = session;
        packet.data.op = EditOp::Refresh;
        packet.sendToServer();
        if (debugEnabled() && debugResyncRate.ready(now, 500)) {
            ll::mod::NativeMod::current()->getLogger().info(
                "BT input debug resync session={} attempt={} viewItems={} syncedSession={} sourceType=none "
                "expected=none",
                session, catalogSync.attempts(), catalogItems(), catalogSync.syncedSession());
        }
    }

    void send(Op op) {
        current.held = static_cast<unsigned>(std::min<uint64_t>(65535, millis() - press));
        if (op == Op::Begin) displayFrames = 0;
        if (op == Op::Release && heldRules[rule::numbers])
            ll::mod::NativeMod::current()->getLogger().info("BT test frames={} duration_ms={}", displayFrames,
                                                            current.held);
        if (op == Op::Begin) {
            current.held = (preferences.load() & 512) ? transparentHud : hideHud;
            overlay::trackCharge(current.session, current.held == transparentHud ? current.action : 0);
        } else if (op != Op::Arm) {
            overlay::trackCharge(0, 0);
        }
        current.op = op;
        Request pkt;
        pkt.encode(current);
        pkt.sendToServer();
        auto now = millis();
        if (debugEnabled() && debugActionRate.ready(now, 100)) {
            ll::mod::NativeMod::current()->getLogger().info(
                "BT input debug action op={} session={} action={} slot={} held={} viewItems={}",
                opName(op), current.session, current.action, current.slot, current.held, catalogItems());
        }
    }
    void click(ll::event::MouseInputEvent& e) {
        auto now = millis();
        if (overlay::mouse(e)) {
            traceClick("overlay", now);
            if (holding && !armAt) interrupt();
            return;
        }
        if (e.actionButtonId() == MouseAction::ActionWheel && !e.isCancelled()) {
            if (switchTo >= 0) {
                auto ci = ll::service::getClientInstance();
                if (ci && playable(*ci)) {
                    auto* p = ci->getLocalPlayer();
                    if (p && clientworld::usable(*p, *ci)) completeSwitch(*p);
                }
            }
            if (holding) hotbarIntent = now + 130;
        }
        if (e.actionButtonId() != 1) return;
        auto client = ll::service::getClientInstance();
        if (e.isCancelled()) {
            traceClick("cancelled", now);
            if (holding && !armAt) interrupt();
            return;
        }
        if (!client) {
            traceClick("no-client", now);
            if (holding && !armAt) interrupt();
            return;
        }
        if (!playable(*client)) {
            if (debugEnabled()) traceNotPlayable(*client, now);
            if (holding && !armAt) interrupt();
            return;
        }
        if (focusInterrupted.exchange(false)) {
            traceClick("focus-interrupt", now);
            if (holding && !armAt) interrupt();
            return;
        }
        if (!e.buttonData()) {
            if (holding) {
                holding = false;
                if (current.session == lifecycle.session()) {
                    send(Op::Release);
                    releasedMs = current.held;
                    releaseAt = std::max(millis(), press + (kind == Bottle ? bottleReady(releasedMs) : prepareTicks * 50));
                    auto cooldown =
                        creativeEditor && heldRules[rule::noCooldown] ? 0u : heldRules.ticks(rule::cooldown);
                    readyAt = releaseAt + recoveryDelay(cooldown);
                    traceClick("release", now);
                } else {
                    traceClick("release-stale", now);
                }
                e.cancel();
            } else {
                traceClick("release-noop", now);
            }
            return;
        }
        if (holding) {
            e.cancel();
            traceClick("holding", now);
            return;
        }
        auto id = lifecycle.session();
        if (!id) {
            traceClick("no-session", now);
            return;
        }
        ensureViewSession(id);
        if (e.isCancelled()) {
            traceClick("cancelled", now);
            return;
        }
        auto* p = client->getLocalPlayer();
        if (!p || !clientworld::usable(*p, *client)) {
            traceClick("bad-world", now);
            return;
        }
        if (switchTo >= 0) completeSwitch(*p);
        auto global = snapshot();
        auto chosen = choose(*p, global);
        if (!chosen) {
            traceClick("no-selection", now);
            return;
        }
        // Survives slot changes and focus interrupts. Never queue a buffered throw.
        if (now < readyAt && global[rule::enabled]) {
            e.cancel();
            traceClick("cooldown", now);
            return;
        }
        if (!global[rule::enabled]) {
            traceClick("disabled", now);
            return;
        }
        kind = chosen.item->kind;
        itemId = chosen.item->id;
        pressDimension = int(p->getDimensionId());
        heldItem = *chosen.item;
        heldRules = chosen.rules;
        current = {id, ++nextAction, 0, static_cast<unsigned char>(p->getSelectedItemSlot()), Op::Begin};
        holding = true;
        sleeve = false;
        press = millis();
        cancelAt = 0;
        releasedMs = 30000;
        armAt = releaseAt = 0;
        send(Op::Begin);
        e.cancel();
        traceClick("begin", now);
    }

  public:
    void beginJoin(bool localServer = false) {
        auto now = millis();
        auto request = nextJoinRequest();
        {
            std::lock_guard guard(handshakeLock);
            joinRequest.store(request, std::memory_order_relaxed);
            ackWindow.reset(request);
        }
        ackRetryAt.store(0, std::memory_order_relaxed);
        lifecycle.beginJoin(request, localServer, [this] { resetWorldState(); });
        if (debugEnabled() && debugJoinRate.ready(now, 250)) {
            ll::mod::NativeMod::current()->getLogger().info(
                "BT input debug lifecycle kind=begin local={} request={} phase={} session={} pending={} gen={}",
                localServer, request, phaseName(lifecycle.currentPhase()), lifecycle.session(),
                lifecycle.pendingCount(), lifecycle.currentGeneration());
        }
    }
    void joinLevel(bool localHint = false) {
        auto now = millis();
        if (lifecycle.currentPhase() == clientlifecycle::Phase::Idle) {
            beginJoin(localHint);
        }
        auto result = lifecycle.joinLevel(localHint, [this] { resetWorldState(); });
        if (result.session) ensureViewSession(result.session);
        if (debugEnabled() && debugJoinRate.ready(now, 250)) {
            auto localId = localNetworkForDebug();
            auto active = lifecycle.activeNetworkId();
            auto source = active ? active : lifecycle.pendingNetworkId();
            int localEqSource = localId && source ? int(*localId == *source) : -1;
            ll::mod::NativeMod::current()->getLogger().info(
                "BT input debug lifecycle kind=join result={} implicit={} session={} phase={} pending={} gen={} "
                "local={} request={} confirmed={} sourceType={} localAvailable={} localType={} localEqSource={}",
                result.session, result.implicitBegin, lifecycle.session(), phaseName(lifecycle.currentPhase()),
                lifecycle.pendingCount(), lifecycle.currentGeneration(), localHint,
                joinRequest.load(std::memory_order_relaxed), lifecycle.confirmedSessionValue(),
                source ? networkType(*source) : "none", localId.has_value(),
                localId ? networkType(*localId) : "none", localEqSource);
        }
    }
    void leaveWorld() {
        {
            std::lock_guard guard(handshakeLock);
            joinRequest.store(0, std::memory_order_relaxed);
            ackWindow.reset();
        }
        ackRetryAt.store(0, std::memory_order_relaxed);
        lifecycle.leave([this] { resetWorldState(); });
    }
    bool receiveGreeting(uint32_t serial, NetworkIdentifier const& source) {
        auto now = millis();
        std::uint32_t request = 0;
        bool accepted = false;
        {
            std::lock_guard guard(handshakeLock);
            request = joinRequest.load(std::memory_order_relaxed);
            if (serial && request && ackWindow.request() == request) {
                ackWindow.add(serial);
                if (lifecycle.session() || lifecycle.confirmedSessionValue()) ackWindow.confirmed();
                accepted = true;
            }
        }
        if (!accepted) {
            if (debugEnabled() && debugGreetingRate.ready(now, 250)) {
                ll::mod::NativeMod::current()->getLogger().info(
                    "BT input debug greeting offer result=rejected reason={} serial={} request={} "
                    "sourceType={} session={} gen={}",
                    request ? "stale_request" : "no_request", serial, request, networkType(source),
                    lifecycle.session(), lifecycle.currentGeneration());
            }
            return false;
        }
        bool confirmed = lifecycle.session() || lifecycle.confirmedSessionValue();
        ackRetryAt.store(confirmed ? uint64_t{0} : now + 500, std::memory_order_relaxed);
        sendGreetingAck(request, serial);
        if (debugEnabled() && debugGreetingRate.ready(now, 250)) {
            ll::mod::NativeMod::current()->getLogger().info(
                "BT input debug greeting offer result=acked serial={} request={} sourceType={} session={} gen={}",
                serial, request, networkType(source), lifecycle.session(), lifecycle.currentGeneration());
        }
        return true;
    }
    void receiveConfirmation(uint32_t request, uint32_t serial, NetworkIdentifier const& source) {
        auto now = millis();
        std::uint32_t expectedRequest = 0;
        bool requestKnown = false;
        std::size_t ackCount = 0;
        {
            std::lock_guard guard(handshakeLock);
            expectedRequest = joinRequest.load(std::memory_order_relaxed);
            requestKnown = expectedRequest && request == expectedRequest && ackWindow.matchesRequest(request) &&
                           ackWindow.count() != 0;
            ackCount = ackWindow.count();
        }
        if (!requestKnown || !serial) {
            if (debugEnabled() && debugGreetingRate.ready(now, 250)) {
                ll::mod::NativeMod::current()->getLogger().info(
                    "BT input debug greeting confirmation result=rejected reason={} serial={} request={} "
                    "expected_request={} ack_count={} sourceType={} session={} gen={}",
                    (!expectedRequest || request != expectedRequest) ? "wrong_request" : "stale_request", serial,
                    request, expectedRequest, ackCount, networkType(source), lifecycle.session(),
                    lifecycle.currentGeneration());
            }
            return;
        }
        auto result = lifecycle.confirm(request, serial, source);
        if (result.greeting != clientlifecycle::Greeting::Rejected) {
            std::lock_guard guard(handshakeLock);
            if (ackWindow.request() == request) ackWindow.confirmed();
            ackRetryAt.store(0, std::memory_order_relaxed);
        }
        if (debugEnabled() && debugGreetingRate.ready(now, 250)) {
            ll::mod::NativeMod::current()->getLogger().info(
                "BT input debug greeting confirmation result={} reason={} serial={} request={} sourceType={} "
                "session={} confirmed={} pending={} gen={}",
                greetingName(result.greeting), greetingReasonName(result.reason), serial, request,
                networkType(source), lifecycle.session(), lifecycle.confirmedSessionValue(),
                lifecycle.pendingCount(), lifecycle.currentGeneration());
        }
    }
    void promoteGreeting() {
        if (!lifecycle.needsPromotion()) return;
        auto now = millis();
        auto session = lifecycle.promote();
        if (session) ensureViewSession(session);
        if (debugEnabled() && debugPromoteRate.ready(now, 250)) {
            auto localId = localNetworkForDebug();
            auto promotedSource = lifecycle.activeNetworkId();
            if (!promotedSource) promotedSource = lifecycle.pendingNetworkId();
            int localEqSource = localId && promotedSource ? int(*localId == *promotedSource) : -1;
            ll::mod::NativeMod::current()->getLogger().info(
                "BT input debug promotion result={} session={} sourceType={} request={} confirmed={} "
                "localAvailable={} localType={} localEqSource={} local={} pending={} gen={}",
                session, lifecycle.session(), promotedSource ? networkType(*promotedSource) : "none",
                joinRequest.load(std::memory_order_relaxed), lifecycle.confirmedSessionValue(),
                localId.has_value(), localId ? networkType(*localId) : "none", localEqSource,
                lifecycle.localServerJoin(), lifecycle.pendingCount(), lifecycle.currentGeneration());
        }
    }
    bool deferSwitch(PlayerInventory& inventory, int slot) {
        auto ci = ll::service::getClientInstance();
        auto* p = ci ? ci->getLocalPlayer() : nullptr;
        if (!ci || !p || !clientworld::usable(*p, *ci) || p->mInventory.get() != &inventory) return false;
        hotbarIntent = 0;
        if (!holding || armAt || releaseAt || !playable(*ci) || !p->isAlive() ||
            current.session != lifecycle.session() || current.slot != p->getSelectedItemSlot() ||
            p->getSelectedItem().getTypeName() != itemId || slot == current.slot || millis() < press + 110)
            return false;
        interrupt();
        switchTo = slot;
        return true;
    }
    void frame(float alpha) {
        if (auto session = lifecycle.session()) {
            ensureViewSession(session);
            animate(false, alpha);
        }
    }
    void observe(BottlePose::Data const& data, NetworkIdentifier const& source) {
        // Poses are continuous presentation updates, so they are only valid for
        // the formally activated session and its confirmed source binding.
        if (!data.valid() || data.age > 30000 || data.held > 65535 || data.armed > 30000 ||
            data.phase > BottlePose::Cancel || lifecycle.session() != data.session)
            return;
        (void)lifecycle.applyPacket(data.session, source, [&] {
            auto catalog = pack::view();
            if (!catalog) return;
            auto* def = pack::find(*catalog, data.itemId());
            if (!def || (data.lastItem && def->kind == Bottle)) return;
            std::lock_guard guard(lock);
            auto owner = ActorUniqueID{data.owner};
            if (pending.size() >= 256 && !pending.contains(owner)) return;
            if (poseSerials.size() >= 4096 && !poseSerials.contains(owner)) {
                std::erase_if(poseSerials, [&](auto const& e) { return !pending.contains(e.first); });
            }
            auto& serial = poseSerials[owner];
            if (!newerPose(data.serial, serial)) return;
            serial = data.serial;
            pending.insert_or_assign(ActorUniqueID{data.owner},
                                     Remote{data, millis(), *def, effectiveRules(rules, *def)});
        });
    }
    void receive(Settings::Data const& data, NetworkIdentifier const& source) {
        auto now = millis();
        if (data.rules.error()) {
            if (debugEnabled() && debugSettingsRate.ready(now, 500)) {
                auto active = lifecycle.activeNetworkId();
                auto pending = lifecycle.pendingNetworkId();
                ll::mod::NativeMod::current()->getLogger().info(
                    "BT input debug settings result=rejected reason=invalid_rules session={} sourceType={} "
                    "sourceEqActive={} sourceEqPending={} activeType={} pendingType={} viewItems={} catalogBytes={} "
                    "registryRevision={}",
                    data.session, networkType(source), active && *active == source, pending && *pending == source,
                    active ? networkType(*active) : "none", pending ? networkType(*pending) : "none", catalogItems(),
                    data.catalog.size(), data.registryRevision);
            }
            return;
        }
        auto status = clientlifecycle::PacketStatus::NoCandidate;
        auto packStatus = pack::ReceiveStatus::Invalid;
        bool published = false;
        bool accepted = lifecycle.applyPacket(
            data.session, source,
            [&] {
                std::lock_guard viewGuard(viewLock);
                if (viewSession.load(std::memory_order_relaxed) != data.session) clearActiveViewLocked();
                packStatus = pack::receive(data);
                if (packStatus != pack::ReceiveStatus::Published) return;
                published = true;
                {
                    std::lock_guard guard(lock);
                    rules = data.rules;
                    creativeEditor = (data.permissions & Creative) != 0;
                }
                applySmokeRules();
                overlay::receive(data);
                viewSession.store(data.session, std::memory_order_relaxed);
                catalogSync.accepted(data.session, true);
            },
            &status, true);
        auto items = catalogItems();
        if (debugEnabled() && debugSettingsRate.ready(now, 500)) {
            auto active = lifecycle.activeNetworkId();
            auto pending = lifecycle.pendingNetworkId();
            char const* reason = !accepted
                ? (status == clientlifecycle::PacketStatus::AcceptedPending
                       ? "pending_session_not_active"
                       : packetStatusName(status))
                : packStatusName(packStatus);
            ll::mod::NativeMod::current()->getLogger().info(
                "BT input debug settings result={} reason={} session={} sourceType={} sourceEqActive={} "
                "sourceEqPending={} activeType={} pendingType={} viewItems={} catalogBytes={} registryRevision={}",
                published, reason, data.session, networkType(source), active && *active == source,
                pending && *pending == source, active ? networkType(*active) : "none",
                pending ? networkType(*pending) : "none", items, data.catalog.size(), data.registryRevision);
        }
    }
    bool load() {
        if (!::bedrock_throw::checkLoaderVersion()) return false;
        if (!host::prepare()) {
            ll::mod::NativeMod::current()->getLogger().error("BedrockThrow host packages unavailable");
            return false;
        }
        overlay::load(preferences);
        applyLocalPreferences(true);
        applySmokeRules();
        ll::mod::NativeMod::current()->getLogger().info("BedrockThrow client " BT_VERSION " loaded");
        return true;
    }
    bool enable() {
        auto& bus = ll::event::EventBus::getInstance();
        if (Graphics::hook() != 0) return false;
        if (FocusLost::hook() != 0) {
            Graphics::unhook();
            return false;
        }
        if (FocusGained::hook() != 0) {
            FocusLost::unhook();
            Graphics::unhook();
            return false;
        }
        if (ObserveFlight::hook() != 0) {
            FocusGained::unhook();
            FocusLost::unhook();
            Graphics::unhook();
            return false;
        }
        if (Hotbar::hook() != 0) {
            ObserveFlight::unhook();
            FocusGained::unhook();
            FocusLost::unhook();
            Graphics::unhook();
            return false;
        }
        bool setup = SetupHand::hook() == 0;
        bool render = setup && RenderHand::hook() == 0;
        if (!render || HandPass::hook() != 0) {
            if (render) RenderHand::unhook();
            if (setup) SetupHand::unhook();
            Hotbar::unhook();
            ObserveFlight::unhook();
            FocusGained::unhook();
            FocusLost::unhook();
            Graphics::unhook();
            return false;
        }
        focused = true;
        tick = bus.emplaceListener<ll::event::ClientLevelTickEvent>([this](auto& e) {
            lamps.clear();
            applyLocalPreferences();
            retryGreeting();
            promoteGreeting();
            auto id = lifecycle.session();
            if (!id) return;
            ensureViewSession(id);
            maybeRequestCatalog(id, millis());
            auto& level = e.level();
            if (!level.isClientSide()) return;
            auto ci = ll::service::getClientInstance();
            auto* local = ci ? ci->getLocalPlayer() : nullptr;
            if (!ci || !local || !clientworld::bound(*local, level, *ci)) return;
            animate(true, 0);
            smokeview::tick(level, *local, id);
            flashview::tick(*local, id);
            sampleFlights(level, int(local->getDimensionId()));
            fireview::tick(level, id, preferences.load(), lamps);
        });
        mouse =
            bus.emplaceListener<ll::event::MouseInputEvent>([this](ll::event::MouseInputEvent& e) { click(e); });
        key = bus.emplaceListener<ll::event::KeyInputEvent>([this](ll::event::KeyInputEvent& e) {
            if (overlay::key(e)) {
                menuKeyDown.store(false, std::memory_order_relaxed);
                return;
            }
            if (e.isDown() && e.keyCode() >= '1' && e.keyCode() <= '9' && !e.isCancelled()) {
                if (switchTo >= 0) {
                    switchTo = -1;
                    cancelAt = 0;
                }
                if (holding) hotbarIntent = millis() + 130;
            }
            auto prefs = preferences.load();
            if (!e.isDown() && menuKeyDown.load(std::memory_order_relaxed))
                menuKeyDown.store(false, std::memory_order_relaxed);
            if (e.keyCode() == int(prefs & 255) && e.isDown() && ((GetKeyState(VK_MENU) & 0x8000) != 0)) {
                auto ci = ll::service::getClientInstance();
                if (!ci || !playable(*ci) || e.isCancelled()) return;
                e.cancel();
                if (menuKeyDown.load(std::memory_order_relaxed)) return;
                if (holding && !armAt) interrupt();
                menuKeyDown.store(true, std::memory_order_relaxed);
                if (auto s = lifecycle.session()) {
                    overlay::open(s);
                } else if (auto* who = ci->getLocalPlayer(); who && clientworld::usable(*who, *ci)) {
                    who->sendMessage("BedrockThrow · 当前世界未连接到兼容服务端");
                }
                return;
            }
            if (e.keyCode() != 'R') return;
            bool edge = e.isDown() && !rDown;
            rDown = e.isDown();
            if (!holding || current.session != lifecycle.session()) return;
            auto ci = ll::service::getClientInstance();
            if (!ci || !playable(*ci) || e.isCancelled()) {
                if (!armAt) interrupt();
                return;
            }
            if (edge && canCook(heldItem, heldRules) && !armAt && millis() >= press + prepareTicks * 50) {
                armAt = millis();
                send(Op::Arm);
            }
            e.cancel();
        });
        startJoin = bus.emplaceListener<ll::event::ClientStartJoinLevelEvent>(
            [this](ll::event::ClientStartJoinLevelEvent& e) { beginJoin(e.isJoiningLocalServer()); });
        joined = bus.emplaceListener<ll::event::ClientJoinLevelEvent>([this](ll::event::ClientJoinLevelEvent& e) {
            joinLevel(e.player().mIsHostingPlayer);
        });
        cancelJoin = bus.emplaceListener<ll::event::ClientCancelJoinLevelEvent>([this](auto&) { leaveWorld(); });
        exit = bus.emplaceListener<ll::event::ClientExitLevelEvent>([this](auto&) { leaveWorld(); });
        if (mouse && key && exit && tick && startJoin && joined && cancelJoin && overlay::enable()) {
            if (!smokeview::enable())
                ll::mod::NativeMod::current()->getLogger().warn("BedrockThrow smoke view hook unavailable");
            if (!flashview::enable())
                ll::mod::NativeMod::current()->getLogger().warn("BedrockThrow flash view unavailable");
            applyLocalPreferences(true);
            applySmokeRules();
            if (startIntegrated()) return true;
        }
        disable();
        return false;
    }
    bool disable() {
        HandPass::unhook();
        RenderHand::unhook();
        SetupHand::unhook();
        Hotbar::unhook();
        ObserveFlight::unhook();
        Graphics::unhook();
        FocusLost::unhook();
        FocusGained::unhook();
        leaveWorld();
        smokeview::disable();
        flashview::disable();
        overlay::disable();
        stopIntegrated();
        for (auto* p : {&mouse, &key, &exit, &tick, &startJoin, &joined, &cancelJoin}) {
            if (*p) ll::event::EventBus::getInstance().removeListener(*p);
            p->reset();
        }
        holding = rDown = false;
        menuKeyDown.store(false, std::memory_order_relaxed);
        return true;
    }
};
static Client client;
namespace {
void display(float alpha) { client.frame(alpha); }
bool defer(PlayerInventory& inventory, int slot) { return client.deferSwitch(inventory, slot); }
} // namespace
struct PoseHandler final
    : ll::network::PacketHandlerBase<PoseHandler, BottlePose, ll::network::PacketSide::Client> {
    void handlePacket(NetworkIdentifier const& source, NetEventCallback&, ll::network::PacketSide,
                      BottlePose const& packet) const {
        client.observe(packet.data, source);
    }
};
struct ConfigHandler final
    : ll::network::PacketHandlerBase<ConfigHandler, Settings, ll::network::PacketSide::Client> {
    void handlePacket(NetworkIdentifier const& source, NetEventCallback&, ll::network::PacketSide,
                      Settings const& pkt) const {
        client.receive(pkt.data, source);
    }
};
struct Greeting final : ll::network::PacketHandlerBase<Greeting, Hello, ll::network::PacketSide::Client> {
    void handlePacket(NetworkIdentifier const& source, NetEventCallback&, ll::network::PacketSide,
                      Hello const& packet) const {
        if (packet.valid(Hello::OpGreeting)) {
            if (!client.receiveGreeting(packet.serial(), source)) return;
            ll::mod::NativeMod::current()->getLogger().info(
                "BT protocol gen={} server greeting " BT_VERSION, int(Hello::ProtocolGeneration));
        } else if (packet.valid(Hello::OpConfirm)) {
            client.receiveConfirmation(packet.requestId(), packet.serial(), source);
        }
    }
};
} // namespace bt
LL_REGISTER_MOD(bt::Client, bt::client)


