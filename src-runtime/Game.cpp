// SPDX-License-Identifier: GPL-3.0-only
#include "Game.h"
#include "Effects.h"
#include "Foley.h"
#include "Panel.h"
#include "pack/Registry.h"
#include "protocol/BottlePose.h"
#include "state/Action.h"
#include "state/Bottle.h"
#include "state/Presentation.h"
#include "ll/api/mod/NativeMod.h"
#include "ll/api/service/Bedrock.h"
#include "mc/network/packet/SetTitlePacket.h"
#include "mc/server/ServerPlayer.h"
#include "mc/world/actor/ActorDefinitionIdentifier.h"
#include "mc/world/item/ItemStack.h"
#include "mc/world/level/BlockSource.h"
#include "mc/world/level/Level.h"
#include "mc/world/level/ShapeType.h"
#include "mc/world/level/Spawner.h"
#include "mc/world/level/block/Block.h"
#include "mc/world/level/dimension/Dimension.h"
#include "mc/world/phys/HitResult.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>

namespace bt {
namespace {
using audio::Cue;
using Json = nlohmann::json;
auto& log() { return ll::mod::NativeMod::current()->getLogger(); }
void hud(Player& p, std::string const& line) {
    SetTitlePacket(SetTitlePacketPayload::TitleType::Actionbar, line, std::nullopt).sendTo(p);
}

Rules effectiveRules(Rules global, pack::Item const& def) {
    Rules result = def.rules;
    for (auto field : rule::fields)
        if (field.page == rule::General || field.page == rule::Debug) result[field.key] = global[field.key];
    return result;
}
std::string triggerFor(pack::Item const& def) {
    if (def.trigger == "timer" || def.trigger == "impact" || def.trigger == "rest") return def.trigger;
    return def.kind == Bottle ? "impact" : "timer";
}
bool canCook(pack::Item const& def, Rules const& r) {
    return triggerFor(def) == "timer" && r.canCook(def.kind);
}
float physicsNumber(Json const& j, char const* key, float fallback) {
    if (!j.is_object()) return fallback;
    auto it = j.find(key);
    if (it == j.end() || !it->is_number()) return fallback;
    float value = it->get<float>();
    return std::isfinite(value) ? value : fallback;
}
struct Physics {
    float gravity = .045f;
    float drag = 0.f;
    float bounce = .45f;
    float friction = .25f;
    float speed = 1.f;
};
Physics physicsFor(pack::Item const& def) {
    Physics result;
    if (def.kind == Smoke) result.bounce = .2175f;
    auto const& j = def.physics;
    result.gravity = std::clamp(physicsNumber(j, "gravity", result.gravity), 0.f, 1.f);
    result.drag = std::clamp(physicsNumber(j, "drag", result.drag), 0.f, 1.f);
    result.bounce = std::clamp(physicsNumber(j, "bounce", result.bounce), 0.f, 2.f);
    result.friction = std::clamp(physicsNumber(j, "friction", result.friction), 0.f, 1.f);
    result.speed = std::clamp(physicsNumber(j, "speed", result.speed), .1f, 4.f);
    return result;
}
float soundPitch(Kind kind) { return kind == Smoke ? .88f : kind == Flash ? 1.14f : 1.f; }
std::string soundFor(pack::Item const& def, Cue cue) { return foley::event(def, cue); }

struct LeverSound {
    int dimension;
    Vec3 pos;
    Tick when;
};
std::vector<LeverSound> looseLevers;
struct ReturnSound {
    ActorUniqueID owner;
    int dimension, slot;
    std::string itemId;
    Tick when;
    Cue sound;
    std::string event;
};
std::vector<ReturnSound> returning;

struct Held {
    Action action;
    effects::Payload item;
    uint32_t id = 0;
    int slot = 0, dimension = 0;
    Vec3 eye, direction;
    std::unique_ptr<ItemStack> original;
    bool lastItem = false, visible = false;
    unsigned cue = 0;
    Tick nextSound = 0, nextPose = 0;
    bool lever = false;
    unsigned light = 0;

