// SPDX-License-Identifier: GPL-3.0-only
#include "Game.h"
#include "../sdk/include/bedrock_throw_match_api.h"
#include "Effects.h"
#include "Foley.h"
#include "Flash.h"
#include "Panel.h"
#include "Scope.h"
#include "Smoke.h"
#include "pack/Registry.h"
#include "protocol/BottlePose.h"
#include "state/Action.h"
#include "visibility/Packets.h"
#include "state/Bottle.h"
#include "state/FlightPhysics.h"
#include "state/Presentation.h"
#include "state/Smoke.h"
#include "ll/api/mod/NativeMod.h"
#include "ll/api/service/Bedrock.h"
#include "mc/network/packet/SetTitlePacket.h"
#include "mc/network/packet/SpawnParticleEffectPacket.h"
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
std::uint64_t scopeOf(Player& player) { return bt::scope::of(player.getOrCreateUniqueID().rawID); }
void scopedParticle(Level& level, int dimension, Vec3 const& pos, std::string const& id, std::uint64_t scopeId) {
    if (id.empty()) return;
    level.forEachPlayer([&](Player& viewer) {
        if (int(viewer.getDimensionId()) != dimension || scopeOf(viewer) != scopeId) return true;
        SpawnParticleEffectPacket packet(pos, id, static_cast<uchar>(dimension), std::nullopt);
        packet.sendTo(viewer);
        return true;
    });
}
void scopedSound(Level& level, int dimension, Vec3 const& pos, Cue cue, float gain, float pitch,
                 std::string_view sound, std::uint64_t scopeId) {
    float const radius = cue == Cue::Blast || cue == Cue::Distant ? 64.f : cue == Cue::Bang ? 32.f : 16.f;
    level.forEachPlayer([&](Player& viewer) {
        if (int(viewer.getDimensionId()) != dimension || scopeOf(viewer) != scopeId) return true;
        auto d = pos - viewer.getEyePos();
        float const distance2 = d.x * d.x + d.y * d.y + d.z * d.z;
        if (distance2 >= radius * radius) return true;
        bool const distant = cue == Cue::Blast && distance2 >= 12.f * 12.f;
        foley::send(viewer, pos, distant ? Cue::Distant : cue, gain, pitch, sound);
        return true;
    });
}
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
using Physics = physics::Config;
Physics physicsFor(pack::Item const& def, Rules const& rules) {
    Physics result;
    auto const& j = def.physics;
    result.gravity = std::clamp(physicsNumber(j, "gravity", result.gravity), 0.f, 1.f);
    result.drag = std::clamp(physicsNumber(j, "drag", result.drag), 0.f, 1.f);
    result.speed = std::clamp(physicsNumber(j, "speed", result.speed), .1f, 4.f);
    result.bounce = std::clamp(rules[rule::bounce], 0.f, 2.f);
    result.friction = std::clamp(rules[rule::friction], 0.f, 1.f);
    result.waterDrag = std::clamp(rules[rule::waterDrag], 0.f, 1.f);
    result.waterBounce = std::clamp(rules[rule::waterBounce], 0.f, 2.f);
    result.materialResponse = std::clamp(rules[rule::materialResponse], 0.f, 2.f);
    result.bounceDecay = std::clamp(rules[rule::bounceDecay], 0.f, 1.f);
    return physics::normalized(result);
}
float soundPitch(Kind kind) { return kind == Smoke ? .88f : kind == Flash ? 1.14f : 1.f; }
std::string soundFor(pack::Item const& def, Cue cue) { return foley::event(def, cue); }
bool smokeEffectEnabled(effects::Payload const& item) {
    auto const& effects = item.def.effects;
    if (!effects.is_object() || effects.empty()) return item.def.kind == Smoke;
    auto it = effects.find("smoke");
    if (it == effects.end() || it->is_null() || (it->is_boolean() && !it->get<bool>())) return false;
    return true;
}
std::uint32_t smokeCapacity(Rules const& rules) {
    return static_cast<std::uint32_t>(
        std::clamp<int>(int(std::lround(rules[rule::smokeActive])), 1, int(bt::smoke::MaxActiveVolumes)));
}

