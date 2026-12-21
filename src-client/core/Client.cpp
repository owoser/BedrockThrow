// SPDX-License-Identifier: GPL-3.0-only
#include "protocol/Input.h"
#include "state/Action.h"
#include "state/RingSwing.h"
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

namespace bt {
class Client {
    ll::event::ListenerPtr mouse, key, exit, tick;
    Input current;
    uint64_t press = 0;
    uint32_t nextAction = 0;
    bool holding = false, rDown = false;
    uint64_t releaseAt = 0, armAt = 0;
    bool equipped = false;
    RingSwing ring;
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

    // Presentation only. The server owns inventory, fuse and flight.
    void animate() {
        auto ci = ll::service::getClientInstance();
        auto* p = ci ? ci->getLocalPlayer() : nullptr;
        if (!p) return;
        bool active = session.load() && p->getSelectedItem().getTypeName() == itemId;
        if (!active && !equipped) return;
        auto now = millis();
        if (!active || (press && p->getSelectedItemSlot() != current.slot) ||
            (armAt && now >= armAt + fuseTicks * 50 && !releaseAt) ||
            (press && now > press + 30000 && !releaseAt)) {
            if (holding && current.session == session.load()) send(Op::Cancel);
            holding = false;
            press = armAt = releaseAt = 0;
        }
        float phase = !press ? 0 : releaseAt && now >= releaseAt ? 3 : armAt ? 2 : 1;
        if (phase == 3 && now - releaseAt > 520) {
            phase = 0;
            press = armAt = releaseAt = 0;
        }
        float frame = phase == 0   ? 0.f
                      : phase == 3 ? 1.f + float(now - releaseAt) / 1000.f
                      : phase == 2 ? .7f + std::min(.25f, float(now - armAt) / 1000.f)
                                   : std::min(.65f, float(now - press) / 1000.f);
        static const HashedString state("variable.bt_clock");
        static const HashedString shortName("bt_clock");
        static const HashedString swing("variable.bt_ring");
        static const HashedString swingShort("bt_ring");
        if (!equipped || !active || previousSlot != p->getSelectedItemSlot()) ring = {};
        previousSlot = p->getSelectedItemSlot();
        const auto velocity = p->getVelocity();
        const float angle = active ? ring.step(velocity.x, velocity.z, p->getRotation().y, frame) : 0.f;
        auto& map = *p->mMolangVariables;
        publish(map, state, frame);
        publish(map, shortName, frame);
        publish(map, swing, angle);
        publish(map, swingShort, angle);
        equipped = active;
    }

    void send(Op op) {
        current.held = static_cast<unsigned>(std::min<uint64_t>(65535, millis() - press));
        current.op = op;
        Request pkt;
        pkt.encode(current);
        pkt.sendToServer();
    }
    void click(ll::event::MouseInputEvent& e) {
        if (e.actionButtonId() != 1) return;
        if (!e.buttonData()) {
            if (holding) {
                holding = false;
                if (current.session == session.load()) {
                    send(Op::Release);
                    releaseAt = std::max(millis(), press + prepareTicks * 50);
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
        auto client = ll::service::getClientInstance();
        if (!client || !client->isInGameInputEnabled()) return;
        auto* p = client->getLocalPlayer();
        if (!p || p->getSelectedItem().getTypeName() != itemId) return;
        current = {id, ++nextAction, 0, static_cast<unsigned char>(p->getSelectedItemSlot()), Op::Begin};
        holding = true;
        press = millis();
        armAt = releaseAt = 0;
        send(Op::Begin);
        e.cancel();
    }

  public:
    std::atomic<uint32_t> session{0};
    bool load() {
        ll::mod::NativeMod::current()->getLogger().info("BedrockThrow client " BT_VERSION " loaded");
        return true;
    }
    bool enable() {
        auto& bus = ll::event::EventBus::getInstance();
        tick = bus.emplaceListener<ll::event::ClientLevelTickEvent>([this](auto&) { animate(); });
        mouse =
            bus.emplaceListener<ll::event::MouseInputEvent>([this](ll::event::MouseInputEvent& e) { click(e); });
        key = bus.emplaceListener<ll::event::KeyInputEvent>([this](ll::event::KeyInputEvent& e) {
            if (e.keyCode() != 'R') return;
            bool edge = e.isDown() && !rDown;
            rDown = e.isDown();
            if (!holding || current.session != session.load()) return;
            auto ci = ll::service::getClientInstance();
            if (!ci || !ci->isInGameInputEnabled()) return;
            if (edge && !armAt && millis() >= press + prepareTicks * 50) {
                armAt = millis();
                send(Op::Arm);
            }
            e.cancel();
        });
        exit = bus.emplaceListener<ll::event::ClientExitLevelEvent>([this](ll::event::ClientExitLevelEvent&) {
            session = 0;
            equipped = false;
            press = armAt = releaseAt = 0;
            holding = rDown = false;
        });
        if (mouse && key && exit && tick) return true;
        disable();
        return false;
    }
    bool disable() {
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