    void present(Player& p, Tick now, BottlePose::Phase phase) {
        unsigned age = unsigned(std::min<Tick>(30000, (now - action.start) * 50));
        auto held = action.released ? action.lockedMs : 30000u;
        auto pos = p.getEyePos();
        auto& level = p.getLevel();
        auto& def = item.def;
        auto emit = [&](Cue sound, float volume) {
            foley::emit(level, dimension, pos, sound, volume, 1.f, soundFor(def, sound));
        };
        bool cancel = phase == BottlePose::Cancel;
        bool spawn = phase == BottlePose::Throw;
        auto later = [&](Cue sound, unsigned ticks) {
            if (returning.size() < 512)
                returning.push_back({item.owner, dimension, slot, def.id, now + ticks, sound, soundFor(def, sound)});
        };
        if (def.kind == Bottle) {
            float pose = bottlePose(age, held);
            constexpr float times[]{.115f, .21f, .26f, .365f, .545f};
            constexpr Cue sounds[]{Cue::Open, Cue::Strike, Cue::Spark, Cue::Ignite, Cue::Close};
            if (cancel) {
                if (cue > 0 && cue < 5) later(Cue::Close, cue >= 4 ? 3 : 4);
                if (pose >= .365f) later(Cue::Blow, 4);
            } else {
                unsigned nextLight = bottleLight(pose, 0);
                if (nextLight != light) {
                    light = nextLight;
                    nextPose = 0;
                }
                while (cue < std::size(times) && pose >= times[cue]) {
                    emit(sounds[cue++], .6f);
                    nextSound = now + 9;
                }
                if (cue == 5 && !spawn && now >= nextSound) {
                    emit(Cue::Crackle, .29f);
                    nextSound = now + 17 + (now + id) % 16;
                }
            }
        } else {
            if (!cancel && !cue && age >= 350) {
                emit(Cue::Pull, .68f);
                cue = 1;
            }
            if (cue && cancel && !action.deadline && !action.released) later(Cue::Insert, 5);
            if ((action.deadline || spawn) && !lever) {
                emit(Cue::Lever, .71f);
                if (looseLevers.size() < 128) looseLevers.push_back({dimension, pos - Vec3{0, 1.5f, 0}, now + 11});
                lever = true;
                nextPose = 0;
            }
        }
        if (spawn) {
            auto power = Action::progress(held);
            auto sound = power > .55f ? Cue::Swing : Cue::Toss;
            foley::emit(level, dimension, pos, sound, .55f + .35f * power, 1.1f - .16f * power,
                        soundFor(def, sound));
        }
        if (now < nextPose && !cancel && !spawn) return;
        nextPose = now + 16;
        level.forEachPlayer([&](Player& viewer) {
            if ((&viewer == &p && def.kind != Bottle) || viewer.getDimensionId() != p.getDimensionId()) return true;
            auto d = viewer.getEyePos() - pos;
            if (d.x * d.x + d.y * d.y + d.z * d.z > 64 * 64) return true;
            if (auto session = panel::sessionOf(viewer)) {
                BottlePose packet;
                packet.data.owner = item.owner.rawID;
                packet.data.session = session;
                packet.data.age = age;
                packet.data.held = held;
                packet.data.armed = action.armedMs;
                packet.data.phase = phase;
                packet.data.setItem(def.id);
                if (packet.data.valid()) packet.sendTo(viewer);
            }
            return true;
        });
    }

