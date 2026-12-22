// SPDX-License-Identifier: GPL-3.0-only
#include "Effects.h"
#include "protocol/FireArea.h"
#include "ll/api/memory/Hook.h"
#include "mc/world/actor/ActorDamageSource.h"
#include "mc/world/actor/ActorDamageByActorSource.h"
#include "mc/world/actor/ActorHurtResult.h"
#include "mc/world/actor/HurtParameters.h"
#include "mc/entity/components/OnFireComponent.h"
#include "Panel.h"
#include "mc/entity/components/AbilitiesComponent.h"
#include "ll/api/mod/NativeMod.h"
#include "mc/world/level/Level.h"
#include "mc/world/level/BlockSource.h"
#include "mc/world/level/ShapeType.h"
#include "mc/world/level/dimension/Dimension.h"
#include "mc/world/level/block/Block.h"
#include "mc/world/level/block/BlockChangeContext.h"
#include "mc/world/actor/player/Player.h"
#include "mc/world/phys/HitResult.h"
#include "mc/world/phys/AABB.h"
#include "mc/entity/components_json_legacy/ExplodeComponent.h"
#include "mc/deps/shared_types/legacy/actor/ActorDamageCause.h"
#include "mc/network/MinecraftPackets.h"
#include "mc/network/packet/CameraInstructionPacket.h"
#include "Foley.h"
#include "mc/network/packet/StopSoundPacket.h"
#include "mc/network/packet/SpawnParticleEffectPacket.h"
#include <set>
#include <unordered_map>
#include <mutex>
#include <limits>
namespace bt::effects {
using namespace rule;
using audio::Cue;
namespace {
using Cause = SharedTypes::Legacy::ActorDamageCause;
using Sound = SharedTypes::Legacy::LevelSoundEvent;
struct Area {
    Payload item;
    int dim;
    Vec3 center;
    Tick start, end;
    std::vector<firezone::Cell> cells;
    unsigned id = 0;
    std::set<uint32_t> viewers;
};
std::vector<Area> areas;
std::unordered_map<ActorUniqueID, Tick> ringingUntil;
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
    if (item->kind == Frag && self && item->inHand) return {key + "cook", {name}};
    key += item->kind == Frag ? "frag" : cause == Cause::Projectile ? "impact" : "burn";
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
    if (!r.affects(item.kind, own, a.isCreative(), a.isSpectator())) return false;
    if ((item.kind == Frag || item.kind == Bottle) && panel::protectedTester(static_cast<Player&>(a)))
        return false;
    if (own) return true;
    if (owner && !r[team]) {
        for (auto& tag : owner->getTags())
            if (tag.starts_with("bt_team:") && a.hasTag(tag)) return false;
    }
    return true;
}
template <class F> void targets(Level& level, Dimension& dim, Vec3 pos, float radius, Payload const& item, F fn) {
    auto& region = dim.getBlockSourceFromMainChunkSource();
    auto span = Vec3{radius, radius, radius};
    std::set<ActorUniqueID> ids;
    for (auto* a : region.getEntities(AABB{pos - span, pos + span}))
        if (a && (a->isPlayer() || a->hasCategory(ActorCategory::Mob))) ids.insert(a->getOrCreateUniqueID());
    // A dimension query may omit a non-collidable creative player.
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
// Scope the native immunity change to one synchronous hit. Do not send ability
// packets, change game mode, or affect damage from unrelated sources afterward.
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
        // Damage listeners can invalidate components. Resolve again after the hit.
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
        // Self-inflicted area damage must not be filtered as PvP.
        HurtParameters params{};
        params.mKnockback = cause == Cause::Projectile && item.kind == Bottle && item.rules[bottlePush];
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
        ll::mod::NativeMod::current()->getLogger().info("BT test hit kind={} loss={} health={} self={}",
                                                        int(item.kind), loss, health, id == item.owner);
        if (auto* p = level.getPlayer(item.owner)) p->sendMessage(fmt::format("§6实际扣血  §f{}", loss));
    }
}
void blast(Level& level, Dimension& dim, Vec3 pos, Payload const& item, ActorUniqueID model) {
    auto& r = item.rules;
    auto& region = dim.getBlockSourceFromMainChunkSource();
    bool frag = item.kind == Frag;
    if (frag)
        targets(level, dim, pos, r[radius], item, [&](Actor& a) {
            auto eye = a.getEyePos();
            auto body = (eye + a.getFeetPos()) * .5f;
            float d = length(body - pos);
            if (d > r[radius]) return;
            bool hidden = blocked(region, pos, body) && blocked(region, pos, eye);
            if (hidden && r[cover]) return;
            bool lethal = !hidden && r[kill] && d <= r[killRadius];
            float amount = r.damage(d);
            if (lethal) amount = std::max(amount, float(a.getHealth()) + 1);
            auto cause = (!r[armor] || (lethal && r[pierce])) ? Cause::Magic : Cause::EntityExplosion;
            auto id = a.getOrCreateUniqueID();
            hurt(level, a, item, amount, cause);
            if (auto* target = level.fetchEntity(id, false); target && target->isAlive() && r[push]) {
                float power = (1 - d / r[radius]) * r[push];
                target->lerpMotion(target->getVelocity() + (body - pos) * (power / std::max(.1f, d)) +
                                   Vec3{0, .2f * power, 0});
                target->sendMotionPacketIfNeeded();
            }
        });
    // Let Bedrock resolve block resistance, with both native entity effects disabled.
    bool terrain = r[blocks] && r[frag ? breakBlocks : destroy];
    if (terrain) {
        ExplodeComponent effect{};
        effect.mExplosionPower = frag ? r[breakRadius] : 1.5f;
        effect.mMaxResistance = std::numeric_limits<float>::max();
        effect.mDamageScaling = 0;
        effect.mKnockbackScaling = 0;
        effect.mBreaksBlocks = true;
        effect.mAllowUnderwater = true;
        effect.mParticleType = SharedTypes::Legacy::LevelEvent::ParticlesExplosion;
        effect.mSoundEffect = Sound::Undefined;
        if (auto* actor = level.fetchEntity(model, false)) effect.explode(*actor, pos);
    }
    auto dimension = int(dim.getDimensionId());
    foley::emit(level, dimension, pos, frag ? Cue::Blast : Cue::Glass);
    if (!frag) foley::emit(level, dimension, pos, Cue::Pour, .66f);
    if (frag) level.spawnParticleEffect("minecraft:huge_explosion_emitter", pos, &dim);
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
void flash(Level& level, Dimension& dim, Vec3 pos, Payload const& item, Tick now) {
    auto& r = item.rules;
    auto& region = dim.getBlockSourceFromMainChunkSource();
    level.spawnParticleEffect("bedrock_throw:flash", pos, &dim);
    foley::emit(level, int(dim.getDimensionId()), pos, Cue::Bang, .9f);
    level.forEachPlayer([&](Player& p) {
        if (dim.getDimensionId() != p.getDimensionId() || !eligible(p, level.getPlayer(item.owner), item))
            return true;
        auto eye = p.getEyePos();
        auto delta = pos - eye;
        auto d = length(delta);
        if (d > r[flashRadius] || (r[walls] && blocked(region, pos, eye))) return true;
        auto power = r.flashPower(d, dot(p.getViewVector(1.f), delta) / std::max(.01f, d));
        veil(p, r[blind] * power, 1, 1, 1);
        if (item.debug && r[numbers])
            ll::mod::NativeMod::current()->getLogger().info("BT test flash blind={} ringing={}", r[blind] * power,
                                                            r[ringing] * power);
        float seconds = r[ringing] * power;
        if (seconds >= .1f) {
            auto& end = ringingUntil[p.getOrCreateUniqueID()];
            end = std::max(end, now + Tick(std::lround(seconds * 20)));
            foley::send(p, eye, Cue::Ring, .38f * power);
        }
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
    for (auto const& box : shapes)
        top = std::max(top, box.max.y - base.y);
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
                      uint16_t(age),
                      uint16_t(a.end - a.start),
                      uint16_t(near ? a.cells.size() : 0),
                      op};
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
    // Stagger validation so concurrent areas don't rescan their entire footprint on the same tick.
    if (age)
        std::erase_if(area.cells, [&](Cell c) {
            if (c.face == 0 && age >= c.delay + 16u) return true;
            if ((unsigned(int(c.x) * 31 + int(c.z) * 7 + int(c.y)) + unsigned(age)) % 5) return false;
            auto h = [&](firezone::Pos p) { return surface(region, location(area, p), r[water]); };
            if (h(c.pos()) != c.height) return true;
            if (c.face == firezone::falling || c.height) return false;
            int support = h(c.pos().step(c.face ^ 1));
            return c.face == 1 ? support != 16 : support <= 0;
        });
    syncFire(level, area, age, initial != area.cells.size(), area.cells.empty());
    if (area.cells.empty() || age % r.ticks(interval)) return;
    float reach = std::hypot(r[burnRadius] + 1, std::max(r[flowDown], r[splashUp]) + 2);
    targets(level, dim, area.center, reach, area.item, [&](Actor& a) {
        if (r[water] && a.isInWater()) return;
        auto box = a.getAABB();
        auto hit = std::any_of(area.cells.begin(), area.cells.end(), [&](Cell c) {
            if (!c.active(unsigned(age)) || c.face == firezone::falling) return false;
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
void marker(Level& level, Payload const& item, int dim, Vec3 const& pos) {
    auto* p = level.getPlayer(item.owner);
    if (!p || !p->isCreative() || int(p->getDimensionId()) != dim) return;
    SpawnParticleEffectPacket packet(pos, "minecraft:basic_crit_particle", static_cast<uchar>(dim), std::nullopt);
    packet.sendTo(*p);
}
void trigger(Level& level, Dimension& dim, Payload const& item, Vec3 const& pos, ActorUniqueID model, Tick now,
             int face) {
    auto& r = item.rules;
    int id = int(dim.getDimensionId());
    if (item.debug && r[rule::range]) {
        float rad = r[item.kind == Bottle  ? burnRadius
                      : item.kind == Smoke ? smokeRadius
                      : item.kind == Flash ? flashRadius
                                           : radius];
        for (int i = 0; i < 36; i++) {
            float angle = i * .174532925f;
            marker(level, item, id, pos + Vec3{rad * std::cos(angle), .12f, rad * std::sin(angle)});
        }
    }
    if (item.kind == Frag) {
        blast(level, dim, pos, item, model);
        return;
    }
    if (item.kind == Flash) {
        flash(level, dim, pos, item, now);
        return;
    }
    auto& region = dim.getBlockSourceFromMainChunkSource();
    if (item.kind == Bottle) {
        if (r[water] && wet(region, pos)) return;
        targets(level, dim, pos, 1.6f, item, [&](Actor& a) {
            if (a.getOrCreateUniqueID() != model && length(a.getFeetPos() - pos) < 1.6f &&
                !blocked(region, pos, a.getEyePos()))
                hurt(level, a, item, r[impact], Cause::Projectile);
        });
        blast(level, dim, pos, item, model);
        areas.push_back({item, id, pos, now, now + r.ticks(burnLife)});
        spread(areas.back(), region, face);
    } else {
        areas.push_back({item, id, pos, now, now + r.ticks(smokeLife)});
        foley::emit(level, id, pos, Cue::Vent, .74f);
    }
}
void tick(Level& level, Tick now) {
    std::erase_if(ringingUntil, [&](auto const& entry) {
        if (now < entry.second) return false;
        if (auto* p = level.getPlayer(entry.first)) {
            auto stop = MinecraftPackets::createPacket(MinecraftPacketIds::StopSound);
            if (stop) {
                auto& s = static_cast<StopSoundPacket&>(*stop);
                s.mName = "bedrock_throw.ring";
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
            if (area.item.kind == Bottle) foley::emit(level, area.dim, area.center, Cue::Out, .49f);
            if (area.item.kind == Bottle) syncFire(level, area, now - area.start, false, true);
            continue;
        }
        auto dim = level.getDimension(DimensionType(area.dim)).lock();
        if (!dim || !dim->getBlockSourceFromMainChunkSource().hasChunksAt(block(area.center), 2, false)) {
            if (area.item.kind == Bottle) syncFire(level, area, now - area.start, false, true);
            area.end = now;
            continue;
        }
        auto age = now - area.start;
        if (area.item.kind == Bottle) {
            burn(level, *dim, area, age);
            if (area.cells.empty()) area.end = now;
            continue;
        }
        auto& r = area.item.rules;
        float scale = r.smokeScale(age / 20.f), rad = scale * r[smokeRadius];
        if (age >= 10 && (age - 10) % 29 == 0 && area.end - now > 4)
            foley::emit(level, area.dim, area.center, Cue::Hiss, .5f * std::min(1.f, float(area.end - now) / 32));
        if (r[aiCover]) visible.push_back({area.center, rad, area.dim});
        if (age % 6 || rad < .1f) continue;
        static constexpr std::array smoke{"bedrock_throw:smoke_white", "bedrock_throw:smoke_red",
                                          "bedrock_throw:smoke_green", "bedrock_throw:smoke_purple"};
        int n = std::clamp(int(rad * r[density] / 35.f), 2, 28);
        for (int i = 0; i < n; i++) {
            float a = 2.39996f * i + age * .08f, dist = rad * std::sqrt(float(i) / n);
            auto at = area.center + Vec3{dist * std::cos(a), .1f + rad * .25f * float(i % 4), dist * std::sin(a)};
            level.spawnParticleEffect(smoke[int(r[tint])], at, &*dim);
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
            // Survival damage remains entirely native. Discard attribution on
            // extinguish or refresh by another source.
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
    std::erase_if(areas, [&](Area const& a) { return a.end <= now; });
    std::lock_guard guard(smokeLock);
    clouds.swap(visible);
}
void clear() {
    ringingUntil.clear();
    embers.clear();
    areas.clear();
    std::lock_guard guard(smokeLock);
    clouds.clear();
}
size_t size() { return areas.size(); }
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
