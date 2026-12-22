// SPDX-License-Identifier: GPL-3.0-only
#include "protocol/Input.h"
#include "protocol/Settings.h"
#include "../ui/Overlay.h"
#include <mutex>
#include <Windows.h>
#include "state/Action.h"
#include "state/RingSwing.h"
#include "state/Presentation.h"
#include "state/Bottle.h"
#include "protocol/BottlePose.h"
#include "ll/api/memory/Hook.h"
#include "mc/client/game/MinecraftGame.h"
#include "mc/util/Timer.h"
#include "mc/client/network/LegacyClientNetworkHandler.h"
#include "mc/network/packet/AddActorPacket.h"
#include "mc/world/level/Level.h"
#include <unordered_map>
#include "ll/api/event/EventBus.h"
#include "ll/api/event/client/ClientExitLevelEvent.h"
#include "ll/api/event/input/KeyInputEvent.h"
#include "ll/api/event/input/MouseInputEvent.h"
#include "ll/api/event/world/ClientLevelTickEvent.h"
#include "ll/api/mod/RegisterHelper.h"
#include "ll/api/service/TargetedBedrock.h"
#include "mc/client/game/ClientInstance.h"
#include "mc/client/player/LocalPlayer.h"
#include "mc/world/item/ItemStack.h"
#include "mc/util/MolangScriptArg.h"
#include <atomic>

