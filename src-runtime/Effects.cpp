// SPDX-License-Identifier: GPL-3.0-only
#include <nlohmann/json.hpp>
#include "Effects.h"
#include "Blast.h"
#include "Foley.h"
#include "Panel.h"
#include "protocol/FireArea.h"
#include "ll/api/memory/Hook.h"
#include "ll/api/mod/NativeMod.h"
#include "mc/deps/shared_types/legacy/actor/ActorDamageCause.h"
#include "mc/entity/components/AbilitiesComponent.h"
#include "mc/entity/components/OnFireComponent.h"
#include "mc/entity/components_json_legacy/ExplodeComponent.h"
#include "mc/network/MinecraftPackets.h"
#include "mc/network/packet/CameraInstructionPacket.h"
#include "mc/network/packet/StopSoundPacket.h"
#include "mc/network/packet/SpawnParticleEffectPacket.h"
#include "mc/world/actor/ActorDamageByActorSource.h"
#include "mc/world/actor/ActorDamageSource.h"
#include "mc/world/actor/ActorHurtResult.h"
#include "mc/world/actor/HurtParameters.h"
#include "mc/world/actor/player/Player.h"
#include "mc/world/effect/EffectDuration.h"
#include "mc/world/effect/MobEffectInstance.h"
#include "mc/world/level/BlockSource.h"
#include "mc/world/level/Level.h"
#include "mc/world/level/ShapeType.h"
#include "mc/world/level/block/Block.h"
#include "mc/world/level/block/BlockChangeContext.h"
#include "mc/world/level/dimension/Dimension.h"
#include "mc/world/phys/AABB.h"
#include "mc/world/phys/HitResult.h"
#include <algorithm>
#include <array>
#include <cctype>
#include <limits>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <unordered_map>
#include <vector>