    bool valid(Player& p) const {
        if (!p.isAlive() || p.getPlayerGameType() == GameType::Spectator || int(p.getDimensionId()) != dimension)
            return false;
        auto const& stack = p.getSelectedItem();
        if (lastItem && stack.isNull() && slot == p.getSelectedItemSlot()) return true;
        return slot == p.getSelectedItemSlot() && !stack.isNull() && stack.getTypeName() == item.def.id &&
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
    Physics physics;
    std::string trigger;
    int dimension = 0;
    Vec3 pos, velocity;
    Tick end = 0;
    bool resting = false;
    std::optional<ActorUniqueID> model;
    float angle = 0;
    bool attempted = false;
    bool wet = false, bounced = false;
    Tick contactAt = 0, rollAt = 0;
    std::unordered_set<uint32_t> heard;

    void pass(Level& level, Vec3 const& from) {
        auto v = pos - from;
        float n = v.x * v.x + v.y * v.y + v.z * v.z;
        if (n < .24f || heard.size() >= 64) return;
        level.forEachPlayer([&](Player& viewer) {
            if (int(viewer.getDimensionId()) != dimension || viewer.getOrCreateUniqueID() == item.owner) return true;
            auto eye = viewer.getEyePos(), d = eye - from;
            auto t = std::clamp((v.x * d.x + v.y * d.y + v.z * d.z) / n, 0.f, 1.f);
            auto at = from + v * t, delta = at - eye;
            if (delta.x * delta.x + delta.y * delta.y + delta.z * delta.z < 4.f)
                if (auto id = panel::sessionOf(viewer); id && heard.insert(id).second)
                    foley::send(viewer, at, Cue::Pass, .59f, 1.f, soundFor(item.def, Cue::Pass));
            return true;
        });
    }
    void removeModel(Level& level) {
        if (model) {
            if (auto* actor = level.fetchEntity(*model, false)) actor->remove();
            model.reset();
        }
    }
    void render(Level& level, BlockSource& region) {
        if (!attempted) {
            attempted = true;
            ActorDefinitionIdentifier type(item.def.flight);
            auto* actor = level.getSpawner().spawnMob(region, type, nullptr, pos, false, false, false);
            if (!actor) {
                log().warn("Missing flight actor {} for {}", item.def.flight, item.def.id);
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
    unsigned hudMode = 0;
    Tick next = 0;
    std::optional<Held> held;
};
std::unordered_map<uint32_t, User> users;
std::vector<Flight> flights;

Flight makeFlight(effects::Payload item, int dimension, Vec3 pos, Vec3 velocity, Tick end) {
    Flight f;
    f.item = std::move(item);
    f.physics = physicsFor(f.item.def);
    f.trigger = triggerFor(f.item.def);
    f.dimension = dimension;
    f.pos = pos;
    f.velocity = velocity;
    f.end = end;
    return f;
}
void drop(User& user) {
    if (!user.held) return;
    auto& h = *user.held;
    if (h.action.deadline) {
        flights.push_back(makeFlight(h.item, h.dimension, h.eye, Vec3{0.f, 0.f, 0.f}, h.action.deadline));
        log().info("Throw forced drop id={}", h.item.def.id);
    }
    user.held.reset();
}

void handle(User& user, Player& p, TimedInput const& cmd, Tick tick) {
    auto const& input = cmd.input;
    if (!input.action || input.slot > 8) return;
    if (input.op == Op::Begin) {
        if (input.action <= user.last) return;
        user.last = input.action;
        auto const& stack = p.getSelectedItem();
        auto catalog = pack::authority();
        auto const* def = catalog && !stack.isNull() ? pack::find(*catalog, stack.getTypeName()) : nullptr;
        auto const& global = panel::current();
        bool testing = p.isCreative() && panel::editor(p);
        if (!global[rule::enabled] || user.held || tick < user.next || !p.isAlive() || !def ||
            p.getPlayerGameType() == GameType::Spectator || input.slot != p.getSelectedItemSlot()) return;
        auto active = std::count_if(users.begin(), users.end(),
                                    [](auto const& entry) { return entry.second.held.has_value(); });
        auto limit = static_cast<size_t>(std::max(1.f, global[rule::limit]));
        if (flights.size() + active + effects::size() >= limit) return;
        std::erase_if(returning, [&](auto const& s) { return s.owner == p.getOrCreateUniqueID(); });
        Held held;
        held.action.start = tick;
        held.action.pressMs = cmd.received;
        held.item = effects::Payload{*def, effectiveRules(global, *def), p.getOrCreateUniqueID(), testing, false};
        user.hudMode = input.held;
        held.id = input.action;
        held.slot = input.slot;
        held.dimension = int(p.getDimensionId());
        held.eye = p.getEyePos();
        held.direction = p.getViewVector(1.f);
        held.original = std::make_unique<ItemStack>(stack);
        user.held.emplace(std::move(held));
        log().info("Throw begin id={}", def->id);
        return;
    }
    if (!user.held || input.action != user.held->id || input.slot != user.held->slot) return;
    auto& h = *user.held;
    if (!h.valid(p) || h.action.expired(tick)) return;
    if (input.op == Op::Arm && canCook(h.item.def, h.item.rules) &&
        h.action.arm(tick, cmd.received, input.held, h.item.rules.fuseFor(h.item.def.kind))) {
        h.consume(p);
        log().info("Throw armed id={}", h.item.def.id);
    } else if (input.op == Op::Release && h.action.release(cmd.received, input.held)) {
        h.direction = p.getViewVector(1.f);
        h.nextPose = 0;
    } else if (input.op == Op::Cancel && !h.action.released) {
        if (h.visible && user.hudMode != transparentHud) hud(p, "");
        h.eye = p.getEyePos();
        h.present(p, tick, BottlePose::Cancel);
        drop(user);
    }
}

bool advance(Flight& f, Dimension& dimension, int& impactFace, bool& collided, Level& level, Tick now) {
    auto& region = dimension.getBlockSourceFromMainChunkSource();
    f.velocity.y -= f.physics.gravity;
    if (f.physics.drag > 0) f.velocity *= 1.f - f.physics.drag;
    auto to = f.pos + f.velocity;
    auto hit = region.clip(
        f.pos, to, false, ShapeType::Collision, 4, false, false, nullptr,
        [](BlockSource const&, Block const&, bool) { return true; }, false);
    if (hit.mType != HitResultType::Tile) {
        f.pos = to;
        f.resting = false;
        return false;
    }
    auto face = hit.mFacing;
    if (face > 5) return false;
    impactFace = face;
    collided = true;
    float normal = face < 2 ? std::abs(f.velocity.y) : face < 4 ? std::abs(f.velocity.z) : std::abs(f.velocity.x);
    f.pos = hit.mPos;
    auto& component = face < 2 ? f.pos.y : face < 4 ? f.pos.z : f.pos.x;
    component += face % 2 ? 0.015f : -0.015f;
    if (f.trigger == "impact") return true;

    if (!f.resting) log().debug("Throw bounce id={}", f.item.def.id);
    if (now >= f.contactAt && normal > .088f) {
        auto material = audio::surface(region.getBlock(hit.mBlock).getTypeName());
        float pitch = soundPitch(f.item.def.kind);
        foley::emit(level, f.dimension, f.pos, material, std::clamp(normal * 1.4f, .17f, .88f), pitch,
                    soundFor(f.item.def, material));
        if (f.bounced && normal > .18f)
            foley::emit(level, f.dimension, f.pos, Cue::Bounce, .24f, pitch, soundFor(f.item.def, Cue::Bounce));
        f.bounced = true;
        f.contactAt = now + 3;
    } else if (face == 1 && normal <= .09f && now >= f.rollAt &&
               std::hypot(f.velocity.x, f.velocity.z) > .07f) {
        float pitch = soundPitch(f.item.def.kind);
        foley::emit(level, f.dimension, f.pos, Cue::Roll, .45f, pitch, soundFor(f.item.def, Cue::Roll));
        f.rollAt = now + 10;
    }

    auto& axis = face < 2 ? f.velocity.y : face < 4 ? f.velocity.z : f.velocity.x;
    float tangent = 1.f - f.physics.friction;
    float bouncedAxis = -axis * f.physics.bounce;
    if (face < 2) {
        axis = bouncedAxis;
        f.velocity.x *= tangent;
        f.velocity.z *= tangent;
    } else if (face < 4) {
        axis = bouncedAxis;
        f.velocity.x *= tangent;
        f.velocity.y *= tangent;
    } else {
        axis = bouncedAxis;
        f.velocity.y *= tangent;
        f.velocity.z *= tangent;
    }
    if (face == 1 && std::abs(axis) < 0.06f) {
        f.velocity.y = 0;
        if (std::abs(f.velocity.x) + std::abs(f.velocity.z) < 0.04f) {
            f.velocity = Vec3{0.f, 0.f, 0.f};
            f.resting = true;
        }
    }
    return true;
}
} // namespace

void game::input(Player& p, uint32_t session, Tick now, std::vector<TimedInput> const& batch) {
    auto& user = users[session];
    for (auto const& input : batch) handle(user, p, input, now);
    if (!user.held) return;
    auto& h = *user.held;
    auto& action = h.action;
    if (action.expired(now) || !h.valid(p) || (!action.deadline && now - action.start > 600)) {
        if (h.visible && user.hudMode != transparentHud) hud(p, "");
        if (action.expired(now)) {
            h.item.inHand = !action.released && h.valid(p);
            log().info("Throw in-hand expiry id={}", h.item.def.id);
        }
        h.present(p, now, BottlePose::Cancel);
        drop(user);
        return;
    }
    h.eye = p.getEyePos();
    bool spawn = action.canSpawn(now) &&
                 (h.item.def.kind != Bottle || (now - action.start) * 50 >= bottleReady(action.lockedMs));
    h.present(p, now, spawn ? BottlePose::Throw : BottlePose::Preparing);
    if (spawn) {
        if (!action.deadline) h.consume(p);
        auto speed = action.speed() * physicsFor(h.item.def).speed;
        auto end = action.deadline ? action.deadline : now + h.item.rules.fuseFor(h.item.def.kind);
        flights.push_back(makeFlight(h.item, h.dimension, h.eye, h.direction * speed + p.getVelocity() * .35f, end));
        log().info("Throw released id={} held_ms={} flight_ticks={}", h.item.def.id, action.lockedMs,
                   flights.back().end - now);
        if (h.visible && user.hudMode != transparentHud) hud(p, "");
        user.next = now + (h.item.debug && h.item.rules[rule::noCooldown] ? 0 : h.item.rules.ticks(rule::cooldown));
        user.held.reset();
        return;
    }
    auto ms = action.elapsed(millis(), 65535);
    if (user.hudMode != hideHud && !action.released && ms >= thresholdMs && (!h.visible || (now % 2 == 0))) {
        auto filled = static_cast<size_t>(Action::progress(ms) * 16);
        if (user.hudMode == transparentHud) {
            ChargeHud pkt;
            pkt.data = {session, h.id, uint16_t(filled), uint16_t(action.deadline ? action.deadline - now : 0)};
            pkt.sendTo(p);
        } else {
            // Existing clients use the native action bar.
            std::string line = "§e" + std::string(filled, '|') + "§8" + std::string(16 - filled, '|');
            if (action.deadline) line += fmt::format("  §c{:.1f}s", (action.deadline - now) / 20.f);
            hud(p, line);
        }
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
        for (auto& f : flights) f.removeModel(*level);
    }
    users.clear();
    flights.clear();
    looseLevers.clear();
    returning.clear();
    effects::clear();
}
void game::step(Level& level, Tick now) {
    std::erase_if(returning, [&](ReturnSound const& sound) {
        auto* p = level.getPlayer(sound.owner);
        if (!p || !p->isAlive() || int(p->getDimensionId()) != sound.dimension ||
            p->getSelectedItemSlot() != sound.slot || p->getSelectedItem().getTypeName() != sound.itemId)
            return true;
        if (now < sound.when) return false;
        foley::emit(level, sound.dimension, p->getEyePos(), sound.sound, .52f, 1.f, sound.event);
        return true;
    });
    std::erase_if(looseLevers, [&](auto const& lever) {
        if (now < lever.when) return false;
        foley::emit(level, lever.dimension, lever.pos, Cue::Tink, .32f);
        return true;
    });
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
        bool collided = false;
        int face = 1;
        auto before = f.pos;
        if (!expired) advance(f, *dim, face, collided, level, now);
        if (!expired) f.pass(level, before);
        bool water = effects::wet(region, f.pos);
        if (water && !f.wet && !expired)
            foley::emit(level, f.dimension, f.pos, Cue::Splash, .77f, 1.f, soundFor(f.item.def, Cue::Splash));
        f.wet = water;
        bool quenched = effects::quenched(f.item, region, f.pos);
        bool triggerNow = expired || quenched;
        if (!triggerNow) {
            if (f.trigger == "impact" && collided) triggerNow = true;
            else if (f.trigger == "rest" && f.resting) triggerNow = true;
            else if (f.trigger == "timer" && f.resting && f.item.rules[rule::early]) triggerNow = true;
        }
        if (triggerNow) {
            if (quenched) level.spawnParticleEffect(effects::quenchParticle(f.item), f.pos, &*dim);
            else {
                if (!f.attempted) f.render(level, region);
                effects::trigger(level, *dim, f.item, f.pos, f.model.value_or(ActorUniqueID{}), now, face);
            }
            f.removeModel(level);
            f.end = 0;
        } else {
            f.render(level, region);
            effects::flight(level, *dim, f.item, f.pos, f.resting, now);
            if (f.item.debug && f.item.rules[rule::trail]) effects::marker(level, f.item, f.dimension, f.pos);
        }
    }
    effects::tick(level, now);
    std::erase_if(flights, [now](Flight const& f) { return f.end <= now; });
}
} // namespace bt