#include "FireView.h"
#include "Audio.h"
#include "mc/deps/input/MouseAction.h"
#include "mc/world/actor/player/PlayerInventory.h"
#include "state/FirePrefs.h"
namespace bt {
bool startIntegrated();
void stopIntegrated();
namespace {
std::atomic_bool focused = true, focusInterrupted = false;
void display(float alpha);
bool defer(PlayerInventory&, int);
// Limit deferral to a local HUD keyboard/wheel intent on the input thread.
// Network inventory updates, containers and the integrated server pass through.
thread_local uint64_t hotbarIntent = 0;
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
// Queue only BT spawn IDs, never actor pointers. The local integrated world
// also goes through the client add-actor handler.
std::mutex spawnMutex;
std::vector<ActorUniqueID> pendingSpawns;
using SpawnHandler = void (LegacyClientNetworkHandler::*)(NetworkIdentifier const&, AddActorPacket const&);
LL_TYPE_INSTANCE_HOOK(ObserveFlight, ll::memory::HookPriority::Normal, LegacyClientNetworkHandler,
                      static_cast<SpawnHandler>(&LegacyClientNetworkHandler::$handle), void,
                      NetworkIdentifier const& source, AddActorPacket const& pkt) {
    origin(source, pkt);
    auto const& name = pkt.mActorType.get();
    if (std::find(actors.begin(), actors.end(), name) == actors.end()) return;
    std::lock_guard guard(spawnMutex);
    if (pendingSpawns.size() < 256) pendingSpawns.push_back(pkt.mEntityId.get());
}
struct FlightSample {
    Vec3 pos;
    Vec2 rotation;
    bool ready = false;
};
} // namespace
class Client {
    ll::event::ListenerPtr mouse, key, exit, tick;
    Input current;
    std::mutex lock;
    Rules rules, heldRules;
    Kind kind = Unknown;
    bool bDown = false;
    std::atomic<unsigned> preferences{'B' + 256 + 512 + visual::defaults};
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
        if (target >= 0 && session.load() == current.session && p.isAlive() &&
            p.getSelectedItemSlot() == current.slot && identify(p.getSelectedItem().getTypeName()) == kind)
            p.mInventory->selectSlot(target, ContainerID::Inventory);
        cancelAt = 0;
    }
    struct Remote {
        BottlePose::Data data;
        uint64_t received;
    };
    std::unordered_map<ActorUniqueID, Remote> pending, observers;
    RingSwing ring;
    SwingSamples swingSamples;
    std::unordered_map<ActorUniqueID, FlightSample> samples;
    // Use the engine's partial-tick interpolation. Only repair snapped samples
    // for our display entities. Never change a current position or server physics.
    void clearFlights() {
        std::lock_guard guard(spawnMutex);
        pendingSpawns.clear();
        samples.clear();
    }
    void sampleFlights(Level& level, int dimension) {
        if (!level.isClientSide() || !session.load()) return;
        {
            std::lock_guard guard(spawnMutex);
            for (auto id : pendingSpawns)
                if (samples.size() < 256) samples.try_emplace(id);
            pendingSpawns.clear();
        }
        for (auto it = samples.begin(); it != samples.end();) {
            auto* a = level.fetchEntity(it->first, false);
            if (!a || std::find(actors.begin(), actors.end(), a->getTypeName()) == actors.end()) {
                it = samples.erase(it);
                continue;
            }
            auto pos = a->getPosition();
            if (a->getTypeName() == actors[Bottle] && !a->mRemoved && int(a->getDimensionId()) == dimension)
                lamps.push_back({pos.x, pos.y + .25f, pos.z, 5});
            auto rot = a->getRotation();
            auto& sample = (it++)->second;
            if (!sample.ready) {
                sample = {pos, rot, true};
                if (snapshot()[rule::numbers])
                    ll::mod::NativeMod::current()->getLogger().info("BT test flight tracked");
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
        if (holding && current.session == session.load()) send(Op::Cancel);
        holding = rDown = false;
        press = armAt = releaseAt = 0;
    }
    unsigned displayFrames = 0;
    Kind previousKind = Unknown;
    int previousSlot = -1;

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

    static void clock(Player& player, float pose, float cancel, float force) {
        auto& map = *player.mMolangVariables;
        static const HashedString state("variable.bt_clock"), shortName("bt_clock"), c("variable.bt_cancel"),
            cs("bt_cancel"), power("variable.bt_power"), ps("bt_power");
        publish(map, state, pose);
        publish(map, shortName, pose);
        publish(map, c, cancel);
        publish(map, cs, cancel);
        publish(map, power, force);
        publish(map, ps, force);
    }
    void others(Player& local, bool simulation) {
        {
            std::lock_guard guard(lock);
            for (auto& [id, r] : pending)
                observers.insert_or_assign(id, r);
            pending.clear();
        }
        auto now = millis();
        for (auto it = observers.begin(); it != observers.end();) {
            auto& [data, arrival] = it->second;
            auto* p = local.getLevel().getPlayer(it->first);
            auto age = now - arrival;
            auto phase = data.phase;
            auto elapsed = data.age + (phase == BottlePose::Preparing ? unsigned(age) : 0u);
            bool bottle = data.kind == Bottle;
            auto pose = bottle ? bottlePose(elapsed, data.held)
                               : poseTime(elapsed + 1, 1, data.armed ? data.armed + 1 : 0, 0);
            unsigned duration = returnDuration(pose, bottle);
            bool done = age > 1500 || data.session != session.load() ||
                        (phase == BottlePose::Throw && age >= recoveryMs) ||
                        (phase == BottlePose::Cancel && age >= duration);
            if (p && (p->getDimensionId() != local.getDimensionId() || !p->isAlive() ||
                      identify(p->getSelectedItem().getTypeName()) != Kind(data.kind)))
                done = true;
            if (simulation && !done && p && bottle && phase != BottlePose::Throw) {
                float cancel = phase == BottlePose::Cancel ? (pose < .365f ? -1.f : float(age) / duration) : 0.f;
                auto brightness = bottleLight(pose, cancel);
                auto at = p->getEyePos() + p->getViewVector(1.f) * .36f;
                if (brightness) lamps.push_back({at.x, at.y - .25f, at.z, int(brightness)});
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
                      done ? 0.f : Action::progress(std::min(elapsed, data.held)));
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
        if (!p) {
            if (holding) interrupt();
            return;
        }
        others(*p, simulation);
        if (simulation && session.load()) audio::tick(*p, session.load(), snapshot()[rule::numbers]);
        if (switchTo >= 0 && (millis() >= cancelAt + returnMs() || !playable(*ci))) completeSwitch(*p);
        if (focusInterrupted.exchange(false) || (holding && !playable(*ci))) interrupt();
        auto selected = identify(p->getSelectedItem().getTypeName());
        // The authority consumes the last item on Arm. Keep accepting Release
        // on that empty slot until the fuse expires or the player changes slots.
        bool lastArmed =
            armAt && !releaseAt && p->getSelectedItem().isNull() && p->getSelectedItemSlot() == current.slot;
        bool active = session.load() && (selected != Unknown || lastArmed);
        if (!active && !equipped && !press) return;
        auto now = millis();
        bool committed = armAt || releaseAt;
        if (!active || (press && ((!lastArmed && selected != kind) || p->getSelectedItemSlot() != current.slot)) ||
            (armAt && now >= armAt + heldRules.fuseFor(kind) * 50 && !releaseAt) ||
            (press && now > press + 30000 && !releaseAt)) {
            interrupt();
        }
        if (releaseAt && now >= releaseAt + recoveryMs) press = armAt = releaseAt = 0;
        float frame = poseTime(now, press, armAt, releaseAt);
        if (selected != kind || now >= cancelAt + returnMs()) cancelAt = 0;
        float cancel = cancelAt ? float(now - cancelAt) / returnMs() : 0;
        if (cancelAt)
            frame = retract(cancelFrom, cancel, selected == Bottle);
        else if (selected == Bottle && press && (!releaseAt || now < releaseAt))
            frame = bottlePose(unsigned(now - press), releasedMs);
        static const HashedString swing("variable.bt_ring");
        static const HashedString swingShort("bt_ring");
        if (previousSlot != p->getSelectedItemSlot() || selected != previousKind) {
            using audio::Cue;
            if (session.load() && previousKind != Unknown && !lastArmed && !committed && p->isAlive())
                audio::play(Cue(unsigned(Cue::StowFrag) + previousKind), p->getEyePos(), .47f);
            if (active && selected != Unknown && p->isAlive())
                audio::play(Cue(unsigned(Cue::DrawFrag) + selected), p->getEyePos(), .64f);
            drawnAt = now;
            nextMotion = now + 360;
            motion = {};
            prevLift = prevSway = 0;
            ring = {};
            swingSamples = {};
            liquid = {};
        }
        previousKind = selected;
        previousSlot = p->getSelectedItemSlot();
        bool showRing = active && selected != Bottle && (preferences.load() & 256);
        if (simulation) {
            const auto velocity = p->getVelocity();
            prevLift = motion.lift;
            prevSway = motion.sway;
            motion.step(velocity.x, velocity.y, velocity.z, p->getRotation().y, p->isSprinting(), p->isSneaking());
            if (active && selected == Bottle)
                liquid.step(velocity.x, velocity.y, velocity.z, p->getRotation().y, p->getRotation().x);
            if (showRing)
                swingSamples.push(ring.step(velocity.x, velocity.z, p->getRotation().y, frame));
            else {
                ring = {};
                swingSamples = {};
            }
            if (holding && !sleeve && now >= press + thresholdMs) {
                sleeve = true;
                audio::play(audio::Cue::Sleeve, p->getEyePos(), .37f);
            }
            if (active && p->isAlive() && now >= nextMotion && !cancelAt && !releaseAt && playable(*ci)) {
                bool bottle = selected == Bottle;
                float impulse = bottle ? std::hypot(liquid.side.rate, liquid.forward.rate) : std::abs(ring.rate);
                if ((bottle || showRing) && impulse > (bottle ? 16.f : 19.f)) {
                    audio::play(bottle ? audio::Cue::Slosh : audio::Cue::Jingle, p->getEyePos(),
                                std::min(.8f, impulse * .012f));
                    nextMotion = now + (bottle ? 540 : 430) + now % 170;
                }
            }
            if (active) return;
        }
        if (holding) ++displayFrames;
        float angle = showRing ? swingSamples.render(alpha, frame) : 0;
        auto& map = *p->mMolangVariables;
        float power = press ? Action::progress(std::min(unsigned(now - press), releasedMs)) : 0;
        clock(*p, frame, selected == Bottle && cancelFrom < .365f ? -cancel : cancel, power);
        static const HashedString draw("variable.bt_draw"), sway("variable.bt_sway"), lift("variable.bt_lift");
        float t = std::clamp(alpha, 0.f, 1.f);
        float lower = cancelAt ? smooth((cancel - .68f) / .32f) : 1 - smooth(float(now - drawnAt) / 235);
        publish(map, draw, active ? lower : 0.f);
        publish(map, sway, active ? std::lerp(prevSway, motion.sway, t) : 0.f);
        publish(map, lift, active ? std::lerp(prevLift, motion.lift, t) : 0.f);
        if (selected == Bottle) {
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

    void send(Op op) {
        current.held = static_cast<unsigned>(std::min<uint64_t>(65535, millis() - press));
        if (op == Op::Begin) displayFrames = 0;
        if (op == Op::Release && heldRules[rule::numbers])
            ll::mod::NativeMod::current()->getLogger().info("BT test frames={} duration_ms={}", displayFrames,
                                                            current.held);
        if (op == Op::Begin) current.held = (preferences.load() & 512) ? 0 : 1;
        current.op = op;
        Request pkt;
        pkt.encode(current);
        pkt.sendToServer();
    }
    void click(ll::event::MouseInputEvent& e) {
        if (overlay::mouse(e)) {
            if (holding) interrupt();
            return;
        }
        if (e.actionButtonId() == MouseAction::ActionWheel && !e.isCancelled()) {
            if (switchTo >= 0) {
                auto ci = ll::service::getClientInstance();
                if (ci && playable(*ci))
                    if (auto* p = ci->getLocalPlayer()) completeSwitch(*p);
            }
            if (holding) hotbarIntent = millis() + 130;
        }
        if (e.actionButtonId() != 1) return;
        auto client = ll::service::getClientInstance();
        if (e.isCancelled() || !client || !playable(*client) || focusInterrupted.exchange(false)) {
            if (holding) interrupt();
            return;
        }
        if (!e.buttonData()) {
            if (holding) {
                holding = false;
                if (current.session == session.load()) {
                    send(Op::Release);
                    releasedMs = current.held;
                    releaseAt =
                        std::max(millis(), press + (kind == Bottle ? bottleReady(releasedMs) : prepareTicks * 50));
                    auto cooldown =
                        creativeEditor && heldRules[rule::noCooldown] ? 0u : heldRules.ticks(rule::cooldown);
                    readyAt = releaseAt + recoveryDelay(cooldown);
                }
                e.cancel();
            }
            return;
        }
        if (holding) {
            e.cancel();
            return;
        }
        auto id = session.load();
        if (!id || e.isCancelled()) return;
        auto* p = client->getLocalPlayer();
        if (!p) return;
        if (switchTo >= 0) completeSwitch(*p);
        // Survives slot changes and focus interrupts. Never queue a buffered throw.
        if (millis() < readyAt && identify(p->getSelectedItem().getTypeName()) != Unknown &&
            snapshot()[rule::enabled]) {
            e.cancel();
            return;
        }
        kind = identify(p->getSelectedItem().getTypeName());
        heldRules = snapshot();
        if (kind == Unknown || !heldRules[rule::enabled]) return;
        current = {id, ++nextAction, 0, static_cast<unsigned char>(p->getSelectedItemSlot()), Op::Begin};
        holding = true;
        sleeve = false;
        press = millis();
        cancelAt = 0;
        releasedMs = 30000;
        armAt = releaseAt = 0;
        send(Op::Begin);
        e.cancel();
    }

  public:
    std::atomic<uint32_t> session{0};
    bool deferSwitch(PlayerInventory& inventory, int slot) {
        auto ci = ll::service::getClientInstance();
        auto* p = ci ? ci->getLocalPlayer() : nullptr;
        if (!p || p->mInventory.get() != &inventory) return false;
        hotbarIntent = 0;
        if (!holding || armAt || releaseAt || !playable(*ci) || !p->isAlive() ||
            current.session != session.load() || current.slot != p->getSelectedItemSlot() ||
            kind != identify(p->getSelectedItem().getTypeName()) || slot == current.slot || millis() < press + 110)
            return false;
        interrupt();
        switchTo = slot;
        return true;
    }
    void frame(float alpha) {
        if (session.load()) animate(false, alpha);
    }
    void observe(BottlePose::Data const& data) {
        std::lock_guard guard(lock);
        if (!session.load() || data.session != session.load() || data.age > 30000 || data.held > 65535 ||
            data.kind >= Unknown || data.armed > 30000 || data.phase > BottlePose::Cancel || pending.size() >= 256)
            return;
        pending.insert_or_assign(ActorUniqueID{data.owner}, Remote{data, millis()});
    }
    void receive(Settings::Data const& data) {
        {
            std::lock_guard guard(lock);
            if (!session.load() || session.load() != data.session || data.rules.error()) return;
            rules = data.rules;
            creativeEditor = (data.permissions & Creative) != 0;
        }
        overlay::receive(data);
    }
    bool load() {
        overlay::load(preferences);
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
        focused = true;
        tick = bus.emplaceListener<ll::event::ClientLevelTickEvent>([this](auto& e) {
            lamps.clear();
            animate(true, 0);
            auto ci = ll::service::getClientInstance();
            if (auto* local = ci ? ci->getLocalPlayer() : nullptr)
                sampleFlights(e.level(), int(local->getDimensionId()));
            if (session.load()) fireview::tick(e.level(), session.load(), preferences.load(), lamps);
        });
        mouse =
            bus.emplaceListener<ll::event::MouseInputEvent>([this](ll::event::MouseInputEvent& e) { click(e); });
        key = bus.emplaceListener<ll::event::KeyInputEvent>([this](ll::event::KeyInputEvent& e) {
            if (overlay::key(e)) {
                bDown = false;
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
            if (!e.isDown() && bDown) bDown = false;
            if (e.keyCode() == int(prefs & 255) && e.isDown() && ((GetKeyState(VK_MENU) & 0x8000) != 0)) {
                auto ci = ll::service::getClientInstance();
                if (!ci || !playable(*ci) || e.isCancelled()) return;
                e.cancel();
                if (bDown) return;
                if (holding) interrupt();
                bDown = true;
                if (auto s = session.load()) {
                    overlay::open(s);
                } else if (auto* who = ci->getLocalPlayer())
                    who->sendMessage("BedrockThrow · 当前世界未连接到兼容服务端");
                return;
            }
            if (e.keyCode() != 'R') return;
            bool edge = e.isDown() && !rDown;
            rDown = e.isDown();
            if (!holding || current.session != session.load()) return;
            auto ci = ll::service::getClientInstance();
            if (!ci || !playable(*ci) || e.isCancelled()) {
                interrupt();
                return;
            }
            if (edge && heldRules.canCook(kind) && !armAt && millis() >= press + prepareTicks * 50) {
                armAt = millis();
                send(Op::Arm);
            }
            e.cancel();
        });
        exit = bus.emplaceListener<ll::event::ClientExitLevelEvent>([this](ll::event::ClientExitLevelEvent&) {
            session = 0;
            readyAt = 0;
            creativeEditor = false;
            {
                std::lock_guard guard(lock);
                rules = {};
                pending.clear();
                observers.clear();
                cancelAt = 0;
            }
            fireview::clear();
            overlay::leave();
            clearFlights();
            audio::clear();
            switchTo = previousSlot = -1;
            previousKind = Unknown;
            hotbarIntent = 0;
            equipped = bDown = false;
            press = armAt = releaseAt = 0;
            holding = rDown = false;
        });
        if (mouse && key && exit && tick && overlay::enable() && startIntegrated()) return true;
        disable();
        return false;
    }
    bool disable() {
        Hotbar::unhook();
        audio::clear();
        ObserveFlight::unhook();
        Graphics::unhook();
        FocusLost::unhook();
        FocusGained::unhook();
        clearFlights();
        fireview::clear();
        overlay::disable();
        stopIntegrated();
        for (auto* p : {&mouse, &key, &exit, &tick}) {
            if (*p) ll::event::EventBus::getInstance().removeListener(*p);
            p->reset();
        }
        holding = rDown = false;
        session = 0;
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
    void handlePacket(NetworkIdentifier const&, NetEventCallback&, ll::network::PacketSide,
                      BottlePose const& packet) const {
        client.observe(packet.data);
    }
};
struct ConfigHandler final
    : ll::network::PacketHandlerBase<ConfigHandler, Settings, ll::network::PacketSide::Client> {
    void handlePacket(NetworkIdentifier const&, NetEventCallback&, ll::network::PacketSide,
                      Settings const& pkt) const {
        client.receive(pkt.data);
    }
};
struct Greeting final : ll::network::PacketHandlerBase<Greeting, Hello, ll::network::PacketSide::Client> {
    void handlePacket(NetworkIdentifier const&, NetEventCallback&, ll::network::PacketSide,
                      Hello const& packet) const {
        if (!packet.valid(0)) return;
        client.session = packet.serial();
        Hello reply;
        reply.setSerial(packet.serial());
        reply.bytes[3] = 1;
        reply.sendToServer();
        ll::mod::NativeMod::current()->getLogger().info("BT protocol 1 server greeting " BT_VERSION);
    }
};
} // namespace bt
LL_REGISTER_MOD(bt::Client, bt::client)