namespace bt::effects {
using namespace rule;
using audio::Cue;
using Json = nlohmann::json;
namespace {
using Cause = SharedTypes::Legacy::ActorDamageCause;
using Sound = SharedTypes::Legacy::LevelSoundEvent;

bool defaultDamage(Kind k) { return k == Frag || k == Bottle; }
bool defaultExplosion(Kind k) { return k == Frag || k == Bottle; }
bool defaultKnockback(Kind k) { return k == Frag; }
bool defaultSmoke(Kind k) { return k == Smoke; }
bool defaultFlash(Kind k) { return k == Flash; }
bool defaultTinnitus(Kind k) { return k == Flash; }
bool defaultFireArea(Kind k) { return k == Bottle; }
bool defaultSound(Kind) { return true; }

struct Part {
    bool enabled = false;
    bool defaults = true;
    Json const* cfg = nullptr;
};
Part component(Payload const& item, std::string_view key, bool fallback) {
    auto const& effects = item.def.effects;
    if (!effects.is_object() || effects.empty()) return {fallback, true, nullptr};
    auto it = effects.find(std::string(key));
    if (it == effects.end() || it->is_null() || (it->is_boolean() && !it->get<bool>()))
        return {false, false, nullptr};
    if (it->is_boolean()) return {true, false, nullptr};
    return {true, false, &*it};
}
float number(Json const* cfg, std::initializer_list<char const*> keys, float fallback) {
    if (!cfg) return fallback;
    if (cfg->is_number()) return cfg->get<float>();
    if (!cfg->is_object()) return fallback;
    for (auto key : keys) {
        auto it = cfg->find(key);
        if (it == cfg->end()) continue;
        if (it->is_number()) return it->get<float>();
        if (it->is_boolean()) return it->get<bool>() ? 1.f : 0.f;
    }
    return fallback;
}
bool has(Json const* cfg, std::initializer_list<char const*> keys) {
    if (!cfg || !cfg->is_object()) return false;
    for (auto key : keys)
        if (cfg->contains(key)) return true;
    return false;
}
bool flag(Json const* cfg, std::initializer_list<char const*> keys, bool fallback) {
    if (!cfg) return fallback;
    if (cfg->is_boolean()) return cfg->get<bool>();
    if (!cfg->is_object()) return fallback;
    for (auto key : keys) {
        auto it = cfg->find(key);
        if (it == cfg->end()) continue;
        if (it->is_boolean()) return it->get<bool>();
        if (it->is_number()) return it->get<float>() != 0;
    }
    return fallback;
}
std::string text(Json const* cfg, std::initializer_list<char const*> keys, std::string fallback = {}) {
    if (!cfg) return fallback;
    if (cfg->is_string()) return cfg->get<std::string>();
    if (!cfg->is_object()) return fallback;
    for (auto key : keys) {
        auto it = cfg->find(key);
        if (it != cfg->end() && it->is_string()) return it->get<std::string>();
    }
    return fallback;
}
std::string lower(std::string value) {
    for (auto& c : value) c = char(std::tolower(static_cast<unsigned char>(c)));
    return value;
}
std::string normalized(std::string value) {
    value = lower(std::move(value));
    if (auto p = value.rfind(':'); p != std::string::npos) value = value.substr(p + 1);
    for (auto& c : value)
        if (c == '-' || c == ' ') c = '_';
    return value;
}
std::optional<Cue> cueFromName(std::string name) {
    name = normalized(std::move(name));
    for (unsigned i = 0; i < unsigned(Cue::Count); ++i)
        if (normalized(audio::bank[i].name) == name) return Cue(i);
    static constexpr std::pair<char const*, Cue> aliases[]{
        {"explode", Cue::Blast}, {"explosion", Cue::Blast}, {"throw", Cue::Toss},     {"equip", Cue::DrawFrag},
        {"impact", Cue::Stone},  {"flash", Cue::Bang},     {"tinnitus", Cue::Ring}, {"smoke", Cue::Vent},
        {"fire", Cue::Fire},     {"ignite", Cue::Ignite},  {"extinguish", Cue::Out}};
    for (auto const& [key, cue] : aliases)
        if (name == key) return cue;
    return std::nullopt;
}
std::vector<Json const*> strings(Json const& j, std::initializer_list<char const*> keys = {}) {
    std::vector<Json const*> result;
    if (j.is_string()) {
        result.push_back(&j);
        return result;
    }
    if (j.is_array()) {
        for (auto const& e : j)
            if (e.is_string()) result.push_back(&e);
        return result;
    }
    if (j.is_object()) {
        for (auto key : keys) {
            auto it = j.find(key);
            if (it != j.end()) {
                auto sub = strings(*it);
                result.insert(result.end(), sub.begin(), sub.end());
            }
        }
    }
    return result;
}

// Smoke sprites remain in world space for 1.7 seconds. Keep their previous
// emission footprints for visibility queries without moving the old plume.
struct Footprint {
    Vec3 pos;
    Tick at;
    float radius;
};
struct Area {
    Payload item;
    int dim;
    Vec3 center;
    Tick start, end;
    bool fire = false;
    std::vector<firezone::Cell> cells;
    unsigned id = 0;
    float radius = 6, grow = 2, fade = 3, density = 100;
    bool cover = true;
    int tint = 0;
    std::string particle;
    std::set<uint32_t> viewers;
    std::optional<ActorUniqueID> source;
    std::vector<Footprint> trail;
    bool hiss = false, nozzle = false, attached = false;
};
std::vector<Area> areas;
// One entry per active projectile, consumed on the same simulation tick.
std::unordered_map<ActorUniqueID, Vec3> smokePositions;
struct Ringing {
    Tick until = 0;
    std::string name;
};
std::unordered_map<ActorUniqueID, Ringing> ringingUntil;
struct Ember {
    Payload item;
    int dim;
    Tick next, end;
    uint32_t session;
    int fireTicks;
    bool creative;
};
std::unordered_map<ActorUniqueID, Ember> embers;

int fireTicks(Actor& a) {
    auto f = a.getEntityContext().tryGetComponent<OnFireComponent>();
    return f ? f->mOnFireTicks : 0;
}
// Native hurt owns the actual damage, armour handling and attacker.
// Scope the label to its synchronous call, including nested damage listeners.
struct Label {
    Actor* target;
    Payload const& item;
    Cause cause;
    static inline thread_local Label* current = nullptr;
    Label* previous = std::exchange(current, this);
    ~Label() { current = previous; }
};
using Message = std::pair<std::string, std::vector<std::string>>;
LL_TYPE_INSTANCE_HOOK(DeathMessage, ll::memory::HookPriority::Normal, ActorDamageSource,
                      &ActorDamageSource::getDeathMessage, Message, std::string const& name, Actor* dead) {
    auto* label = Label::current;
    auto cause = mCause;
    if (!label && cause != Cause::FireTick) return origin(name, dead);
    auto* victim = dead ? dead : (label ? label->target : nullptr);
    if (!victim || !victim->isPlayer() || victim->getLevel().isClientSide()) return origin(name, dead);
    auto id = victim->getOrCreateUniqueID();
    Payload const* item = nullptr;
    if (label && label->target == victim && label->cause == cause)
        item = &label->item;
    else if (cause == Cause::FireTick && !isEntitySource() && !isBlockSource()) {
        auto it = embers.find(id);
        if (it != embers.end() && !it->second.creative && int(victim->getDimensionId()) == it->second.dim &&
            panel::sessionOf(static_cast<Player&>(*victim)) == it->second.session &&
            fireTicks(*victim) <= it->second.fireTicks && !victim->isInWater() && !victim->isCreative())
            item = &it->second.item;
    }
    if (!item) return origin(name, dead);
    bool self = id == item->owner;
    std::string key = "death.attack.bedrock_throw.";
    if (item->def.kind == Frag && self && item->inHand) return {key + "cook", {name}};
    key += item->def.kind == Frag ? "frag" : cause == Cause::Projectile ? "impact" : "burn";
    if (self) return {key + ".self", {name}};
    if (auto* owner = victim->getLevel().getPlayer(item->owner))
        return {key + ".player", {name, owner->getRealName()}};
    return {key, {name}};
}

struct Cloud {
    Vec3 center;
    float radius;
    int dim;
};
std::mutex smokeLock;
std::vector<Cloud> clouds;
float dot(Vec3 a, Vec3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
float length(Vec3 v) { return std::sqrt(dot(v, v)); }
BlockPos block(Vec3 v) { return {int(std::floor(v.x)), int(std::floor(v.y)), int(std::floor(v.z))}; }
Vec3 center(BlockPos b) { return {b.x + .5f, b.y + .1f, b.z + .5f}; }
bool blocked(BlockSource& region, Vec3 from, Vec3 to) {
    if (length(from - to) < .02f) return false;
    return region
               .clip(
                   from, to, false, ShapeType::Collision, 128, false, false, nullptr,
                   [](BlockSource const&, Block const&, bool) { return true; }, false)
               .mType == HitResultType::Tile;
}
bool eligible(Actor& a, Player* owner, Payload const& item) {
    auto& r = item.rules;
    if (!a.isAlive() || a.isSpectator()) return false;
    if (!a.isPlayer()) return r[mobs] && a.hasCategory(ActorCategory::Mob);
    bool own = a.getOrCreateUniqueID() == item.owner;
    if (!r.affects(item.def.kind, own, a.isCreative(), a.isSpectator())) return false;
    if ((item.def.kind == Frag || item.def.kind == Bottle) && panel::protectedTester(static_cast<Player&>(a)))
        return false;
    if (own) return true;
    if (owner && !r[team]) {
        for (auto& tag : owner->getTags())
            if (tag.starts_with("bt_team:") && a.hasTag(tag)) return false;
    }
    return true;
}
template <class F>
void targets(Level& level, Dimension& dim, Vec3 pos, float radius, Payload const& item, F fn) {
    auto& region = dim.getBlockSourceFromMainChunkSource();
    auto span = Vec3{radius, radius, radius};
    std::set<ActorUniqueID> ids;
    for (auto* a : region.getEntities(AABB{pos - span, pos + span}))
        if (a && (a->isPlayer() || a->hasCategory(ActorCategory::Mob))) ids.insert(a->getOrCreateUniqueID());
    level.forEachPlayer([&](Player& p) {
        if (p.getDimensionId() == dim.getDimensionId() && length(p.getFeetPos() - pos) <= radius + 2)
            ids.insert(p.getOrCreateUniqueID());
        return true;
    });
    for (auto id : ids) {
        auto* a = level.fetchEntity(id, false);
        if (!a || a->getDimensionId() != dim.getDimensionId() || !eligible(*a, level.getPlayer(item.owner), item))
            continue;
        fn(*a);
    }
}
struct CreativeHit {
    Level& level;
    ActorUniqueID id;
    bool restore = false;
    CreativeHit(Level& world, Actor& target, ActorUniqueID actorId) : level(world), id(actorId) {
        if (!target.isPlayer() || !target.isCreative()) return;
        if (auto comp = target.getEntityContext().tryGetComponent<AbilitiesComponent>()) {
            auto& ability = comp->mAbilities->getAbility(AbilitiesIndex::Invulnerable);
            if (ability.mType == Ability::Type::Bool && ability.mValue->mBoolVal) {
                restore = true;
                ability.mValue->mBoolVal = false;
            }
        }
    }
    ~CreativeHit() {
        if (!restore) return;
        if (auto* p = level.getPlayer(id); p && p->isCreative()) {
            if (auto comp = p->getEntityContext().tryGetComponent<AbilitiesComponent>()) {
                auto& ability = comp->mAbilities->getAbility(AbilitiesIndex::Invulnerable);
                if (ability.mType == Ability::Type::Bool) ability.mValue->mBoolVal = true;
            }
        }
    }
};
void hurt(Level& level, Actor& target, Payload const& item, float damage, Cause cause) {
    if (damage <= 0) return;
    auto id = target.getOrCreateUniqueID();
    auto health = target.getHealth();
    {
        CreativeHit hit(level, target, id);
        Label label{&target, item, cause};
        HurtParameters params{};
        auto knock = component(item, "knockback", defaultKnockback(item.def.kind));
        params.mKnockback = cause == Cause::Projectile && item.def.kind == Bottle && item.rules[bottlePush] &&
                            !knock.enabled;
        params.mIgnition = false;
        params.mExtraKnockbackPower = 0.f;
        if (auto* p = level.getPlayer(item.owner); p && p != &target) {
            ActorDamageByActorSource source(*p, cause);
            target.hurt(source, damage, params);
        } else {
            ActorDamageSource source(cause, {});
            target.hurt(source, damage, params);
        }
    }
    if (item.debug && item.rules[numbers]) {
        auto* after = level.fetchEntity(id, false);
        auto loss = std::max(0, health - (after ? after->getHealth() : 0));
        ll::mod::NativeMod::current()->getLogger().info("BT test hit id={} loss={} health={} self={}", item.def.id,
                                                        loss, health, id == item.owner);
        if (auto* p = level.getPlayer(item.owner)) p->sendMessage(fmt::format("§6实际扣血  §f{}", loss));
    }
}
void damageEffect(Level& level, Dimension& dim, Vec3 pos, Payload const& item, Part const& part,
                  ActorUniqueID model) {
    auto const& r = item.rules;
    auto const* cfg = part.cfg;
    auto& region = dim.getBlockSourceFromMainChunkSource();
    bool bottle = item.def.kind == Bottle;
    bool frag = item.def.kind == Frag;
    // Frag menus edit every damage parameter in Rules. The bottle's damage
    // menus edit impact, so max damage must also come from Rules there.
    bool legacyBottle = bottle && !cfg;
    bool cover = frag ? r[rule::cover] : flag(cfg, {"cover"}, r[rule::cover]);
    float radius = frag ? r[rule::radius] : number(cfg, {"radius"}, bottle ? 1.6f : r[rule::radius]);
    if (!(radius > 0)) return;
    float maxDamage = frag ? r[rule::maxDamage]
                           : bottle ? r[rule::impact]
                                    : number(cfg, {"maxDamage", "max", "amount", "damage"}, r[rule::maxDamage]);
    bool flat = legacyBottle || has(cfg, {"amount", "damage"});
    float minDamage = frag ? r[rule::minDamage]
                                      : number(cfg, {"minDamage", "min"}, flat ? maxDamage : r[rule::minDamage]);
    int curve = frag ? int(std::lround(r[rule::curve])) : int(std::lround(number(cfg, {"curve"}, r[rule::curve])));
    bool armor = frag ? bool(r[rule::armor]) : flag(cfg, {"armor"}, legacyBottle ? true : bool(r[rule::armor]));
    bool kill = frag ? bool(r[rule::kill]) : flag(cfg, {"kill"}, legacyBottle ? false : bool(r[rule::kill]));
    bool pierce = frag ? bool(r[rule::pierce]) : flag(cfg, {"pierce"}, legacyBottle ? false : bool(r[rule::pierce]));
    float killRadius = frag ? r[rule::killRadius]
                            : number(cfg, {"killRadius"}, legacyBottle ? 0.f : r[rule::killRadius]);
    bool configured = has(cfg, {"radius", "minDamage", "min", "curve"});
    bool falloff = frag || (!bottle && configured) || (bottle && !legacyBottle && configured);
    targets(level, dim, pos, radius, item, [&](Actor& a) {
        if (legacyBottle && a.getOrCreateUniqueID() == model) return;
        auto eye = a.getEyePos();
        auto feet = a.getFeetPos();
        auto body = (eye + feet) * .5f;
        float d = length(legacyBottle ? feet - pos : body - pos);
        if (legacyBottle ? d >= radius : d > radius) return;
        bool hidden = blocked(region, pos, body) && blocked(region, pos, eye);
        if (legacyBottle ? blocked(region, pos, eye) : hidden && cover) return;
        float amount = maxDamage;
        if (falloff) {
            float t = 1 - std::clamp(d / radius, 0.f, 1.f);
            if (curve == 1) t *= t;
            if (curve == 2) t = 1;
            amount = minDamage + t * (maxDamage - minDamage);
        }
        bool lethal = !legacyBottle && !hidden && kill && d <= killRadius;
        if (lethal) amount = std::max(amount, float(a.getHealth()) + 1);
        auto cause = legacyBottle || (bottle && !has(cfg, {"armor"})) ? Cause::Projectile
                                                                       : (!armor || (lethal && pierce))
                                                                             ? Cause::Magic
                                                                             : Cause::EntityExplosion;
        hurt(level, a, item, amount, cause);
    });
}

void explosionEffect(Level& level, Dimension& dim, Vec3 pos, Payload const& item, Part const& part,
                     ActorUniqueID model) {
    auto const& r = item.rules;
    auto const* cfg = part.cfg;
    bool frag = item.def.kind == Frag;
    bool bottle = item.def.kind == Bottle;
    bool breaks = frag ? r[blocks] && r[breakBlocks]
                       : bottle ? r[blocks] && r[destroy]
                                : false;
    float power = frag ? r[breakRadius] : number(cfg, {"power"}, 1.5f);
    if (breaks && model.rawID != 0) {
        ExplodeComponent effect{};
        effect.mExplosionPower = std::clamp(power, 0.f, 16.f);
        effect.mMaxResistance = std::numeric_limits<float>::max();
        effect.mDamageScaling = 0;
        effect.mKnockbackScaling = 0;
        effect.mBreaksBlocks = true;
        effect.mAllowUnderwater = true;
        effect.mParticleType = SharedTypes::Legacy::LevelEvent::ParticlesExplosion;
        effect.mSoundEffect = Sound::Undefined;
        if (auto* actor = level.fetchEntity(model, false)) effect.explode(*actor, pos);
    }
    if (cfg && cfg->is_object()) {
        if (auto p = cfg->find("particle"); p != cfg->end() && p->is_string())
            level.spawnParticleEffect(p->get<std::string>(), pos, &dim);
        if (auto s = cfg->find("sound"); s != cfg->end() && s->is_string()) {
            auto cue = frag ? Cue::Blast : Cue::Glass;
            foley::emit(level, int(dim.getDimensionId()), pos, item.def, cue,
                        number(cfg, {"soundGain", "gain"}, 1.f), number(cfg, {"soundPitch", "pitch"}, 1.f),
                        s->get<std::string>());
        }
    }
}

void knockbackEffect(Level& level, Dimension& dim, Vec3 pos, Payload const& item, Part const& part) {
    auto const& r = item.rules;
    auto const* cfg = part.cfg;
    bool frag = item.def.kind == Frag;
    bool bottle = item.def.kind == Bottle;
    float radius = frag ? r[rule::radius] : number(cfg, {"radius"}, r[rule::radius]);
    float base = frag ? r[rule::push] : bottle ? r[rule::bottlePush] : number(cfg, {"power"}, 0.f);
    if (!(radius > 0) || !(base > 0)) return;
    bool cover = frag ? r[rule::cover] : flag(cfg, {"cover"}, r[rule::cover]);
    auto& region = dim.getBlockSourceFromMainChunkSource();
    targets(level, dim, pos, radius, item, [&](Actor& a) {
        auto body = (a.getEyePos() + a.getFeetPos()) * .5f;
        float d = length(body - pos);
        if (d > radius || (cover && blocked(region, pos, body))) return;
        float power = (1 - d / radius) * base;
        float up = number(cfg, {"up"}, .2f * power);
        a.lerpMotion(a.getVelocity() + (body - pos) * (power / std::max(.1f, d)) + Vec3{0, up, 0});
        a.sendMotionPacketIfNeeded();
    });
}

void smokeEffect(Level& level, Dimension& dim, Vec3 pos, Payload const& item, Part const& part, Tick now,
                 ActorUniqueID model) {
    auto const& r = item.rules;
    auto const* cfg = part.cfg;
    bool bound = item.def.kind == Smoke;
    Area area{item, int(dim.getDimensionId()), pos, now, now, false};
    area.hiss = component(item, "sound", true).enabled;
    if (bound && r[smokeFollow] && model.rawID && level.fetchEntity(model, false)) {
        area.source = model;
        area.nozzle = r[smokeEmitter] && component(item, "particle", true).enabled;
    }
    area.radius = std::clamp(bound ? r[smokeRadius] : number(cfg, {"radius"}, r[smokeRadius]), .5f, 64.f);
    float duration = std::clamp(bound ? r[smokeLife] : number(cfg, {"duration", "life"}, r[smokeLife]), .1f, 120.f);
    area.end = now + Tick(std::lround(duration * 20.f));
    area.grow = std::clamp(bound ? r[grow] : number(cfg, {"grow"}, r[grow]), 0.f, duration);
    area.fade = std::clamp(bound ? r[fade] : number(cfg, {"fade"}, r[fade]), 0.f, duration);
    area.density = std::clamp(bound ? r[density] : number(cfg, {"density"}, r[density]), 1.f, 100.f);
    area.cover = bound ? bool(r[aiCover]) : flag(cfg, {"cover", "aiCover", "ai_cover"}, r[aiCover]);
    area.tint = std::clamp(bound ? int(std::lround(r[tint])) : int(std::lround(number(cfg, {"tint"}, r[tint]))), 0, 3);
    area.particle = text(cfg, {"particle"});
    if (!item.def.smokeParticle.empty()) area.particle = item.def.smokeParticle;
    if (areas.size() < 512) areas.push_back(std::move(area));
}

void burst(Level& level, Dimension& dim, Vec3 pos, std::string const& id, int count, float spread, float height) {
    if (id.empty() || count <= 0) return;
    count = std::min(count, 32);
    auto& region = dim.getBlockSourceFromMainChunkSource();
    for (int i = 0; i < count; ++i) {
        if (!spread) {
            level.spawnParticleEffect(id, pos + Vec3{0, height, 0}, &dim);
            break;
        }
        float angle = 2.399963f * i;
        float d = spread * std::sqrt((i + .5f) / count);
        auto at = pos + Vec3{std::cos(angle) * d, height, std::sin(angle) * d};
        if (!region.hasChunksAt(block(at), 1, false)) continue;
        level.spawnParticleEffect(id, at, &dim);
    }
}

void particleNode(Level& level, Dimension& dim, Vec3 pos, Json const& node) {
    if (node.is_string()) {
        burst(level, dim, pos, node.get<std::string>(), 1, 0, 0);
        return;
    }
    if (!node.is_object()) return;
    std::string id = text(&node, {"id", "particle", "name"});
    if (id.empty()) return;
    int count = std::clamp(int(std::lround(number(&node, {"count"}, 1.f))), 1, 32);
    float spread = std::max(0.f, number(&node, {"spread", "radius"}, 0.f));
    float height = number(&node, {"height", "y"}, 0.f);
    burst(level, dim, pos, id, count, spread, height);
}

void particleEffect(Level& level, Dimension& dim, Vec3 pos, Payload const& item, Part const& part) {
    auto const* cfg = part.cfg;
    if (part.defaults || !cfg) {
        if (item.def.kind == Frag) {
            auto explosion = component(item, "explosion", true);
            if (!has(explosion.cfg, {"particle"})) bt::blast::emit(level, dim, pos);
        }
        else if (item.def.kind == Flash) burst(level, dim, pos, "bedrock_throw:flash", 1, 0, 0);
        return;
    }
    if (cfg->is_string()) {
        burst(level, dim, pos, cfg->get<std::string>(), 1, 0, 0);
        return;
    }
    if (cfg->is_array()) {
        for (auto const& node : *cfg) particleNode(level, dim, pos, node);
        return;
    }
    if (!cfg->is_object()) return;
    for (auto key : {"burst", "trigger", "on_trigger"}) {
        auto it = cfg->find(key);
        if (it == cfg->end()) continue;
        if (it->is_array()) {
            for (auto const& node : *it) particleNode(level, dim, pos, node);
        } else {
            particleNode(level, dim, pos, *it);
        }
        return;
    }
    if (text(cfg, {"mode"}) != "state") particleNode(level, dim, pos, *cfg);
}

Cue primaryCue(Kind kind) {
    if (kind == Frag) return Cue::Blast;
    if (kind == Flash) return Cue::Bang;
    if (kind == Smoke) return Cue::Vent;
    return Cue::Glass;
}

void playSound(Level& level, Dimension& dim, Vec3 pos, Payload const& item, Part const& part) {
    int dimension = int(dim.getDimensionId());
    auto emit = [&](Cue cue, float gain, float pitch = 1, std::string const& event = {}) {
        foley::emit(level, dimension, pos, item.def, cue, gain, pitch, event);
    };
    auto defaults = [&] {
        if (item.def.kind == Frag) emit(Cue::Blast, 1.f);
        else if (item.def.kind == Flash) emit(Cue::Bang, .9f);
        else if (item.def.kind == Smoke) emit(Cue::Vent, .74f);
        else {
            emit(Cue::Glass, 1.f);
            emit(Cue::Pour, .66f);
        }
    };
    auto const* cfg = part.cfg;
    if (part.defaults || !cfg) return defaults();
    Cue primary = primaryCue(item.def.kind);
    if (cfg->is_string()) return emit(primary, .9f, 1, cfg->get<std::string>());
    if (cfg->is_array()) {
        int n = 0;
        for (auto const& e : *cfg) {
            if (++n > 8) break;
            if (e.is_string()) emit(primary, .9f, 1, e.get<std::string>());
            else if (e.is_object()) {
                auto name = text(&e, {"event", "sound", "id", "name"});
                auto cue = primary;
                auto cueName = text(&e, {"cue", "channel"});
                if (auto c = cueFromName(cueName); c && !cueName.empty()) cue = *c;
                emit(cue, number(&e, {"gain", "volume"}, .9f), number(&e, {"pitch"}, 1.f), name);
            }
        }
        return;
    }
    if (!cfg->is_object()) return defaults();
    float gain = number(cfg, {"gain", "volume"}, 1.f);
    float pitch = number(cfg, {"pitch"}, 1.f);
    if (auto it = cfg->find("cues"); it != cfg->end() && it->is_object()) {
        int n = 0;
        for (auto const& [key, value] : it->items()) {
            if (++n > 8) break;
            auto cue = cueFromName(key);
            if (!cue) continue;
            if (value.is_string()) emit(*cue, gain, pitch, value.get<std::string>());
            else if (value.is_object()) {
                auto event = text(&value, {"event", "sound", "id", "name"});
                emit(*cue, number(&value, {"gain", "volume"}, gain), number(&value, {"pitch"}, pitch), event);
            }
        }
        return;
    }
    if (auto it = cfg->find("events"); it != cfg->end() && it->is_array()) {
        int n = 0;
        for (auto const& e : *it) {
            if (++n > 8) break;
            if (e.is_string()) emit(primary, gain, pitch, e.get<std::string>());
        }
        return;
    }
    auto event = text(cfg, {"event", "sound", "id", "name"});
    auto cue = primary;
    auto cueName = text(cfg, {"cue", "channel"});
    if (auto c = cueFromName(cueName); c && !cueName.empty()) cue = *c;
    if (!event.empty()) return emit(cue, gain, pitch, event);
    defaults();
}

void statusOne(Actor& target, std::string name, Json const* entry, Json const* top, float fallbackDuration) {
    struct EffectInfo {
        char const* name;
        unsigned id;
    };
    static constexpr EffectInfo effects[]{
        {"speed", 1},            {"slowness", 2},       {"haste", 3},         {"mining_fatigue", 4},
        {"strength", 5},         {"instant_health", 6}, {"instant_damage", 7}, {"jump_boost", 8},
        {"nausea", 9},           {"regeneration", 10},  {"resistance", 11},   {"fire_resistance", 12},
        {"water_breathing", 13}, {"invisibility", 14},  {"blindness", 15},    {"night_vision", 16},
        {"hunger", 17},          {"weakness", 18},      {"poison", 19},       {"wither", 20},
        {"health_boost", 21},    {"absorption", 22},    {"saturation", 23},   {"levitation", 24},
        {"fatal_poison", 25},    {"conduit_power", 26}, {"slow_falling", 27}, {"bad_omen", 28},
        {"village_hero", 29},    {"darkness", 30},      {"trial_omen", 31},   {"raid_omen", 36}};
    name = normalized(std::move(name));
    if (name.starts_with("minecraft_")) name.erase(0, 10);
    unsigned id = 0;
    for (auto const& e : effects)
        if (name == e.name) {
            id = e.id;
            break;
        }
    if (!id) return;
    float seconds = number(entry, {"duration"}, number(top, {"duration"}, fallbackDuration));
    float ticksValue = has(entry, {"duration_ticks", "ticks"}) ? number(entry, {"duration_ticks", "ticks"}, 0)
                                                                 : seconds * 20.f;
    int ticks = std::clamp(int(std::lround(ticksValue)), 1, 1200);
    float ampValue = number(entry, {"amplifier"}, number(top, {"amplifier"}, -1.f));
    if (ampValue < 0) ampValue = std::max(0.f, number(entry, {"level"}, number(top, {"level"}, 1.f)) - 1.f);
    int amplifier = std::clamp(int(std::lround(ampValue)), 0, 9);
    bool visible = flag(entry, {"show_particles", "particles", "visible"},
                        flag(top, {"show_particles", "particles", "visible"}, true));
    MobEffectInstance instance(id, EffectDuration{ticks});
    instance.mAmplifier = amplifier;
    instance.mEffectVisible = visible;
    instance.mAmbient = flag(entry, {"ambient"}, false);
    target.addEffect(instance);
}

void statusEffect(Level& level, Dimension& dim, Vec3 pos, Payload const& item, Part const& part) {
    Json const* cfg = part.cfg;
    if (!cfg) return;
    float radius = number(cfg, {"radius"}, item.def.kind == Flash ? item.rules[flashRadius] : 4.f);
    float duration = number(cfg, {"duration"}, 5.f);
    if (!(radius > 0)) return;
    std::vector<std::pair<std::string, Json const*>> list;
    if (cfg->is_string()) list.push_back({cfg->get<std::string>(), cfg});
    else if (cfg->is_array()) {
        for (auto const& e : *cfg)
            if (e.is_string()) list.push_back({e.get<std::string>(), &e});
            else if (e.is_object()) {
                auto name = text(&e, {"id", "effect", "name", "type"});
                if (!name.empty()) list.push_back({name, &e});
            }
    } else if (cfg->is_object()) {
        auto single = text(cfg, {"id", "effect", "name", "type"});
        if (!single.empty()) list.push_back({single, cfg});
        else {
            for (auto const& [key, value] : cfg->items()) {
                if (key == "radius" || key == "duration" || key == "amplifier" || key == "level" ||
                    key == "particles" || key == "ambient")
                    continue;
                if (value.is_boolean() && !value.get<bool>()) continue;
                list.push_back({key, value.is_object() ? &value : cfg});
            }
        }
    }
    if (list.size() > 8) list.resize(8);
    targets(level, dim, pos, radius, item, [&](Actor& target) {
        for (auto const& [name, entry] : list) statusOne(target, name, entry, cfg, duration);
    });
}

void veil(Player& p, float seconds, float red, float green, float blue) {
    if (seconds < .05f) return;
    auto packet = MinecraftPackets::createPacket(MinecraftPacketIds::CameraInstruction);
    if (!packet) return;
    auto& cam = static_cast<CameraInstructionPacket&>(*packet);
    auto& fade = cam.mCameraInstruction.get().mFade.get().emplace();
    auto& time = fade.mTime.get().emplace();
    time.mFadeInTime = .05f;
    time.mHoldTime = seconds * .45f;
    time.mFadeOutTime = seconds * .55f;
    auto& color = fade.mColor.get().emplace();
    color.mRed = red;
    color.mGreen = green;
    color.mBlue = blue;
    packet->sendTo(p);
}
float flashPower(Player& p, Vec3 pos, float radius, bool distance, bool facing, float back) {
    auto delta = pos - p.getEyePos();
    float d = length(delta);
    if (d > radius) return 0;
    float t = distance ? 1 - d / std::max(.01f, radius) : 1.f;
    if (facing) {
        float b = std::clamp(back * .01f, 0.f, 1.f);
        t *= std::lerp(b, 1.f, std::clamp((dot(p.getViewVector(1.f), delta) / std::max(.01f, d) + 1) * .5f, 0.f, 1.f));
    }
    return t;
}
void flashEffect(Level& level, Dimension& dim, Vec3 pos, Payload const& item, Part const& part) {
    auto const* cfg = part.cfg;
    auto& region = dim.getBlockSourceFromMainChunkSource();
    bool bound = item.def.kind == Flash;
    float radius = bound ? item.rules[flashRadius] : number(cfg, {"radius"}, item.rules[flashRadius]);
    float blind = bound ? item.rules[rule::blind] : number(cfg, {"duration", "blind"}, item.rules[rule::blind]);
    bool walls = bound ? bool(item.rules[rule::walls]) : flag(cfg, {"walls"}, item.rules[rule::walls]);
    bool facing = bound ? bool(item.rules[rule::facing]) : flag(cfg, {"facing"}, item.rules[rule::facing]);
    bool distance = bound ? bool(item.rules[rule::distance]) : flag(cfg, {"distance"}, item.rules[rule::distance]);
    float back = bound ? item.rules[rule::back] : number(cfg, {"back"}, item.rules[rule::back]);
    level.forEachPlayer([&](Player& p) {
        if (dim.getDimensionId() != p.getDimensionId() || !eligible(p, level.getPlayer(item.owner), item)) return true;
        if (walls && blocked(region, pos, p.getEyePos())) return true;
        float power = flashPower(p, pos, radius, distance, facing, back);
        veil(p, blind * power, 1, 1, 1);
        if (item.debug && item.rules[numbers])
            ll::mod::NativeMod::current()->getLogger().info("BT test flash blind={}", blind * power);
        return true;
    });
}
void tinnitusEffect(Level& level, Dimension& dim, Vec3 pos, Payload const& item, Part const& part, Tick now) {
    auto const* cfg = part.cfg;
    auto& region = dim.getBlockSourceFromMainChunkSource();
    bool bound = item.def.kind == Flash;
    float radius = bound ? item.rules[flashRadius] : number(cfg, {"radius"}, item.rules[flashRadius]);
    float ringing = bound ? item.rules[rule::ringing] : number(cfg, {"duration", "seconds"}, item.rules[rule::ringing]);
    float volume = number(cfg, {"gain", "volume"}, .38f);
    bool walls = bound ? bool(item.rules[rule::walls]) : flag(cfg, {"walls"}, item.rules[rule::walls]);
    bool facing = bound ? bool(item.rules[rule::facing]) : flag(cfg, {"facing"}, item.rules[rule::facing]);
    bool distance = bound ? bool(item.rules[rule::distance]) : flag(cfg, {"distance"}, item.rules[rule::distance]);
    float back = bound ? item.rules[rule::back] : number(cfg, {"back"}, item.rules[rule::back]);
    auto eventName = text(cfg, {"event", "sound", "id", "name"});
    if (eventName.empty()) eventName = foley::event(item.def, Cue::Ring);
    level.forEachPlayer([&](Player& p) {
        if (dim.getDimensionId() != p.getDimensionId() || !eligible(p, level.getPlayer(item.owner), item)) return true;
        if (walls && blocked(region, pos, p.getEyePos())) return true;
        float power = flashPower(p, pos, radius, distance, facing, back);
        float seconds = ringing * power;
        if (seconds < .1f) return true;
        auto& ring = ringingUntil[p.getOrCreateUniqueID()];
        if (ring.until < now) ring.name = eventName.empty() ? "bedrock_throw.ring" : eventName;
        ring.until = std::max(ring.until, now + Tick(std::lround(seconds * 20)));
        foley::send(p, p.getEyePos(), Cue::Ring, volume * power, 1, eventName);
        if (item.debug && item.rules[numbers])
            ll::mod::NativeMod::current()->getLogger().info("BT test flash ringing={}", seconds);
        return true;
    });
}

using firezone::Cell;
BlockPos location(Area const& a, firezone::Pos p) { return block(a.center) + BlockPos{p.x, p.y, p.z}; }
// Query collision, not selection. Grass, flowers and vines have no blocking surface.
int surface(BlockSource& region, BlockPos b, bool quench) {
    if (b.y < region.getMinHeight() || b.y >= region.getMaxHeight() || !region.hasChunksAt(b, 0, false)) return -1;
    if (quench && wet(region, center(b))) return -1;
    auto& tile = region.getBlock(b);
    if (tile.isAir() || tile.getTypeName() == "minecraft:fire") return 0;
    if (region.isSolidBlockingBlock(b.x, b.y, b.z)) return 16;
    Vec3 base{float(b.x), float(b.y), float(b.z)};
    std::vector<AABB> shapes;
    region.fetchAABBs(shapes, AABB{base + Vec3{.48f, .001f, .48f}, base + Vec3{.52f, .999f, .52f}}, false);
    float top = 0;
    for (auto const& box : shapes) top = std::max(top, box.max.y - base.y);
    return std::clamp(int(std::round(top * 16)), 0, 16);
}
unsigned nextFire = 0;
void spread(Area& a, BlockSource& region, int face) {
    auto& r = a.item.rules;
    if (++nextFire == 0) ++nextFire;
    a.id = nextFire;
    a.cells = firezone::spread(r, face, [&](auto p) { return surface(region, location(a, p), r[water]); });
    if (r[fire] && r[igniteBlocks]) {
        auto flame = Block::tryGetFromRegistry(HashedString("minecraft:fire"));
        BlockChangeContext context{};
        context.mTickSchedulingEnabled = true;
        if (flame)
            for (auto c : a.cells) {
                auto pos = location(a, c.pos());
                if (c.face == 1 && !c.height && region.getBlock(pos).isAir() && !wet(region, center(pos)))
                    region.setBlock(pos, *flame, 3, nullptr, context);
            }
    }
}
void overrideRule(Rules& r, Json const* cfg, Key key, std::initializer_list<char const*> keys) {
    if (has(cfg, keys)) r[key] = number(cfg, keys, r[key]);
}
void fireEffect(Level& level, Dimension& dim, Vec3 pos, Payload const& source, Part const& part, int face, Tick now) {
    Json const* cfg = part.cfg;
    auto item = source;
    if (item.def.kind != Bottle) {
        overrideRule(item.rules, cfg, burnRadius, {"radius"});
        overrideRule(item.rules, cfg, burnLife, {"duration", "life"});
        overrideRule(item.rules, cfg, burnDamage, {"damage"});
        overrideRule(item.rules, cfg, interval, {"interval"});
        overrideRule(item.rules, cfg, splashUp, {"splashUp", "splash_up", "up"});
        overrideRule(item.rules, cfg, flowDown, {"flowDown", "flow_down", "down"});
        overrideRule(item.rules, cfg, wallFire, {"wallFire", "wall_fire"});
        overrideRule(item.rules, cfg, drip, {"drip"});
        overrideRule(item.rules, cfg, ceilingFire, {"ceilingFire"});
        overrideRule(item.rules, cfg, ceilingRadius, {"ceilingRadius"});
        overrideRule(item.rules, cfg, ceilingLife, {"ceilingLife"});
        overrideRule(item.rules, cfg, ceilingLight, {"ceilingLight"});
        overrideRule(item.rules, cfg, ignitePlayer, {"ignitePlayer", "ignite_player", "ignitePlayers"});
        overrideRule(item.rules, cfg, igniteMob, {"igniteMob", "ignite_mob", "igniteMobs"});
        overrideRule(item.rules, cfg, afterburn, {"afterburn"});
        overrideRule(item.rules, cfg, igniteBlocks, {"igniteBlocks", "ignite_blocks"});
        overrideRule(item.rules, cfg, destroy, {"destroy"});
        overrideRule(item.rules, cfg, water, {"water"});
    }
    item.rules[burnLife] = std::clamp(item.rules[burnLife], .05f, 45.f);
    item.rules[interval] = std::clamp(item.rules[interval], .05f, 60.f);
    item.rules[burnRadius] = std::clamp(item.rules[burnRadius], .5f, 8.f);
    item.rules[splashUp] = std::clamp(item.rules[splashUp], 0.f, 6.f);
    item.rules[flowDown] = std::clamp(item.rules[flowDown], 0.f, 16.f);
    auto& region = dim.getBlockSourceFromMainChunkSource();
    if (item.rules[water] && wet(region, pos)) {
        level.spawnParticleEffect(quenchParticle(source), pos, &dim);
        return;
    }
    if (areas.size() >= 512) return;
    Area area{item, int(dim.getDimensionId()), pos, now, now + std::max(1u, item.rules.ticks(burnLife)), true};
    area.attached = face == firezone::ceiling;
    spread(area, region, face);
    if (!area.cells.empty()) areas.push_back(std::move(area));
    if (auto particle = text(cfg, {"particle"}); !particle.empty())
        level.spawnParticleEffect(particle, pos, &dim);
}

void syncFire(Level& level, Area& a, Tick age, bool changed, bool done = false) {
    if (!done && !changed && age % 5) return;
    if (done && a.viewers.empty()) return;
    std::set<uint32_t> watching;
    auto b = block(a.center);
    level.forEachPlayer([&](Player& p) {
        if (int(p.getDimensionId()) != a.dim) return true;
        auto session = panel::sessionOf(p);
        if (!session) return true;
        bool old = a.viewers.contains(session);
        auto delta = p.getEyePos() - a.center;
        bool near = !done && dot(delta, delta) <= 64 * 64;
        if (near) watching.insert(session);
        if ((!near && !old) || (near && old && !changed)) return true;
        FireArea pkt;
        auto op = !near ? FireArea::Remove : old ? FireArea::Update : age ? FireArea::Snapshot : FireArea::Create;
        pkt.header = {session,
                      a.id,
                      a.dim,
                      b.x,
                      b.y,
                      b.z,
                      uint16_t(std::min<Tick>(age, 65535)),
                      uint16_t(std::min<uint32_t>(a.item.rules.ticks(burnLife), 65535)),
                      uint16_t(near ? a.cells.size() : 0),
                      op,
                      uint16_t(std::min(a.item.rules.ticks(ceilingLife), a.item.rules.ticks(burnLife))),
                      uint16_t(bool(a.item.rules[ceilingLight]))};
        if (near) std::copy(a.cells.begin(), a.cells.end(), pkt.cells.begin());
        pkt.sendTo(p);
        if (a.item.debug && a.item.rules[numbers])
            ll::mod::NativeMod::current()->getLogger().info("BT fire id={} op={} cells={} age={}", a.id, int(op),
                                                           pkt.header.count, age);
        return true;
    });
    a.viewers.swap(watching);
}
void burn(Level& level, Dimension& dim, Area& area, Tick age) {
    auto& r = area.item.rules;
    auto& region = dim.getBlockSourceFromMainChunkSource();
    auto initial = area.cells.size();
    auto overhead = std::min(r.ticks(ceilingLife), r.ticks(burnLife));
    if (age)
        std::erase_if(area.cells, [&](Cell c) {
            if (area.attached && (c.face == firezone::ceiling || c.face == firezone::falling) &&
                age >= c.delay + overhead) return true;
            if ((unsigned(int(c.x) * 31 + int(c.z) * 7 + int(c.y)) + unsigned(age)) % 5) return false;
            auto h = [&](firezone::Pos p) { return surface(region, location(area, p), r[water]); };
            if (h(c.pos()) != c.height) return true;
            if (c.face == firezone::falling || c.height) return false;
            int support = h(c.pos().step(c.face ^ 1));
            return c.face == 1 ? support != 16 : support <= 0;
        });
    syncFire(level, area, age, initial != area.cells.size(), area.cells.empty());
    if (area.cells.empty() || age % std::max(1u, r.ticks(interval))) return;
    float reach = std::hypot((area.attached ? r[ceilingRadius] : r[burnRadius]) + 1, std::max(r[flowDown], r[splashUp]) + 2);
    targets(level, dim, area.center, reach, area.item, [&](Actor& a) {
        if (r[water] && a.isInWater()) return;
        auto box = a.getAABB();
        auto hit = std::any_of(area.cells.begin(), area.cells.end(), [&](Cell c) {
            if (!c.active(unsigned(age), overhead) || c.face == firezone::falling) return false;
            auto pos = center(location(area, c.pos()));
            pos.y += c.height / 16.f;
            float dx = .5f, dz = .5f;
            if (c.face == 0) pos.y += .45f;
            if (c.face >= 2) {
                float side = (c.face % 2 ? -.29f : .29f);
                if (c.face >= 4) {
                    pos.x += side;
                    dx = .21f;
                } else {
                    pos.z += side;
                    dz = .21f;
                }
            }
            if (box.max.x <= pos.x - dx || box.min.x >= pos.x + dx || box.max.z <= pos.z - dz ||
                box.min.z >= pos.z + dz || box.max.y <= pos.y - .1f ||
                box.min.y >= pos.y + (c.face == 0 ? .45f : .9f))
                return false;
            Vec3 nearest{std::clamp(pos.x, box.min.x, box.max.x), std::clamp(pos.y, box.min.y, box.max.y),
                         std::clamp(pos.z, box.min.z, box.max.z)};
            return !blocked(region, pos, nearest);
        });
        if (!hit) return;
        if (r[a.isPlayer() ? ignitePlayer : igniteMob] && r[afterburn]) {
            auto before = fireTicks(a);
            a.setOnFire(int(r[afterburn]), true);
            if (a.isPlayer()) {
                auto now = area.start + age;
                auto id = a.getOrCreateUniqueID();
                auto sid = panel::sessionOf(static_cast<Player&>(a));
                auto ticks = fireTicks(a);
                if (a.isCreative() || ticks > before)
                    embers.insert_or_assign(id, Ember{area.item, area.dim, now + 20, now + r.ticks(afterburn), sid,
                                                      ticks, a.isCreative()});
            }
        }
        hurt(level, a, area.item, r[burnDamage], Cause::Fire);
    });
}
} // namespace

bool installMessages() { return DeathMessage::hook() == 0; }
void uninstallMessages() { DeathMessage::unhook(); }
bool wet(BlockSource& region, Vec3 const& pos) {
    auto name = region.getLiquidBlock(block(pos)).getTypeName();
    return name == "minecraft:water" || name == "minecraft:flowing_water";
}
bool quenched(Payload const& item, BlockSource& region, Vec3 const& pos) {
    auto part = component(item, "fire_area", defaultFireArea(item.def.kind));
    if (!part.enabled) return false;
    bool enabled = item.def.kind == Bottle || !part.cfg ? item.rules[water]
                                                          : flag(part.cfg, {"water"}, item.rules[water]);
    return enabled && wet(region, pos);
}
std::string quenchParticle(Payload const& item) {
    auto part = component(item, "fire_area", defaultFireArea(item.def.kind));
    if (part.cfg) {
        if (auto particle = text(part.cfg, {"particle"}); !particle.empty()) return particle;
    }
    return "bedrock_throw:steam";
}
void marker(Level& level, Payload const& item, int dim, Vec3 const& pos) {
    auto* p = level.getPlayer(item.owner);
    if (!p || !p->isCreative() || int(p->getDimensionId()) != dim) return;
    SpawnParticleEffectPacket packet(pos, "minecraft:basic_crit_particle", static_cast<uchar>(dim), std::nullopt);
    packet.sendTo(*p);
}

void flight(Level& level, Dimension& dim, Payload const& item, Vec3 const& pos, bool resting, Tick now) {
    auto part = component(item, "particle", true);
    if (!part.enabled) return;
    std::vector<std::string> ids;
    int every = 3;
    int count = 1;
    float spread = 0, height = 0;
    bool onlyMoving = false;
    if (part.defaults || !part.cfg) {
        if (item.def.kind == Bottle) {
            ids = {"bedrock_throw:cinder"};
            every = 2;
        } else {
            ids = {"minecraft:basic_smoke_particle"};
            every = 3;
            onlyMoving = true;
        }
    } else if (part.cfg->is_string()) {
        ids = {part.cfg->get<std::string>()};
    } else if (part.cfg->is_array()) {
        for (auto const* e : strings(*part.cfg))
            if (e) ids.push_back(e->get<std::string>());
    } else if (part.cfg->is_object()) {
        auto const& cfg = *part.cfg;
        bool stateMode = text(&cfg, {"mode"}) == "state";
        if (auto it = cfg.find("state"); it != cfg.end())
            for (auto const* e : strings(*it)) ids.push_back(e->get<std::string>());
        if (auto it = cfg.find("trail"); it != cfg.end())
            for (auto const* e : strings(*it)) ids.push_back(e->get<std::string>());
        if (auto it = cfg.find("flight"); it != cfg.end())
            for (auto const* e : strings(*it)) ids.push_back(e->get<std::string>());
        if (ids.empty() && stateMode) {
            auto id = text(&cfg, {"id", "particle", "name"});
            if (!id.empty()) ids.push_back(id);
        }
        every = std::clamp(int(std::lround(number(&cfg, {"every", "interval"}, 3.f))), 1, 40);
        count = std::clamp(int(std::lround(number(&cfg, {"stateCount", "count"}, 1.f))), 1, 16);
        spread = std::max(0.f, number(&cfg, {"spread", "radius"}, 0.f));
        height = number(&cfg, {"height", "y"}, 0.f);
    }
    if (ids.empty() || (onlyMoving && resting)) return;
    if (now % Tick(every)) return;
    for (auto const& id : ids) burst(level, dim, pos, id, count, spread, height);
}

void trigger(Level& level, Dimension& dim, Payload const& item, Vec3 const& pos, ActorUniqueID model, Tick now,
             int face) {
    auto& r = item.rules;
    int id = int(dim.getDimensionId());
    if (item.debug && r[rule::range]) {
        float rad = r[radius];
        if (component(item, "flash", defaultFlash(item.def.kind)).enabled) rad = r[flashRadius];
        else if (component(item, "smoke", defaultSmoke(item.def.kind)).enabled) rad = r[smokeRadius];
        else if (component(item, "fire_area", defaultFireArea(item.def.kind)).enabled) rad = r[burnRadius];
        for (int i = 0; i < 36; i++) {
            float angle = i * .174532925f;
            marker(level, item, id, pos + Vec3{rad * std::cos(angle), .12f, rad * std::sin(angle)});
        }
    }
    if (auto part = component(item, "damage", defaultDamage(item.def.kind)); part.enabled)
        damageEffect(level, dim, pos, item, part, model);
    if (auto part = component(item, "explosion", defaultExplosion(item.def.kind)); part.enabled)
        explosionEffect(level, dim, pos, item, part, model);
    if (auto part = component(item, "knockback", defaultKnockback(item.def.kind)); part.enabled)
        knockbackEffect(level, dim, pos, item, part);
    if (auto part = component(item, "smoke", defaultSmoke(item.def.kind)); part.enabled)
        smokeEffect(level, dim, pos, item, part, now, model);
    if (auto part = component(item, "flash", defaultFlash(item.def.kind)); part.enabled)
        flashEffect(level, dim, pos, item, part);
    if (auto part = component(item, "tinnitus", defaultTinnitus(item.def.kind)); part.enabled)
        tinnitusEffect(level, dim, pos, item, part, now);
    if (auto part = component(item, "status_effect", false); part.enabled)
        statusEffect(level, dim, pos, item, part);
    if (auto part = component(item, "fire_area", defaultFireArea(item.def.kind)); part.enabled)
        fireEffect(level, dim, pos, item, part, face, now);
    if (auto part = component(item, "particle", true); part.enabled)
        particleEffect(level, dim, pos, item, part);
    if (auto part = component(item, "sound", defaultSound(item.def.kind)); part.enabled)
        playSound(level, dim, pos, item, part);
}

void moveSmoke(ActorUniqueID model, Vec3 const& pos) {
    if (model.rawID && std::isfinite(pos.x) && std::isfinite(pos.y) && std::isfinite(pos.z))
        smokePositions.insert_or_assign(model, pos);
}

void tick(Level& level, Tick now) {
    std::erase_if(ringingUntil, [&](auto const& entry) {
        if (now < entry.second.until) return false;
        if (auto* p = level.getPlayer(entry.first)) {
            auto stop = MinecraftPackets::createPacket(MinecraftPacketIds::StopSound);
            if (stop) {
                auto& s = static_cast<StopSoundPacket&>(*stop);
                s.mName = entry.second.name.empty() ? "bedrock_throw.ring" : entry.second.name;
                s.mStopAll = false;
                s.mStopMusicLegacy = false;
                s.sendTo(*p);
            }
        }
        return true;
    });
    std::vector<Cloud> visible;
    for (auto& area : areas) {
        if (now >= area.end) {
            if (area.fire) {
                foley::emit(level, area.dim, area.center, Cue::Out, .49f, 1,
                            foley::event(area.item.def, Cue::Out));
                syncFire(level, area, now - area.start, false, true);
            }
            continue;
        }
        if (area.source) {
            auto it = smokePositions.find(*area.source);
            if (it != smokePositions.end()) area.center = it->second;
            else area.source.reset(); // Lost the carrier. Finish the plume at its last valid position.
        }
        auto dim = level.getDimension(DimensionType(area.dim)).lock();
        if (!dim || !dim->getBlockSourceFromMainChunkSource().hasChunksAt(block(area.center), 2, false)) {
            if (area.fire) syncFire(level, area, now - area.start, false, true);
            area.end = now;
            continue;
        }
        auto age = now - area.start;
        if (area.fire) {
            burn(level, *dim, area, age);
            if (area.cells.empty()) area.end = now;
            continue;
        }
        float duration = float(area.end - area.start) / 20.f;
        float elapsed = float(age) / 20.f;
        float remaining = duration - elapsed;
        float scale = remaining <= 0 ? 0.f
                                     : std::min({1.f, area.grow > 0 ? elapsed / area.grow : 1.f,
                                                 area.fade > 0 ? remaining / area.fade : 1.f});
        float rad = scale * area.radius;
        if (area.hiss && age >= 10 && (age - 10) % 29 == 0 && area.end - now > 4)
            foley::emit(level, area.dim, area.center, Cue::Hiss, .5f * std::min(1.f, float(area.end - now) / 32), 1,
                        foley::event(area.item.def, Cue::Hiss));
        if (area.cover) {
            visible.push_back({area.center, rad, area.dim});
            std::erase_if(area.trail, [&](auto const& old) { return now - old.at >= 34; });
            for (auto const& old : area.trail) {
                float fraction = 1.f - float(now - old.at) / 34.f;
                float footprint = std::min(rad, old.radius * fraction);
                auto delta = old.pos - area.center;
                if (footprint > .1f && dot(delta, delta) > .0625f)
                    visible.push_back({old.pos, footprint, area.dim});
            }
            if (area.source && age % 6 == 0 && rad >= .1f) {
                if (!area.trail.empty() && length(area.trail.back().pos - area.center) < .25f)
                    area.trail.pop_back();
                area.trail.push_back({area.center, now, rad});
            }
        }
        if (area.source && area.nozzle && age % 3 == 0 && remaining > .2f) {
            static constexpr std::array jets{"bedrock_throw:vent_white", "bedrock_throw:vent_red",
                                              "bedrock_throw:vent_green", "bedrock_throw:vent_purple"};
            // A pack's custom smoke takes priority over a mismatched white nozzle.
            if (area.particle.empty() || age % 6 == 0)
                level.spawnParticleEffect(area.particle.empty() ? jets[area.tint] : area.particle,
                                          area.center + Vec3{0, .24f, 0}, &*dim);
        }
        if (age % 6 || rad < .1f) continue;
        static constexpr std::array smoke{"bedrock_throw:smoke_white", "bedrock_throw:smoke_red",
                                          "bedrock_throw:smoke_green", "bedrock_throw:smoke_purple"};
        int n = std::clamp(int(rad * area.density / 35.f), 2, 28);
        for (int i = 0; i < n; i++) {
            float a = 2.39996f * i + age * .08f, dist = rad * std::sqrt(float(i) / n);
            auto at = area.center + Vec3{dist * std::cos(a), .1f + rad * .25f * float(i % 4), dist * std::sin(a)};
            level.spawnParticleEffect(area.particle.empty() ? smoke[area.tint] : area.particle, at, &*dim);
        }
    }
    for (auto it = embers.begin(); it != embers.end();) {
        auto& entry = it->second;
        auto* p = level.getPlayer(it->first);
        if (!p || !p->isAlive() || p->isCreative() != entry.creative || int(p->getDimensionId()) != entry.dim ||
            now > entry.end || (entry.item.rules[water] && p->isInWater()) ||
            panel::sessionOf(*p) != entry.session ||
            !eligible(*p, level.getPlayer(entry.item.owner), entry.item)) {
            it = embers.erase(it);
            continue;
        }
        if (!entry.creative) {
            int ticks = fireTicks(*p);
            if (ticks <= 0 || ticks > entry.fireTicks) {
                it = embers.erase(it);
                continue;
            }
            entry.fireTicks = ticks;
        } else if (now >= entry.next) {
            entry.next = now + 20;
            hurt(level, *p, entry.item, 1.f, Cause::FireTick);
        }
        ++it;
    }
    smokePositions.clear();
    std::erase_if(areas, [&](Area const& a) { return a.end <= now; });
    std::lock_guard guard(smokeLock);
    clouds.swap(visible);
}
void clear() {
    ringingUntil.clear();
    embers.clear();
    areas.clear();
    smokePositions.clear();
    std::lock_guard guard(smokeLock);
    clouds.clear();
}
size_t size() {
    // Follow-mode smoke already owns one live Flight in the world limit.
    return std::count_if(areas.begin(), areas.end(), [](Area const& a) { return !a.source; });
}
extern "C" __declspec(dllexport) bool BT_SmokeOccludes(int dim, float ax, float ay, float az, float bx, float by,
                                                       float bz) {
    Vec3 a{ax, ay, az}, line = Vec3{bx, by, bz} - a;
    std::lock_guard guard(smokeLock);
    for (auto& c : clouds)
        if (c.dim == dim && c.radius > 0) {
            float t = std::clamp(dot(c.center - a, line) / std::max(.00001f, dot(line, line)), 0.f, 1.f);
            if (length(a + line * t - c.center) <= c.radius) return true;
        }
    return false;
}
} // namespace bt::effects
