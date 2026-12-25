// SPDX-License-Identifier: GPL-3.0-only
#include "LoaderVersion.h"
#include "Game.h"
#include "Effects.h"
#include "Flash.h"
#include "Perception.h"
#include "Panel.h"
#include "Scope.h"
#include "Trajectory.h"
#include "visibility/Visibility.h"
#include "pack/Registry.h"
#include "pack/Commands.h"
#include "ll/api/event/command/ServerCommandRegisterEvent.h"
#include "ll/api/event/server/ServerStoppingEvent.h"
#include "ll/api/event/EventBus.h"
#include "ll/api/event/player/PlayerJoinEvent.h"
#include "ll/api/event/player/PlayerDisconnectEvent.h"
#include "ll/api/event/world/ServerLevelTickEvent.h"
#include "ll/api/mod/RegisterHelper.h"
#include "mc/common/SubClientId.h"
#include "mc/network/NetworkIdentifier.h"
#include <mutex>
#include <unordered_map>

namespace bt {
class Server {
    struct Connection {
        uint32_t challenge = 0;
        uint32_t session = 0;
        uint32_t request = 0;
        uint64_t deadline = 0;
        Tick nextConfirm = 0;
        bool ready = false, synced = false;
        Tick nextPanel = 0;
        std::optional<Change::Data> pending;
        std::vector<TimedInput> queue;
    };
    std::mutex guard;
    std::unordered_map<NetworkIdentifier, Connection> peers;
    ll::event::ListenerPtr join, leave, tick, stop;
    uint64_t now = 0;
    uint32_t serial = 0;
    Level* activeLevel = nullptr;
    bool loadAttempted = false, registryReady = false;
#ifdef BT_CLIENT
    // Re-bound by LL for every integrated-server world. Never cache a
    // CommandHandle or CommandRegistry reference across world lifecycles.
    ll::event::ListenerPtr commandRegister;
#endif

    void onJoin(Player& p) {
        if (!registryReady || p.getLevel().isClientSide()) return;
        std::optional<Hello> greeting;
        auto const actorId = p.getOrCreateUniqueID().rawID;
        {
            std::lock_guard lock(guard);
            if (peers.contains(p.getNetworkIdentifier())) return;
            if (++serial == 0) ++serial;
            greeting.emplace();
            greeting->setOp(Hello::OpGreeting);
            greeting->setSerial(serial);
            Connection connection;
            connection.challenge = serial;
            connection.deadline = now + 200;
            peers.insert_or_assign(p.getNetworkIdentifier(), std::move(connection));
        }
        bt::scope::forget(actorId);
        bt::visibility::forget(actorId);
        greeting->sendTo(p);
    }

    void advance(Level& level) {
        if (!registryReady || level.isClientSide()) return;
        // Dimension travel keeps the same Level. Only a replaced world resets scope bindings.
        if (activeLevel && activeLevel != &level) reset();
        activeLevel = &level;
        panel::enter(level);
        std::vector<NetworkIdentifier> expired;
        {
            std::lock_guard lock(guard);
            ++now;
            for (auto const& [id, c] : peers)
                if (!c.ready && c.deadline <= now) expired.push_back(id);
            for (auto const& id : expired)
                peers.erase(id);
        }
        level.forEachPlayer([&](Player& p) {
#ifdef BT_CLIENT
            if (p.mIsHostingPlayer) onJoin(p);
#endif
            bool sync = false;
            std::optional<Change::Data> change;
            uint32_t session;
            std::vector<TimedInput> batch;
            {
                std::lock_guard lock(guard);
                auto it = peers.find(p.getNetworkIdentifier());
                if (it == peers.end() || !it->second.ready) return true;
                session = it->second.session;
                auto& connection = it->second;
                sync = !connection.synced;
                connection.synced = true;
                batch.swap(connection.queue);
                change = std::exchange(connection.pending, std::nullopt);
            }
            if (change)
                panel::update(p, *change);
            else if (sync)
                panel::sync(p, session);
            game::input(p, session, now, batch);
            return true;
        });
        game::step(level, now);
        trajectory::tick(level, now);
        bt::visibility::tick(level);
#ifdef BT_CLIENT
        // Incompatible LAN guests cannot throw. Never disconnect the local host.
        return;
#else
        if (expired.empty()) return;
        std::vector<mce::UUID> targets;
        level.forEachPlayer([&](Player& p) {
            if (std::find(expired.begin(), expired.end(), p.getNetworkIdentifier()) != expired.end())
                targets.push_back(p.getUuid());
            return true;
        });
        for (auto const& uid : targets) {
            if (auto* p = level.getPlayer(uid)) p->disconnect("BedrockThrow " BT_VERSION " client required");
        }
#endif
    }
    void reset() {
        activeLevel = nullptr;
        bt::scope::clear();
        bt::visibility::clear();
        {
            std::lock_guard lock(guard);
            peers.clear();
        }
        game::clear();
        trajectory::clear();
        perception::clear();
        panel::clear();
    }

