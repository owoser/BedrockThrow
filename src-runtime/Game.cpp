// SPDX-License-Identifier: GPL-3.0-only
#include "Game.h"
#include "protocol/BottlePose.h"
#include "state/Bottle.h"
#include "mc/network/packet/PlaySoundPacket.h"
#include "Effects.h"
#include "Panel.h"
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
    effects::Payload item;
    uint32_t id;
    int slot, dimension;
    Vec3 eye, direction;
    std::unique_ptr<ItemStack> original;
    bool lastItem = false, visible = false;
    unsigned cue = 0;
    Tick nextSound = 0, nextPose = 0;
    void present(Player& p, Tick now, BottlePose::Phase phase) {
        if (item.kind != Bottle) return;
        unsigned age = unsigned(std::min<Tick>(30000, (now - action.start) * 50));
        auto held = action.released ? action.lockedMs : 30000u;
        float pose = bottlePose(age, held);
        bool update = now >= nextPose || phase != BottlePose::Preparing;
        if (update) nextPose = now + 16;
        struct Cue {
            float time;
            char const* sound;
        };
        constexpr Cue cues[] = {
            {.115f, "open"}, {.210f, "strike"}, {.26f, "spark"}, {.365f, "ignite"}, {.545f, "close"}};
        char const* sound = nullptr;
        if (phase == BottlePose::Cancel) {
            if (cue > 0 && cue < 5) sound = "close";
        } else if (cue < std::size(cues) && pose >= cues[cue].time) {
            sound = cues[cue++].sound;
            nextSound = now + 4;
        } else if (cue == 5 && now >= nextSound && phase == BottlePose::Preparing) {
            sound = "crackle";
            nextSound = now + 12;
        }
        if (!sound && !update) return;
        auto pos = p.getEyePos();
        p.getLevel().forEachPlayer([&](Player& viewer) {
            if (viewer.getDimensionId() != p.getDimensionId()) return true;
            auto diff = viewer.getEyePos() - pos;
            float dist = diff.x * diff.x + diff.y * diff.y + diff.z * diff.z;
            if (dist > 64 * 64) return true;
            if (update && &viewer != &p) {
                if (auto session = panel::sessionOf(viewer)) {
                    BottlePose packet;
                    packet.data = {item.owner.rawID, session, age, held, phase};
                    packet.sendTo(viewer);
                }
            }
            if (sound && dist < 16 * 16) {
                PlaySoundPacket packet;
                packet.mName = std::string("bedrock_throw.") + sound;
                packet.mPos =
                    BlockPos{int(std::floor(pos.x * 8)), int(std::floor(pos.y * 8)), int(std::floor(pos.z * 8))};
                packet.mVolume = .6f;
                packet.mPitch = 1.f;
                packet.mLoopCount = 0;
                packet.mBypassListenerRangeCheck = false;
                packet.sendTo(viewer);
            }
            return true;
        });
    }

    bool valid(Player& p) const {
        if (!p.isAlive() || p.getPlayerGameType() == GameType::Spectator || int(p.getDimensionId()) != dimension)
            return false;
        auto const& stack = p.getSelectedItem();
        if (lastItem && stack.isNull() && slot == p.getSelectedItemSlot()) return true;
        return slot == p.getSelectedItemSlot() && !stack.isNull() && stack.getTypeName() == ids[item.kind] &&
               (action.deadline || original->matchesNetIdVariant(stack));
    }
    void consume(Player& p) {
        if (item.debug && item.rules[rule::unlimited]) return;
        if (!item.rules[p.isCreative() ? rule::creative : rule::survival]) return;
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
    effects::Payload item;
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
            ActorDefinitionIdentifier type(actors[item.kind]);
            auto* actor = level.getSpawner().spawnMob(region, type, nullptr, pos, false, false, false);
            if (!actor) {
                log().warn("Missing flight actor. Check behavior pack.");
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
    bool showHud = true;
    Tick next = 0;
    std::optional<Held> held;
};
std::unordered_map<uint32_t, User> users;
std::vector<Flight> flights;

void drop(User& user) {
    if (!user.held) return;
    auto& h = *user.held;
    if (h.action.deadline) {
        flights.push_back({h.item, h.dimension, h.eye, Vec3{0.f, 0.f, 0.f}, h.action.deadline});
        log().info("Throw forced drop");
    }
    user.held.reset();
}
void handle(User& user, Player& p, TimedInput const& cmd, Tick tick) {
    auto const& input = cmd.input;
    if (!input.action || input.slot > 8) return;
    if (input.op == Op::Begin) {
        if (input.action <= user.last) return;
        user.last = input.action;
        user.showHud = input.held != 1;
        auto kind = identify(p.getSelectedItem().getTypeName());
        auto const& r = panel::current();
        bool testing = p.isCreative() && panel::editor(p);
        if (!r[rule::enabled] || user.held || tick < user.next || !p.isAlive() ||
            p.getPlayerGameType() == GameType::Spectator || input.slot != p.getSelectedItemSlot() ||
            kind == Unknown)
            return;
        auto active = std::count_if(users.begin(), users.end(),
                                    [](auto const& entry) { return entry.second.held.has_value(); });
        if (flights.size() + active + effects::size() >= r[rule::limit]) return;
        user.held.emplace(Held{{tick, cmd.received},
                               {kind, r, p.getOrCreateUniqueID(), testing},
                               input.action,
                               input.slot,
                               int(p.getDimensionId()),
                               p.getEyePos(),
                               p.getViewVector(1.f),
                               std::make_unique<ItemStack>(p.getSelectedItem())});
        log().info("Throw begin");
        return;
    }
    if (!user.held || input.action != user.held->id || input.slot != user.held->slot) return;
    auto& h = *user.held;
    if (!h.valid(p) || h.action.expired(tick)) return;
    if (input.op == Op::Arm && h.item.rules.canCook(h.item.kind) &&
        h.action.arm(tick, cmd.received, input.held, h.item.rules.fuseFor(h.item.kind))) {
        h.consume(p);
        log().info("Throw armed");
    } else if (input.op == Op::Release && h.action.release(cmd.received, input.held)) {
        h.direction = p.getViewVector(1.f);
        h.nextPose = 0;
    } else if (input.op == Op::Cancel && !h.action.released) {
        if (h.visible) hud(p, "");
        h.eye = p.getEyePos();
        // A pending fuse is never refunded or launched by the UI.
        h.present(p, tick, BottlePose::Cancel);
        drop(user);
    }
}
bool advance(Flight& f, Dimension& dimension, int& impactFace) {
    auto& region = dimension.getBlockSourceFromMainChunkSource();
    f.velocity.y -= 0.045f;
    auto to = f.pos + f.velocity;
    auto hit = region.clip(
        f.pos, to, false, ShapeType::Collision, 4, false, false, nullptr,
        [](BlockSource const&, Block const&, bool) { return true; }, false);
    if (hit.mType != HitResultType::Tile) {
        f.pos = to;
        f.resting = false;
        return false;
    }
    if (!f.resting) log().debug("Throw bounce");
    auto face = hit.mFacing;
    if (face > 5) return false;
    auto& axis = face < 2 ? f.velocity.y : face < 4 ? f.velocity.z : f.velocity.x;
    f.pos = hit.mPos;
    auto& component = face < 2 ? f.pos.y : face < 4 ? f.pos.z : f.pos.x;
    component += face % 2 ? 0.015f : -0.015f;
    if (f.item.kind == Bottle) {
        impactFace = face;
        return true;
    }
    axis *= f.item.kind == Smoke ? -.29f : -0.6f;
    f.velocity *= 0.75f;
    if (face == 1 && std::abs(axis) < 0.06f) {
        f.velocity.y = 0;
        if (std::abs(f.velocity.x) + std::abs(f.velocity.z) < 0.04f) {
            f.velocity = Vec3{0.f, 0.f, 0.f};
            f.resting = true;
        }
    }
    return f.resting && f.item.kind == Smoke && f.item.rules[rule::early];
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
        if (a.expired(now)) {
            h.item.inHand = !a.released && h.valid(p);
            log().info("Throw in-hand expiry");
        }
        h.present(p, now, BottlePose::Cancel);
        drop(u);
        return;
    }
    h.eye = p.getEyePos();
    bool spawn = a.canSpawn(now) && (h.item.kind != Bottle || (now - a.start) * 50 >= bottleReady(a.lockedMs));
    h.present(p, now, spawn ? BottlePose::Throw : BottlePose::Preparing);
    if (spawn) {
        if (!a.deadline) h.consume(p);
        flights.push_back({h.item, h.dimension, h.eye, h.direction * a.speed() + p.getVelocity() * 0.35f,
                           a.deadline ? a.deadline : now + h.item.rules.fuseFor(h.item.kind)});
        log().info("Throw released held_ms={} flight_ticks={}", a.lockedMs, flights.back().end - now);
        if (h.visible) hud(p, "");
        u.next = now + (h.item.debug && h.item.rules[rule::noCooldown] ? 0 : h.item.rules.ticks(rule::cooldown));
        u.held.reset();
        return;
    }
    auto ms = a.elapsed(millis(), 65535);
    if (u.showHud && !a.released && ms >= thresholdMs && (!h.visible || (now % 2 == 0))) {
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
    effects::clear();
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
        bool expired = f.end <= now;
        int face = 1;
        bool hit = !expired && advance(f, *dim, face);
        bool quenched = f.item.kind == Bottle && f.item.rules[rule::water] && effects::wet(region, f.pos);
        if (expired || hit || quenched) {
            if (quenched) level.spawnParticleEffect("bedrock_throw:steam", f.pos, &*dim);
            if (!quenched && (hit || f.item.kind != Bottle)) {
                if (!f.attempted) f.render(level, region);
                effects::trigger(level, *dim, f.item, f.pos, f.model.value_or(ActorUniqueID{}), now, face);
            }
            f.removeModel(level);
            f.end = 0;
        } else {
            f.render(level, region);
            if (f.item.debug && f.item.rules[rule::trail]) effects::marker(level, f.item, f.dimension, f.pos);
            if (f.item.kind == Bottle && now % 2 == 0)
                level.spawnParticleEffect("bedrock_throw:cinder", f.pos, &*dim);
            else if (!f.resting && now % 3 == 0)
                level.spawnParticleEffect("minecraft:basic_smoke_particle", f.pos, &*dim);
        }
    }
    effects::tick(level, now);
    std::erase_if(flights, [now](Flight const& f) { return f.end <= now; });
}
} // namespace bt