struct LeverSound {
    int dimension;
    Vec3 pos;
    Tick when;
    std::uint64_t scopeId = 0;
};
std::vector<LeverSound> looseLevers;
struct ReturnSound {
    ActorUniqueID owner;
    int dimension, slot;
    std::string itemId;
    Tick when;
    Cue sound;
    std::string event;
    std::uint64_t scopeId = 0;
    Vec3 pos{};
};
std::vector<ReturnSound> returning;

// Per-world game thread. Sequence covers terminal poses too, including a quick re-equip.
uint32_t poseSerial = 0;
struct Held {
    Action action;
    effects::Payload item;
    uint32_t id = 0;
    int slot = 0, dimension = 0;
    Vec3 eye, direction;
    std::unique_ptr<ItemStack> original;
    bool lastItem = false, visible = false, smokeReserved = false;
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
        std::uint64_t const soundScope = item.scopeId;
        auto emit = [&](Cue sound, float volume) {
            scopedSound(level, dimension, pos, sound, volume, 1.f, soundFor(def, sound), soundScope);
        };
        bool cancel = phase == BottlePose::Cancel;
        bool spawn = phase == BottlePose::Throw;
        auto later = [&](Cue sound, unsigned ticks) {
            if (returning.size() < 512)
                returning.push_back({item.owner, dimension, slot, def.id, now + ticks, sound, soundFor(def, sound),
                                     soundScope, pos});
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
                if (looseLevers.size() < 128)
                    looseLevers.push_back({dimension, pos - Vec3{0, 1.5f, 0}, now + 11, soundScope});
                lever = true;
                nextPose = 0;
            }
        }
        if (spawn) {
            auto power = Action::progress(held);
            auto sound = power > .55f ? Cue::Swing : Cue::Toss;
            scopedSound(level, dimension, pos, sound, .55f + .35f * power, 1.1f - .16f * power,
                        soundFor(def, sound), soundScope);
        }
        if (now < nextPose && !cancel && !spawn) return;
        nextPose = now + (lastItem ? 5 : 16);
        if (++poseSerial == 0) ++poseSerial;
        level.forEachPlayer([&](Player& viewer) {
            if ((&viewer == &p && def.kind != Bottle && !action.deadline) || viewer.getDimensionId() != p.getDimensionId() ||
                scopeOf(viewer) != soundScope)
                return true;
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
                packet.data.action = id;
                packet.data.serial = poseSerial;
                packet.data.dimension = dimension;
                packet.data.slot = static_cast<uint8_t>(slot);
                packet.data.lastItem = lastItem;
                if (action.deadline > now)
                    packet.data.remainingTicks = static_cast<uint16_t>(std::min<Tick>(65535, action.deadline - now));
                packet.data.setItem(def.id);
                if (packet.data.valid()) packet.sendTo(viewer);
            }
            return true;
        });
    }

    bool valid(Player& p) const {
        auto const actorId = p.getOrCreateUniqueID().rawID;
        if (!p.isAlive() || p.getPlayerGameType() == GameType::Spectator || bt::scope::spectator(actorId) ||
            int(p.getDimensionId()) != dimension || scopeOf(p) != item.scopeId ||
            !scope::mayThrow(item.scopeId, actorId, slot))
            return false;
        auto const& stack = p.getSelectedItem();
        if (lastItem && stack.isNull() && slot == p.getSelectedItemSlot()) return true;
        return slot == p.getSelectedItemSlot() && !stack.isNull() && stack.getTypeName() == item.def.id &&
               (action.deadline || original->matchesNetIdVariant(stack));
    }
    void consume(Player& p) {
        if (scope::managed(item.scopeId)) {
            scope::consumption(item.owner.rawID, true);
        } else {
            if (item.debug && item.rules[rule::unlimited]) return;
            if (!item.rules[p.isCreative() ? rule::creative : rule::survival]) return;
        }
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
    physics::BounceState bounceState;
    std::string trigger;
    int dimension = 0;
    Vec3 pos, velocity;
    Tick end = 0, followUntil = 0, retainUntil = 0;
    bool resting = false, grounded = false;
    bool triggered = false, following = false, retained = false, done = false, smokeReserved = false;
    std::optional<ActorUniqueID> model;
    float angle = 0;
    bool attempted = false;
    bool wet = false, enteredWater = false, bounced = false;
    Tick contactAt = 0, rollAt = 0;
    std::unordered_set<uint32_t> heard;
    std::unordered_set<uint32_t> outside;

    void pass(Level& level, Vec3 const& from) {
        auto v = pos - from;
        float n = v.x * v.x + v.y * v.y + v.z * v.z;
        if (n < .24f || heard.size() >= 64) return;
        level.forEachPlayer([&](Player& viewer) {
            if (int(viewer.getDimensionId()) != dimension || viewer.getOrCreateUniqueID() == item.owner ||
                scopeOf(viewer) != item.scopeId)
                return true;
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
            if (!outside.empty()) visibility::packets::forget(model->rawID);
            if (auto* actor = level.fetchEntity(*model, false)) actor->remove();
            model.reset();
        }
    }
    bool live(Level& level) const { return model && level.fetchEntity(*model, false) != nullptr; }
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
            // Native flight actors are separate from our scoped particle packets.
            // Filter before moving the actor, including observers who change rooms.
            level.forEachPlayer([&](Player& viewer) {
                if (int(viewer.getDimensionId()) != dimension) return true;
                auto session = panel::sessionOf(viewer);
                if (!session) return true;
                bool hide = scopeOf(viewer) != item.scopeId;
                if (hide ? outside.insert(session).second : outside.erase(session) != 0)
                    visibility::packets::setFlightHidden(viewer, *actor, hide);
                return true;
            });
            if (!resting) angle = std::fmod(angle + 24.f, 360.f);
            actor->moveTo(pos, Vec2{0.f, angle});
        }
    }
};
struct User {
    uint32_t last = 0;
    unsigned hudMode = 0;
    Tick next = 0;
    ReleaseGuard release;
    Tick lastTick = 0;
    std::optional<Held> held;
};
std::unordered_map<uint32_t, User> users;
std::vector<Flight> flights;

