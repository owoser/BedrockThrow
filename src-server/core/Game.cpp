// SPDX-License-Identifier: GPL-3.0-only
#include "Game.h"
#include "mc/server/ServerPlayer.h"
#include "mc/world/level/Level.h"
#include "ll/api/service/Bedrock.h"
#include "mc/world/level/Spawner.h"
#include "mc/world/actor/ActorDefinitionIdentifier.h"
#include "ll/api/mod/NativeMod.h"
#include "mc/network/packet/SetTitlePacket.h"
#include "mc/world/item/ItemStack.h"
#include "mc/world/level/BlockSource.h"
#include "mc/world/level/ShapeType.h"
#include "mc/world/level/dimension/Dimension.h"
#include "mc/world/phys/HitResult.h"
#include <cmath>
#include <optional>
#include <unordered_map>

namespace bt {
namespace {
auto& log() { return ll::mod::NativeMod::current()->getLogger(); }
void hud(Player& p, std::string const& line) {
    SetTitlePacket(SetTitlePacketPayload::TitleType::Actionbar, line, std::nullopt).sendTo(p);
}
struct Held {
    Action action;
    uint32_t id;
    int slot, dimension;
    Vec3 eye, direction;
    std::unique_ptr<ItemStack> original;
    bool lastItem = false, visible = false;

