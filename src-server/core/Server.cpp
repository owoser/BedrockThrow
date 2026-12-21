// SPDX-License-Identifier: GPL-3.0-only
#include "Game.h"
#include "ll/api/event/EventBus.h"
#include "ll/api/event/player/PlayerJoinEvent.h"
#include "ll/api/event/player/PlayerDisconnectEvent.h"
#include "ll/api/event/world/ServerLevelTickEvent.h"
#include "ll/api/mod/RegisterHelper.h"
#include "mc/network/NetworkIdentifier.h"
#include <mutex>
#include <unordered_map>

namespace bt {
class Server {
    struct Connection {
        uint32_t challenge;
        uint64_t deadline;
        bool ready = false;
        std::vector<TimedInput> queue;
    };
    std::mutex guard;
    std::unordered_map<NetworkIdentifier, Connection> peers;
    ll::event::ListenerPtr join, leave, tick;
    uint64_t now = 0;
    uint32_t serial = 0;

    void onJoin(Player& p) {
        Hello greeting;
        {
            std::lock_guard lock(guard);
            greeting.setSerial(++serial);
            peers.insert_or_assign(p.getNetworkIdentifier(), Connection{serial, now + 200});
        }
        greeting.sendTo(p);
    }

    void advance(Level& level) {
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
            uint32_t session;
            std::vector<TimedInput> batch;
            {
                std::lock_guard lock(guard);
                auto it = peers.find(p.getNetworkIdentifier());
                if (it == peers.end() || !it->second.ready) return true;
                session = it->second.challenge;
                batch.swap(it->second.queue);
            }
            game::input(p, session, now, batch);
            return true;
        });
        game::step(level, now);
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
    }

  public:
    void enqueue(NetworkIdentifier const& id, Input input) {
        std::lock_guard lock(guard);
        auto it = peers.find(id);
        if (it == peers.end() || !it->second.ready || it->second.challenge != input.session ||
            it->second.queue.size() >= 16)
            return;
        it->second.queue.push_back({input, millis()});
    }
    void acknowledge(NetworkIdentifier const& id, Hello const& message) {
        std::lock_guard lock(guard);
        auto it = peers.find(id);
        if (it == peers.end() || it->second.ready || !message.valid(1) || message.serial() != it->second.challenge)
            return;
        it->second.ready = true;
        ll::mod::NativeMod::current()->getLogger().info("BT protocol 1 client acknowledged " BT_VERSION);
    }
    bool load() {
        ll::mod::NativeMod::current()->getLogger().info("BedrockThrow server " BT_VERSION " loaded");
        return true;
    }
    bool enable() {
        auto& bus = ll::event::EventBus::getInstance();
        join = bus.emplaceListener<ll::event::PlayerJoinEvent>(
            [this](ll::event::PlayerJoinEvent& e) { onJoin(e.self()); });
        leave = bus.emplaceListener<ll::event::PlayerDisconnectEvent>([this](ll::event::PlayerDisconnectEvent& e) {
            std::lock_guard lock(guard);
            auto it = peers.find(e.self().getNetworkIdentifier());
            if (it != peers.end()) {
                game::leave(it->second.challenge);
                peers.erase(it);
            }
        });
        tick = bus.emplaceListener<ll::event::ServerLevelTickEvent>(
            [this](ll::event::ServerLevelTickEvent& e) { advance(e.level()); });
        if (join && leave && tick) return true;
        disable();
        return false;
    }
    bool disable() {
        for (auto* listener : {&join, &leave, &tick}) {
            if (*listener) ll::event::EventBus::getInstance().removeListener(*listener);
            listener->reset();
        }
        std::lock_guard lock(guard);
        peers.clear();
        game::clear();
        return true;
    }
};
static Server server;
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
LL_REGISTER_MOD(bt::Server, bt::server)