Flight makeFlight(effects::Payload item, int dimension, Vec3 pos, Vec3 velocity, Tick end) {
    Flight f;
    f.item = std::move(item);
    f.physics = physicsFor(f.item.def, f.item.rules);
    f.trigger = triggerFor(f.item.def);
    f.dimension = dimension;
    f.pos = pos;
    f.velocity = velocity;
    f.end = end;
    return f;
}
void drop(User& user, bool allowLiveDrop = true) {
    if (!user.held) return;
    auto& h = *user.held;
    if (allowLiveDrop && h.action.deadline && scope::alive(h.item.scopeId)) {
        Flight flight = makeFlight(h.item, h.dimension, h.eye, Vec3{0.f, 0.f, 0.f}, h.action.deadline);
        flight.smokeReserved = h.smokeReserved;
        h.smokeReserved = false;
        flights.push_back(std::move(flight));
        log().info("Throw forced drop id={} scope={}", h.item.def.id, h.item.scopeId);
    } else if (h.smokeReserved) {
        bt::smoke::release(h.item.scopeId, h.dimension);
        h.smokeReserved = false;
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
        auto const actorId = p.getOrCreateUniqueID().rawID;
        if (!p.isAlive() || p.getPlayerGameType() == GameType::Spectator || bt::scope::spectator(actorId)) {
            hud(p, "§c观战状态不可投掷");
            return;
        }
        if (!global[rule::enabled] || user.held || tick < user.next || !def ||
            input.slot != p.getSelectedItemSlot())
            return;
        // rule::limit is per scope; the global hard ceiling is server-owned and
        // independent so several rooms cannot exhaust the whole level.
        constexpr std::size_t ServerGlobalSafetyLimit = 192;
        std::uint64_t const scope = scopeOf(p);
        if (!bt::scope::mayThrow(scope, actorId, input.slot)) return;
        if (bt::scope::managed(scope)) {
            if (user.release.busy(scope, millis())) return;
            testing = false;
        }
        std::size_t globalCount = flights.size() + effects::size();
        std::size_t scoped = bt::smoke::scopeSize(scope, false) + effects::scopeSize(scope);
        for (auto const& flight : flights) {
            if (flight.done) continue;
            if (flight.item.scopeId == scope) ++scoped;
        }
        std::size_t heldCount = 0;
        std::size_t heldScoped = 0;
        for (auto const& [otherSession, otherUser] : users) {
            (void)otherSession;
            if (!otherUser.held) continue;
            ++heldCount;
            if (otherUser.held->item.scopeId == scope) ++heldScoped;
        }
        globalCount += heldCount;
        scoped += heldScoped;
        auto const limit = static_cast<std::size_t>(std::clamp<int>(
            int(std::lround(global[rule::limit])), 1, 192));
        if (globalCount >= ServerGlobalSafetyLimit) {
            hud(p, "§c服务器全局安全上限：投掷物数量已满");
            return;
        }
        if (scoped >= limit) {
            hud(p, "§c当前房间投掷物数量已达上限");
            return;
        }
        std::erase_if(returning, [&](auto const& s) { return s.owner == p.getOrCreateUniqueID(); });
        Held held;
        held.action.start = tick;
        held.action.pressMs = cmd.received;
        held.item = effects::Payload{*def, effectiveRules(global, *def), p.getOrCreateUniqueID(), testing, false};
        held.item.scopeId = scopeOf(p);
        if (smokeEffectEnabled(held.item)) {
            if (!bt::smoke::reserve(held.item.scopeId, int(p.getDimensionId()), smokeCapacity(held.item.rules))) {
                hud(p, "§c当前房间烟雾数量已达上限");
                return;
            }
            held.smokeReserved = true;
        }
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
        h.nextPose = 0;
        log().info("Throw armed id={}", h.item.def.id);
    } else if (input.op == Op::Release && h.action.release(cmd.received, input.held)) {
        h.direction = p.getViewVector(1.f);
        h.nextPose = 0;
    } else if (input.op == Op::Cancel && !h.action.released && !h.action.deadline) {
        if (h.visible && user.hudMode != transparentHud) hud(p, "");
        h.eye = p.getEyePos();
        h.present(p, tick, BottlePose::Cancel);
        drop(user);
    }
}