  public:
    uint32_t sessionOf(Player& p) {
        std::lock_guard lock(guard);
        auto it = peers.find(p.getNetworkIdentifier());
        return it != peers.end() && it->second.ready ? it->second.session : 0;
    }
    void configure(NetworkIdentifier const& id, Change::Data const& request) {
        std::lock_guard lock(guard);
        auto it = peers.find(id);
        if (it == peers.end()) return;
        auto& c = it->second;
        if (!c.ready || request.session != c.session || c.pending || now < c.nextPanel) return;
        c.pending = request;
        c.nextPanel = now + (request.op == EditOp::Refresh ? 1 : 6);
    }
    void enqueue(NetworkIdentifier const& id, Input input) {
        std::lock_guard lock(guard);
        auto it = peers.find(id);
        if (it == peers.end() || !it->second.ready || it->second.session != input.session ||
            it->second.queue.size() >= 16)
            return;
        it->second.queue.push_back({input, millis()});
    }
    void acknowledge(NetworkIdentifier const& id, Hello const& message) {
        if (!registryReady) return;
        std::optional<Hello> confirmation;
        {
            std::lock_guard lock(guard);
            auto it = peers.find(id);
            if (it == peers.end() || !message.valid(Hello::OpAck) || !message.requestId() ||
                message.serial() != it->second.challenge)
                return;
            auto& connection = it->second;
            if (connection.ready) {
                if (connection.request != message.requestId() || now < connection.nextConfirm) return;
            } else {
                auto request = message.requestId();
                auto session = allocateSessionId(
                    connection.challenge, request,
                    [this](uint32_t candidate) {
                        for (auto const& [peerId, peer] : peers) {
                            (void)peerId;
                            if (peer.ready && peer.session == candidate) return true;
                        }
                        return false;
                    });
                if (!session) return;
                connection.ready = true;
                connection.request = request;
                connection.session = session;
                ll::mod::NativeMod::current()->getLogger().info(
                    "BT protocol gen={} client acknowledged " BT_VERSION, int(Hello::ProtocolGeneration));
            }
            connection.nextConfirm = now + 2;
            confirmation.emplace();
            confirmation->setOp(Hello::OpConfirm);
            confirmation->setSerial(connection.session);
            confirmation->setRequestId(connection.request);
        }
        if (confirmation) confirmation->sendToClient(id, SubClientId::PrimaryClient);
    }
    bool load() {
        if (!::bedrock_throw::checkLoaderVersion()) return false;
        if (!loadAttempted) {
            loadAttempted = true;
            registryReady = pack::activate();
        }
        if (!registryReady) {
            ll::mod::NativeMod::current()->getLogger().error(
                "Pack registry unavailable; refusing to enter client handshake");
            return false;
        }
        ll::mod::NativeMod::current()->getLogger().info("BedrockThrow server " BT_VERSION " loaded");
        return true;
    }
    bool enable() {
        if (!registryReady) return false;
        if (!effects::installMessages()) return false;
        if (!flash::installMessages()) {
            effects::uninstallMessages();
            return false;
        }
        if (!perception::enable()) {
            auto hooks = perception::hookStatus();
            ll::mod::NativeMod::current()->getLogger().error(
                "Perception hooks unavailable: canSee={} setTarget={}", hooks.canSeeAvailable,
                hooks.setTargetAvailable);
            flash::uninstallMessages();
            effects::uninstallMessages();
            return false;
        }
        if (!trajectory::enable()) {
            trajectory::disable();
            trajectory::clear();
            perception::disable();
            flash::uninstallMessages();
            effects::uninstallMessages();
            return false;
        }
        if (!bt::visibility::enable()) {
            bt::visibility::disable();
            trajectory::disable();
            trajectory::clear();
            perception::disable();
            flash::uninstallMessages();
            effects::uninstallMessages();
            return false;
        }
        auto& bus = ll::event::EventBus::getInstance();
#ifdef BT_CLIENT
        // LL clears and rebuilds the server CommandRegistrar for every world.
        // Run after LL's builtin listener so our handles are recreated against
        // the fresh registry rather than reusing destroyed signatures.
        commandRegister = bus.emplaceListener<ll::event::command::ServerCommandRegisterEvent>(
            [](ll::event::command::ServerCommandRegisterEvent& event) {
                if (event.isClientHostedServer()) bt::commands::setup();
            },
            ll::event::EventPriority::Low);
#endif
        join = bus.emplaceListener<ll::event::PlayerJoinEvent>(
            [this](ll::event::PlayerJoinEvent& e) { onJoin(e.self()); });
        leave = bus.emplaceListener<ll::event::PlayerDisconnectEvent>([this](ll::event::PlayerDisconnectEvent& e) {
            auto const actorId = e.self().getOrCreateUniqueID().rawID;
            bt::scope::forget(actorId);
            bt::visibility::forget(actorId);
            std::lock_guard lock(guard);
            auto it = peers.find(e.self().getNetworkIdentifier());
            if (it != peers.end()) {
                panel::forget(it->second.session);
                game::leave(it->second.session);
                peers.erase(it);
            }
        });
        tick = bus.emplaceListener<ll::event::ServerLevelTickEvent>(
            [this](ll::event::ServerLevelTickEvent& e) { advance(e.level()); });
        stop = bus.emplaceListener<ll::event::ServerStoppingEvent>([this](auto&) { reset(); });
#ifdef BT_CLIENT
        if (commandRegister && join && leave && tick && stop) return true;
#else
        if (join && leave && tick && stop) {
            bt::commands::setup();
            return true;
        }
#endif
        disable();
        return false;
    }
    bool disable() {
        bt::visibility::disable();
        trajectory::disable();
        perception::disable();
        flash::uninstallMessages();
        effects::uninstallMessages();
#ifdef BT_CLIENT
        if (commandRegister) ll::event::EventBus::getInstance().removeListener(commandRegister);
        commandRegister.reset();
#endif
        for (auto* listener : {&join, &leave, &tick, &stop}) {
            if (*listener) ll::event::EventBus::getInstance().removeListener(*listener);
            listener->reset();
        }
        reset();
        return true;
    }
};
static Server server;
uint32_t panel::sessionOf(Player& p) { return server.sessionOf(p); }
struct ChangeHandler final
    : ll::network::PacketHandlerBase<ChangeHandler, Change, ll::network::PacketSide::Server> {
    void handlePacket(NetworkIdentifier const& id, NetEventCallback&, ll::network::PacketSide,
                      Change const& pkt) const {
        server.configure(id, pkt.data);
    }
};
struct InputHandler final
    : ll::network::PacketHandlerBase<InputHandler, Request, ll::network::PacketSide::Server> {
    void handlePacket(NetworkIdentifier const& id, NetEventCallback&, ll::network::PacketSide,
                      Request const& packet) const {
        server.enqueue(id, packet.decode());
    }
};
struct Ack final : ll::network::PacketHandlerBase<Ack, Hello, ll::network::PacketSide::Server> {
    void handlePacket(NetworkIdentifier const& id, NetEventCallback&, ll::network::PacketSide,
                      Hello const& packet) const {
        server.acknowledge(id, packet);
    }
};
} // namespace bt
#ifdef BT_SERVER
LL_REGISTER_MOD(bt::Server, bt::server)
#else
namespace bt {
bool startIntegrated() { return server.load() && server.enable(); }
void stopIntegrated() { server.disable(); }
} // namespace bt
#endif