    bool valid(Player& p) const {
        if (!p.isAlive() || p.getPlayerGameType() == GameType::Spectator || int(p.getDimensionId()) != dimension)
            return false;
        auto const& stack = p.getSelectedItem();
        if (lastItem && stack.isNull() && slot == p.getSelectedItemSlot()) return true;
        return slot == p.getSelectedItemSlot() && !stack.isNull() && stack.getTypeName() == itemId &&
               (action.deadline || original->matchesNetIdVariant(stack));
    }
    void consume(Player& p) {
        if (p.getPlayerGameType() == GameType::Creative) return;
        ItemStack stack(p.getSelectedItem());
        lastItem = stack.mCount == 1;
        if (lastItem)
            p.setSelectedItem(ItemStack::EMPTY_ITEM());
        else {
            stack.remove(1);
            p.setSelectedItem(stack);
        }
        p.sendInventory(true);
    }
};
struct Flight {
    int dimension;
    Vec3 pos, velocity;
    Tick end;
    bool resting = false;
    std::optional<ActorUniqueID> model;
    float angle = 0;
    bool attempted = false;
    void removeModel(Level& level) {
        if (model) {
            if (auto* actor = level.fetchEntity(*model, false)) actor->remove();
            model.reset();
        }
    }
    void render(Level& level, BlockSource& region) {
        // This actor never owns collision, damage or timing.
        if (!attempted) {
            attempted = true;
            ActorDefinitionIdentifier type("bedrock_throw:m67_flight");
            auto* actor = level.getSpawner().spawnMob(region, type, nullptr, pos, false, false, false);
            if (!actor) {
                log().warn("Missing M67 flight actor. Check behavior pack.");
                return;
            }
            model = actor->getOrCreateUniqueID();
        }
        if (!model) return;
        if (auto* actor = level.fetchEntity(*model, false)) {
            if (!resting) angle = std::fmod(angle + 24.f, 360.f);
            actor->moveTo(pos, Vec2{0.f, angle});
        }
    }
};
struct User {
    uint32_t last = 0;
    Tick next = 0;
    std::optional<Held> held;
};
std::unordered_map<uint32_t, User> users;
std::vector<Flight> flights;
constexpr size_t limit = 96;

void drop(User& user) {
    if (!user.held) return;
    auto& h = *user.held;
    if (h.action.deadline) {
        flights.push_back({h.dimension, h.eye, Vec3{0.f, 0.f, 0.f}, h.action.deadline});
        log().info("M67 forced drop");
    }
    user.held.reset();
}
void handle(User& user, Player& p, TimedInput const& cmd, Tick tick) {
    auto const& input = cmd.input;
    if (!input.action || input.slot > 8) return;
    if (input.op == Op::Begin) {
        if (input.action <= user.last) return;
        user.last = input.action;
        if (user.held || tick < user.next || !p.isAlive() || p.getPlayerGameType() == GameType::Spectator ||
            input.slot != p.getSelectedItemSlot() || p.getSelectedItem().getTypeName() != itemId)
            return;
        auto active = std::count_if(users.begin(), users.end(),
                                    [](auto const& entry) { return entry.second.held.has_value(); });
        if (flights.size() + active >= limit) return;
        user.held.emplace(Held{{tick, cmd.received},
                               input.action,
                               input.slot,
                               int(p.getDimensionId()),
                               p.getEyePos(),
                               p.getViewVector(1.f),
                               std::make_unique<ItemStack>(p.getSelectedItem())});
        log().info("M67 begin");
        return;
    }
    if (!user.held || input.action != user.held->id || input.slot != user.held->slot) return;
    auto& h = *user.held;
    if (!h.valid(p) || h.action.expired(tick)) return;
    if (input.op == Op::Arm && h.action.arm(tick, cmd.received, input.held)) {
        h.consume(p);
        log().info("M67 armed");
    } else if (input.op == Op::Release && h.action.release(cmd.received, input.held)) {
        h.direction = p.getViewVector(1.f);
    } else if (input.op == Op::Cancel && !h.action.deadline) {
        if (h.visible) hud(p, "");
        user.held.reset();
    }
}
void advance(Flight& f, Dimension& dimension) {
    auto& region = dimension.getBlockSourceFromMainChunkSource();
    f.velocity.y -= 0.045f;
    auto to = f.pos + f.velocity;
    auto hit = region.clip(
        f.pos, to, false, ShapeType::Collision, 4, false, false, nullptr,
        [](BlockSource const&, Block const&, bool) { return true; }, false);
    if (hit.mType != HitResultType::Tile) {
        f.pos = to;
        f.resting = false;
        return;
    }
    if (!f.resting) log().debug("M67 bounce");
    auto face = hit.mFacing;
    if (face > 5) return;
    auto& axis = face < 2 ? f.velocity.y : face < 4 ? f.velocity.z : f.velocity.x;
    f.pos = hit.mPos;
    auto& component = face < 2 ? f.pos.y : face < 4 ? f.pos.z : f.pos.x;
    component += face % 2 ? 0.015f : -0.015f;
    axis *= -0.6f;
    f.velocity *= 0.75f;
    if (face == 1 && std::abs(axis) < 0.06f) {
        f.velocity.y = 0;
        if (std::abs(f.velocity.x) + std::abs(f.velocity.z) < 0.04f) {
            f.velocity = Vec3{0.f, 0.f, 0.f};
            f.resting = true;
        }
    }
}
} // namespace

void game::input(Player& p, uint32_t session, Tick now, std::vector<TimedInput> const& batch) {
    auto& u = users[session];
    for (auto const& i : batch)
        handle(u, p, i, now);
    if (!u.held) return;
    auto& h = *u.held;
    auto& a = h.action;
    if (a.expired(now) || !h.valid(p) || (!a.deadline && now - a.start > 600)) {
        if (h.visible) hud(p, "");
        if (a.expired(now)) log().info("M67 in-hand expiry");
        drop(u);
        return;
    }
    h.eye = p.getEyePos();
    if (a.canSpawn(now)) {
        if (!a.deadline) h.consume(p);
        flights.push_back({h.dimension, h.eye, h.direction * a.speed() + p.getVelocity() * 0.35f,
                           a.deadline ? a.deadline : now + fuseTicks});
        log().info("M67 released held_ms={} flight_ticks={}", a.lockedMs, flights.back().end - now);
        if (h.visible) hud(p, "");
        u.held.reset();
        u.next = now + 6;
        return;
    }
    auto ms = a.elapsed(millis(), 65535);
    if (!a.released && ms >= thresholdMs && (!h.visible || (now % 2 == 0))) {
        auto filled = static_cast<size_t>(Action::progress(ms) * 16);
        std::string line = "§e" + std::string(filled, '|') + "§8" + std::string(16 - filled, '|');
        if (a.deadline) line += fmt::format("  §c{:.1f}s", (a.deadline - now) / 20.f);
        hud(p, line);
        h.visible = true;
    }
}

void game::leave(uint32_t session) {
    auto it = users.find(session);
    if (it != users.end()) {
        drop(it->second);
        users.erase(it);
    }
}
void game::clear() {
    if (auto level = ll::service::getLevel()) {
        for (auto& f : flights)
            f.removeModel(*level);
    }
    users.clear();
    flights.clear();
}
void game::step(Level& level, Tick now) {
    for (auto& f : flights) {
        auto dim = level.getDimension(DimensionType(f.dimension)).lock();
        if (!dim) {
            f.removeModel(level);
            f.end = 0;
            continue;
        }
        BlockPos at{int(std::floor(f.pos.x)), int(std::floor(f.pos.y)), int(std::floor(f.pos.z))};
        auto& region = dim->getBlockSourceFromMainChunkSource();
        if (!region.hasChunksAt(at, 2, false)) {
            f.removeModel(level);
            f.end = 0;
            continue;
        }
        if (f.end <= now) {
            f.removeModel(level);
            level.explode(region, nullptr, f.pos, 2.5f, false, false, 0.f, false);
            log().info("M67 detonated");
        } else {
            advance(f, *dim);
            f.render(level, region);
            if (!f.resting && now % 3 == 0)
                level.spawnParticleEffect("minecraft:basic_smoke_particle", f.pos, &*dim);
        }
    }
    std::erase_if(flights, [now](Flight const& f) { return f.end <= now; });
}
} // namespace bt