physics::Vec3 pure(Vec3 const& value) { return {value.x, value.y, value.z}; }
Vec3 gameVec(physics::Vec3 const& value) { return {value.x, value.y, value.z}; }
void offsetFromFace(Vec3& pos, int face) {
    if (face == 0)
        pos.y -= .015f;
    else if (face == 1)
        pos.y += .015f;
    else if (face == 2)
        pos.z -= .015f;
    else if (face == 3)
        pos.z += .015f;
    else if (face == 4)
        pos.x -= .015f;
    else if (face == 5)
        pos.x += .015f;
}

bool advance(Flight& f, Dimension& dimension, int& impactFace, bool& collided, Level& level, Tick now) {
    auto& region = dimension.getBlockSourceFromMainChunkSource();
    bool atWater = effects::wet(region, f.pos);
    if (atWater && !f.wet) {
        f.wet = true;
        f.enteredWater = true;
    } else if (!atWater && f.wet) {
        f.wet = false;
    }
    if (f.resting) {
        auto support = region.clip(
            f.pos, Vec3{f.pos.x, f.pos.y - .045f, f.pos.z}, false, ShapeType::Collision, 4, false, false, nullptr,
            [](BlockSource const&, Block const&, bool) { return true; }, false);
        if (support.mType == HitResultType::Tile && support.mFacing == 1) {
            f.velocity = Vec3{0.f, 0.f, 0.f};
            f.grounded = true;
            return false;
        }
        f.resting = false;
        f.grounded = false;
    }
    auto velocity = pure(f.velocity);
    physics::integrate(f.physics, velocity, f.wet);
    f.velocity = gameVec(velocity);
    auto waterAt = [&](int x, int y, int z) {
        return effects::wet(region, Vec3{float(x) + .5f, float(y) + .5f, float(z) + .5f});
    };
    float remaining = 1.f;
    for (int pass = 0; pass < 5 && remaining > 1e-4f; ++pass) {
        auto velocity = pure(f.velocity);
        if (physics::length(velocity) < 1e-5f) break;
        auto from = pure(f.pos);
        auto toPure = from + velocity * remaining;
        auto to = gameVec(toPure);
        auto hit = region.clip(
            f.pos, to, false, ShapeType::Collision, 4, false, false, nullptr,
            [](BlockSource const&, Block const&, bool) { return true; }, false);
        bool tile = hit.mType == HitResultType::Tile && hit.mFacing <= 5;
        float solidT = 2.f;
        if (tile) {
            float len2 = physics::dot(velocity * remaining, velocity * remaining);
            solidT = len2 > 1e-10f
                         ? std::clamp(physics::dot(pure(hit.mPos) - from, velocity * remaining) / len2, 0.f, 1.f)
                         : 0.f;
        }
        auto waterHit = physics::firstWater(from, toPure, waterAt, .015f);
        bool justEntered = waterHit && !f.wet && waterHit->t <= std::min(solidT, 1.f) + .0005f;
        if (justEntered) {
            f.wet = true;
            f.enteredWater = true;
            physics::dampenWater(f.physics, velocity);
            f.velocity = gameVec(velocity);
        }
        if (justEntered && (!tile || waterHit->t < solidT - .0005f)) {
            f.pos = gameVec(waterHit->point);
            f.resting = false;
            f.grounded = false;
            break;
        }
        if (!tile) {
            f.pos = to;
            f.resting = false;
            f.grounded = false;
            if (!effects::wet(region, f.pos)) f.wet = false;
            break;
        }

        impactFace = hit.mFacing;
        collided = true;
        f.pos = hit.mPos;
        offsetFromFace(f.pos, impactFace);
        if (f.trigger == "impact" && !f.triggered) {
            f.resting = false;
            f.grounded = false;
            return true;
        }
        auto blockName = region.getBlock(hit.mBlock).getTypeName();
        auto material = physics::surface(blockName, f.physics.materialResponse);
        int axis = physics::axisOf(impactFace);
        float normal = std::abs(physics::component(velocity, axis));
        float pitch = soundPitch(f.item.def.kind);
        if (!f.resting) log().debug("Throw bounce id={}", f.item.def.id);
        if (now >= f.contactAt && normal > .088f) {
            auto soundMaterial = audio::surface(blockName);
            scopedSound(level, f.dimension, f.pos, soundMaterial, std::clamp(normal * 1.4f, .17f, .88f), pitch,
                        soundFor(f.item.def, soundMaterial), f.item.scopeId);
            if (f.bounced && normal > .18f)
                scopedSound(level, f.dimension, f.pos, Cue::Bounce, .24f, pitch,
                            soundFor(f.item.def, Cue::Bounce), f.item.scopeId);
            f.bounced = true;
            f.contactAt = now + 3;
        } else if (impactFace == 1 && normal <= .09f && now >= f.rollAt && physics::horizontal(velocity) > .07f) {
            scopedSound(level, f.dimension, f.pos, Cue::Roll, .45f, pitch, soundFor(f.item.def, Cue::Roll),
                        f.item.scopeId);
            f.rollAt = now + 10;
        }
        auto response = physics::collide(velocity, impactFace, f.physics, material, f.bounceState, f.wet);
        f.velocity = gameVec(response.velocity);
        f.resting = response.resting;
        f.grounded = response.grounded;
        remaining *= std::max(0.f, 1.f - solidT);
        if (remaining < 1e-4f) break;
    }
    return collided;
}
} // namespace

void game::input(Player& p, uint32_t session, Tick now, std::vector<TimedInput> const& batch) {
    auto& user = users[session];
    user.lastTick = now;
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
        // Unbinding and round teardown must not turn a held item into a live grenade.
        drop(user, !scope::managed(h.item.scopeId) || scopeOf(p) == h.item.scopeId);
        return;
    }
    h.eye = p.getEyePos();
    bool spawn = action.canSpawn(now) &&
                 (h.item.def.kind != Bottle || (now - action.start) * 50 >= bottleReady(action.lockedMs));
    h.present(p, now, spawn ? BottlePose::Throw : BottlePose::Preparing);
    if (spawn) {
        if (!action.deadline) h.consume(p);
        auto speed = action.speed() * physicsFor(h.item.def, h.item.rules).speed;
        auto end = action.deadline ? action.deadline : now + h.item.rules.fuseFor(h.item.def.kind);
        Flight flight = makeFlight(h.item, h.dimension, h.eye, h.direction * speed + p.getVelocity() * .35f, end);
        flight.smokeReserved = h.smokeReserved;
        h.smokeReserved = false;
        flights.push_back(std::move(flight));
        log().info("Throw released id={} held_ms={} flight_ticks={}", h.item.def.id, action.lockedMs,
                   flights.back().end - now);
        if (h.visible && user.hudMode != transparentHud) hud(p, "");
        if (scope::managed(h.item.scopeId)) user.release.start(h.item.scopeId, millis());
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

namespace {
int32_t BT_CALL matchStatus(int64_t actor, BtMatchStatus* out) {
    if (!out || out->struct_size < sizeof(*out) || out->api_version != BT_MATCH_API_VERSION) return BT_INVALID;
    auto level = ll::service::getLevel();
    auto* p = level ? level->getPlayer(ActorUniqueID{actor}) : nullptr;
    if (!p) return BT_NOT_FOUND;
    auto session = panel::sessionOf(*p);
    auto it = users.find(session);
    out->ready = session && panel::current()[rule::enabled];
    auto const id = scope::of(actor);
    out->busy = session && it != users.end() &&
                (it->second.held.has_value() || it->second.release.busy(id, millis()));
    std::fill_n(out->reserved, sizeof(out->reserved), 0);
    out->consumed = scope::consumption(actor, false);
    return BT_OK;
}
int32_t BT_CALL configureActor(uint64_t id, int64_t actor, uint32_t team, uint32_t flags, int32_t slot) {
    if (!scope::configure(id, actor, team, flags, slot)) return BT_INVALID;
    auto level = ll::service::getLevel();
    auto* p = level ? level->getPlayer(ActorUniqueID{actor}) : nullptr;
    if (!p) return BT_OK;
    auto it = users.find(panel::sessionOf(*p));
    if (it == users.end()) return BT_OK;
    auto& user = it->second;
    if (user.held && user.held->item.scopeId == id &&
        (!(flags & BT_CAN_THROW) || user.held->slot != slot)) {
        auto& h = *user.held;
        if (h.visible && user.hudMode != transparentHud) hud(*p, "");
        h.present(*p, user.lastTick, BottlePose::Cancel);
        // An administrative revoke disarms the item. Death keeps an already
        // armed fuse only while its original room and owner are still bound.
        drop(user, !p->isAlive());
    }
    return BT_OK;
}
int32_t BT_CALL resetActor(uint64_t id, int64_t actor) {
    if (!scope::managed(id) || scope::of(actor) != id) return BT_NOT_FOUND;
    flash::forget(ActorUniqueID{actor});
    if (auto level = ll::service::getLevel()) {
        if (auto* p = level->getPlayer(ActorUniqueID{actor})) {
            auto it = users.find(panel::sessionOf(*p));
            if (it != users.end() && it->second.release.scope == id) it->second.release = {};
        }
    }
    return BT_OK;
}
int32_t BT_CALL hasItem(char const* id) {
    auto catalog = pack::authority();
    return id && catalog && pack::find(*catalog, id) ? BT_OK : BT_NOT_FOUND;
}
constexpr BtMatchApi matchApi{
    sizeof(BtMatchApi), BT_MATCH_API_VERSION,
    [](uint64_t id) -> int32_t { return scope::manage(id) ? BT_OK : BT_INVALID; },
    configureActor, resetActor, matchStatus, hasItem,
    [](int64_t target, int64_t owner, char* out, uint32_t capacity) -> int32_t {
        return effects::damageItem(target, owner, out, capacity) ? BT_OK : BT_NOT_FOUND;
    }
};
} // namespace
extern "C" __declspec(dllexport) BtMatchApi const* BT_CALL GetBedrockThrowMatchApi() { return &matchApi; }

void game::leave(uint32_t session) {
    auto it = users.find(session);
    if (it != users.end()) {
        drop(it->second, !it->second.held || !scope::managed(it->second.held->item.scopeId));
        users.erase(it);
    }
}
void game::clear() {
    if (auto level = ll::service::getLevel()) {
        for (auto& f : flights) f.removeModel(*level);
    }
    for (auto& [session, user] : users) {
        (void)session;
        if (user.held && user.held->smokeReserved) {
            bt::smoke::release(user.held->item.scopeId, user.held->dimension);
            user.held->smokeReserved = false;
        }
    }
    for (auto& f : flights) {
        if (f.smokeReserved) {
            bt::smoke::release(f.item.scopeId, f.dimension);
            f.smokeReserved = false;
        }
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
            scopeOf(*p) != sound.scopeId || p->getSelectedItemSlot() != sound.slot ||
            p->getSelectedItem().getTypeName() != sound.itemId)
            return true;
        if (now < sound.when) return false;
        scopedSound(level, sound.dimension, sound.pos, sound.sound, .52f, 1.f, sound.event, sound.scopeId);
        return true;
    });
    std::erase_if(looseLevers, [&](auto const& lever) {
        if (now < lever.when) return false;
        scopedSound(level, lever.dimension, lever.pos, Cue::Tink, .32f, 1.f, {}, lever.scopeId);
        return true;
    });
    for (auto& f : flights) {
        if (f.done) continue;
        if (f.item.scopeId && !bt::scope::alive(f.item.scopeId)) {
            if (f.smokeReserved) {
                bt::smoke::release(f.item.scopeId, f.dimension);
                f.smokeReserved = false;
            }
            f.removeModel(level);
            f.done = true;
            continue;
        }
        auto dim = level.getDimension(DimensionType(f.dimension)).lock();
        if (!dim) {
            f.removeModel(level);
            f.done = true;
            continue;
        }
        BlockPos at{int(std::floor(f.pos.x)), int(std::floor(f.pos.y)), int(std::floor(f.pos.z))};
        auto& region = dim->getBlockSourceFromMainChunkSource();
        if (!region.hasChunksAt(at, 2, false)) {
            f.removeModel(level);
            f.done = true;
            continue;
        }

        if (f.triggered && f.following) {
            if (!f.live(level)) {
                log().warn("Smoke emitter expired id={}", f.item.def.id);
                f.following = false;
                f.removeModel(level);
                f.retained = false;
                f.done = true;
                continue;
            }
            if (now >= f.followUntil) {
                f.following = false;
                Tick extra = f.item.rules[rule::smokeRetain] > .5f ? f.item.rules.ticks(rule::smokeResidual) : 0u;
                if (extra > 0) {
                    f.retained = true;
                    f.retainUntil = now + extra;
                } else {
                    f.removeModel(level);
                    f.done = true;
                    continue;
                }
            }
        }
        if (f.triggered && f.retained) {
            if (!f.live(level)) {
                f.removeModel(level);
                f.retained = false;
                f.done = true;
                continue;
            }
            if (now >= f.retainUntil) {
                f.removeModel(level);
                f.retained = false;
                f.done = true;
                continue;
            }
        }

        f.enteredWater = false;
        bool expired = !f.triggered && f.end <= now;
        bool collided = false;
        int face = 1;
        auto before = f.pos;
        if (!expired) advance(f, *dim, face, collided, level, now);
        if (!expired) f.pass(level, before);
        if (f.enteredWater) {
            scopedParticle(level, f.dimension, f.pos, "minecraft:water_splash_particle", f.item.scopeId);
            Vec3 bubble = f.pos;
            bubble.y += .06f;
            scopedParticle(level, f.dimension, bubble, "minecraft:bubble_particle", f.item.scopeId);
            scopedSound(level, f.dimension, f.pos, Cue::Splash, .77f, 1.f, soundFor(f.item.def, Cue::Splash),
                        f.item.scopeId);
        }

        bool quenched = !f.triggered && effects::quenched(f.item, region, f.pos);
        bool triggerNow = false;
        if (!f.triggered) {
            triggerNow = expired || quenched;
            if (!triggerNow) {
                if (f.trigger == "impact" && collided)
                    triggerNow = true;
                else if (f.trigger == "rest" && f.resting)
                    triggerNow = true;
                else if (f.trigger == "timer" && f.resting && f.item.rules[rule::early])
                    triggerNow = true;
            }
        }
        if (triggerNow) {
            f.triggered = true;
            f.end = 0;
            if (quenched) {
                scopedParticle(level, f.dimension, f.pos, effects::quenchParticle(f.item), f.item.scopeId);
                if (f.smokeReserved) {
                    bt::smoke::release(f.item.scopeId, f.dimension);
                    f.smokeReserved = false;
                }
                f.removeModel(level);
                f.done = true;
            } else {
                f.render(level, region);
                bool const createsSmoke = smokeEffectEnabled(f.item);
                effects::trigger(level, *dim, f.item, f.pos, f.model.value_or(ActorUniqueID{}), now, face);
                if (createsSmoke && f.smokeReserved) f.smokeReserved = false;
                bool follow = f.item.def.kind == Smoke && f.item.rules[rule::smokeFollow] > .5f &&
                              smokeEffectEnabled(f.item) && f.live(level);
                if (follow) {
                    f.following = true;
                    f.followUntil = now + std::max(1u, f.item.rules.ticks(rule::smokeLife));
                    effects::moveSmoke(*f.model, f.pos, f.item.scopeId);
                } else {
                    f.removeModel(level);
                    f.done = true;
                }
            }
            continue;
        }
        if (f.done) continue;
        f.render(level, region);
        if (f.triggered && f.following) {
            effects::moveSmoke(*f.model, f.pos, f.item.scopeId);
        } else if (!f.triggered) {
            effects::flight(level, *dim, f.item, f.pos, f.resting, now);
            if (f.item.debug && f.item.rules[rule::trail]) effects::marker(level, f.item, f.dimension, f.pos);
        }
    }
    effects::tick(level, now);
    for (auto& f : flights) {
        if (f.done && f.smokeReserved) {
            bt::smoke::release(f.item.scopeId, f.dimension);
            f.smokeReserved = false;
        }
    }
    std::erase_if(flights, [](Flight const& f) { return f.done; });
}
} // namespace bt
