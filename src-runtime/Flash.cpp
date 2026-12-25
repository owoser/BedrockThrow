// SPDX-License-Identifier: GPL-3.0-only
#include "Flash.h"
#include "protocol/Flash.h"
#ifndef BT_FLASH_UNIT_TEST
#include "Effects.h"
#include "Panel.h"
#include "Scope.h"
#include "ll/api/mod/NativeMod.h"
#include "ll/api/service/Bedrock.h"
#include "mc/platform/UUID.h"
#include "mc/network/NetworkIdentifier.h"
#include "mc/world/actor/Actor.h"
#include "mc/world/actor/ActorCategory.h"
#include "mc/world/actor/ActorType.h"
#include "mc/world/actor/player/Player.h"
#include "mc/world/attribute/AttributeInstance.h"
#include "mc/world/attribute/AttributeModifier.h"
#include "mc/world/attribute/AttributeModifierOperation.h"
#include "mc/world/attribute/AttributeOperands.h"
#include "mc/world/attribute/MutableAttributeWithContext.h"
#include "mc/world/attribute/SharedAttributes.h"
#include "mc/world/level/BlockPos.h"
#include "mc/world/level/BlockSource.h"
#include "mc/world/level/Level.h"
#include "mc/world/level/block/Block.h"
#include "mc/world/level/dimension/Dimension.h"
#include "mc/world/phys/AABB.h"
#if __has_include("Smoke.h")
#include "Smoke.h"
#else
namespace bt::smoke {
float thickness(int dimension, Vec3 const& from, Vec3 const& to);
}
#endif
#else
// BT_FLASH_UNIT_TEST includes the real source after defining minimal engine,
// panel and packet harness types in tests/unit/flash_runtime.cpp.
#endif
#include <nlohmann/json.hpp>
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <deque>
#include <cmath>
#include <cstdint>
#include <limits>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace bt::flash {
using namespace rule;
#ifdef BT_FLASH_UNIT_TEST
namespace test {
void captureSnapshot(FlashSnapshot const& packet, Player& player);
}
#endif
namespace {

constexpr mce::UUID SlowModifierId{0x4254464C41534831ull, 0x434F4E4355535301ull};
constexpr auto SlowModifierName = "bedrock_throw.flash.concuss";
constexpr float MinSlowChange = .005f;

struct Record {
    State state;
    Rules rules{};
    std::array<perception::Policy, ChannelCount> policies{};
    Tick concussStart = 0;
    int dimension = 0;
    std::uint32_t panelSession = 0;
    bool player = false;
    bool slowApplied = false;
    float slowAmount = 0.f;
    float maxSlowdown = .4f;
    float tinnitusGain = 0.f;
    bool customTinnitus = false;
    std::array<char, tinnitusEventBytes> tinnitusEvent{};
};

std::mutex stateLock;
std::unordered_map<ActorUniqueID, Record> states;
std::vector<ActorUniqueID> activeMobIds;
std::size_t mobCursor = 0;
std::atomic<std::uint32_t> revisionCounter{0};
std::atomic_bool messagesReady{false};
constexpr std::size_t maxPendingQueries = 64;
constexpr std::size_t maxQueryConnections = 256;
constexpr std::size_t queryDrainPerTick = 32;
constexpr auto queryCooldown = std::chrono::milliseconds(250);
struct PendingQuery {
    NetworkIdentifier network;
    std::uint32_t session = 0;
    std::uint32_t revision = 0;
};
std::mutex queryLock;
std::deque<PendingQuery> pendingQueries;
std::unordered_map<NetworkIdentifier, std::chrono::steady_clock::time_point> queryNextAllowed;
Tick lastServerTick = 0;

// Shared by the packet handler and the runtime test harness. The caller must
// not hold queryLock. Timestamps are injected so cooldown behaviour is
// deterministic without sleeping or replacing the production algorithm.
bool admitQuery(NetworkIdentifier const& network, std::chrono::steady_clock::time_point now,
                std::uint32_t session, std::uint32_t revision) {
    if (!session) return false;
    std::lock_guard guard(queryLock);
    auto next = queryNextAllowed.find(network);
    if (next != queryNextAllowed.end()) {
        if (now < next->second) return false;
        next->second = now + queryCooldown;
    } else {
        if (queryNextAllowed.size() >= maxQueryConnections) {
            for (auto it = queryNextAllowed.begin(); it != queryNextAllowed.end();) {
                if (it->second <= now)
                    it = queryNextAllowed.erase(it);
                else
                    ++it;
            }
            if (queryNextAllowed.size() >= maxQueryConnections) return false;
        }
        queryNextAllowed.emplace(network, now + queryCooldown);
    }
    if (pendingQueries.size() >= maxPendingQueries) return false;
    pendingQueries.push_back(PendingQuery{network, session, revision});
    return true;
}

std::uint32_t nextRevision() {
    auto value = revisionCounter.fetch_add(1, std::memory_order_relaxed) + 1;
    if (!value) value = revisionCounter.fetch_add(1, std::memory_order_relaxed) + 1;
    return value ? value : 1;
}

std::uint32_t msFromTicks(std::uint32_t ticks) {
    auto ms = static_cast<std::uint64_t>(ticks) * tickMs;
    return static_cast<std::uint32_t>(std::min<std::uint64_t>(ms, MaxPhaseMs));
}

BlockPos blockAt(Vec3 const& p) {
    return {static_cast<int>(std::floor(p.x)), static_cast<int>(std::floor(p.y)),
            static_cast<int>(std::floor(p.z))};
}

enum class Cell { Clear, GlassLike, Solid };
Cell classify(BlockSource const& region, BlockPos const& pos) {
    if (!region.hasChunksAt(pos, 0, false)) return Cell::Solid;
    auto const& block = region.getBlock(pos);
    if (block.isAir()) return Cell::Clear;
    auto material = block.getMaterial().mType;
    using SharedTypes::v1_26_20::MaterialType;
    if (material == MaterialType::Water || material == MaterialType::Lava || material == MaterialType::Fire ||
        material == MaterialType::Bubble || material == MaterialType::Portal)
        return Cell::Clear;
    auto const& name = block.getTypeName();
    bool glass = material == MaterialType::Glass || material == MaterialType::Ice ||
                 material == MaterialType::Grate || material == MaterialType::Leaves ||
                 name.find("glass") != std::string::npos || name.find("pane") != std::string::npos;
    if (glass) return Cell::GlassLike;
    if (!region.isSolidBlockingBlock(pos)) return Cell::Clear;
    return Cell::Solid;
}

Occlusion traceOcclusion(BlockSource const& region, Config const& cfg, Vec3 from, Vec3 to) {
    Occlusion result;
    if (!cfg.walls) return result;
    auto applyCell = [&](Cell cell) {
        if (cell == Cell::Solid) {
            result = {0.f, 0.f, 0.f};
            return false;
        }
        if (cell == Cell::GlassLike) {
            result.visual *= clamp01(cfg.glassVisual);
            result.hearing *= clamp01(cfg.glassHearing);
            result.concuss *= clamp01(cfg.glassConcuss);
        }
        return true;
    };
    auto start = blockAt(from), finish = blockAt(to);
    if (!applyCell(classify(region, start))) return result;
    int current[3]{start.x, start.y, start.z};
    int target[3]{finish.x, finish.y, finish.z};
    float p[3]{from.x, from.y, from.z};
    float delta[3]{to.x - from.x, to.y - from.y, to.z - from.z};
    int step[3]{};
    float tMax[3]{};
    float tDelta[3]{};
    constexpr float infinity = (std::numeric_limits<float>::max)();
    int cells = 0;
    for (int axis = 0; axis < 3; ++axis) {
        int difference = target[axis] - current[axis];
        cells += std::abs(difference);
        if (delta[axis] > .00001f) {
            step[axis] = 1;
            float next = static_cast<float>(current[axis] + 1);
            tMax[axis] = (next - p[axis]) / delta[axis];
            tDelta[axis] = 1.f / delta[axis];
        } else if (delta[axis] < -.00001f) {
            step[axis] = -1;
            float next = static_cast<float>(current[axis]);
            tMax[axis] = (next - p[axis]) / delta[axis];
            tDelta[axis] = -1.f / delta[axis];
        } else {
            tMax[axis] = infinity;
            tDelta[axis] = infinity;
        }
        if (tMax[axis] < 0.f && tMax[axis] > -1e-4f) tMax[axis] = 0.f;
    }
    if (cells == 0) return result;
    for (int iteration = 0; iteration < std::min(cells + 2, 512); ++iteration) {
        int axis = 0;
        if (tMax[1] < tMax[axis]) axis = 1;
        if (tMax[2] < tMax[axis]) axis = 2;
        if (!std::isfinite(tMax[axis]) || tMax[axis] > 1.f + 1e-5f) break;
        current[axis] += step[axis];
        tMax[axis] += tDelta[axis];
        BlockPos pos{current[0], current[1], current[2]};
        if (!applyCell(classify(region, pos))) return result;
    }
    return result;
}

bool sameTeam(Player& owner, Actor& target) {
    for (auto const& tag : owner.getTags()) {
        if (tag.starts_with("bt_team:") && target.hasTag(tag)) return true;
    }
    return false;
}

bool eligible(Level& level, Actor& target, ActorUniqueID ownerId, Rules const& r) {
    if (!target.isAlive() || target.isSpectator()) return false;
    if (target.isPlayer()) {
        bool own = target.getOrCreateUniqueID() == ownerId;
        if (!r.affects(Flash, own, target.isCreative(), false)) return false;
        if (!own && ownerId.rawID && !r[team]) {
            if (auto* owner = level.getPlayer(ownerId); owner && sameTeam(*owner, target)) return false;
        }
        return true;
    }
    return r[mobs] != 0.f && target.hasCategory(ActorCategory::Mob);
}

bool bossActor(Actor const& actor) {
    auto type = actor.getEntityTypeId();
    return type == ActorType::WitherBoss || type == ActorType::Dragon;
}

float targetScale(Level& level, Actor& target, ActorUniqueID ownerId, Options const& options) {
    if (!target.isPlayer()) return 1.f;
    float scale = clamp01(options.playerControlScale);
    if (ownerId.rawID && target.getOrCreateUniqueID() != ownerId) {
        if (auto* owner = level.getPlayer(ownerId); owner && sameTeam(*owner, target))
            scale *= clamp01(options.allyControlScale);
    }
    return scale;
}

void removeSlow(Actor& actor, Record& rec) {
    if (!rec.slowApplied) return;
    auto attr = actor.getMutableAttribute(SharedAttributes::MOVEMENT_SPEED());
    auto* instance = attr.mInstance->mPtr;
    if (instance) instance->removeModifier(SlowModifierId, *attr.mContext);
    rec.slowApplied = false;
    rec.slowAmount = 0.f;
}

void updateSlow(Actor& actor, Record& rec, float intensity) {
    float amount = clamp01(intensity) * clamp01(rec.maxSlowdown);
    if (amount <= MinSlowChange) {
        removeSlow(actor, rec);
        return;
    }
    if (rec.slowApplied && std::abs(amount - rec.slowAmount) <= MinSlowChange) return;
    auto attr = actor.getMutableAttribute(SharedAttributes::MOVEMENT_SPEED());
    auto* instance = attr.mInstance->mPtr;
    if (!instance) return;
    auto& context = *attr.mContext;
    if (rec.slowApplied) instance->removeModifier(SlowModifierId, context);
    auto modifier = std::make_shared<AttributeModifier>(SlowModifierId, SlowModifierName, -amount,
                                                        AttributeModifierOperation::OperationMultiplyBase,
                                                        AttributeOperands::OperandCurrent, false);
    instance->addModifier(std::move(modifier), context);
    rec.slowApplied = true;
    rec.slowAmount = amount;
}

void resetSlow(Actor& actor, Record& rec) {
    removeSlow(actor, rec);
    rec = Record{};
}

Actor* actorFor(Level& level, ActorUniqueID id) { return level.fetchEntity(id, false); }

void fillChannels(FlashSnapshot::Data& out, Sample const& sample) {
    for (unsigned i = 0; i < ChannelCount; ++i) {
        auto const& src = sample.channels[i];
        auto& dst = out.channels[i];
        if (src.intensity <= 0.f || (src.holdRemaining == 0 && src.recoverRemaining == 0)) continue;
        dst.intensity = clamp01(src.intensity);
        dst.holdMs = static_cast<std::uint16_t>(msFromTicks(src.holdRemaining));
        dst.recoverMs = static_cast<std::uint16_t>(msFromTicks(src.recoverRemaining));
    }
}

void deliverPacket(FlashSnapshot const& packet, Player& player) {
#ifdef BT_FLASH_UNIT_TEST
    test::captureSnapshot(packet, player);
#else
    packet.sendTo(player);
#endif
}

void sendSnapshot(Player& player, Record const& rec, Tick now) {
    if (!messagesReady.load(std::memory_order_relaxed)) return;
    auto session = panel::sessionOf(player);
    if (!session) return;
    FlashSnapshot packet;
    auto& data = packet.data;
    data.session = session;
    data.revision = rec.state.revision ? rec.state.revision : nextRevision();
    data.serverTick = now;
    data.dimension = rec.dimension;
    Sample sample = bt::flash::sample(rec.state, now);
    fillChannels(data, sample);
    bool any = false;
    for (auto const& c : data.channels)
        if (c.intensity > 0.f && (c.holdMs || c.recoverMs)) any = true;
    if (!any) {
        data.flags = ClearSnapshot;
        data.setTinnitus({}, 0.f);
    } else if (sample.channels[Hearing].intensity <= 0.f) {
        data.setTinnitus({}, 0.f);
    } else if (rec.customTinnitus) {
        std::string_view event(rec.tinnitusEvent.data());
        data.setTinnitus(event, rec.tinnitusGain);
    } else {
        data.tinnitusGain = std::clamp(rec.tinnitusGain, 0.f, 4.f);
    }
    if (!data.valid()) {
        if (auto mod = ll::mod::NativeMod::current())
            mod->getLogger().warn("BT flash snapshot rejected (session={}) because wire state was invalid",
                                  session);
        data = FlashSnapshot::Data{};
        data.session = session;
        data.revision = nextRevision();
        data.serverTick = now;
        data.dimension = rec.dimension;
        data.flags = ClearSnapshot;
    }
    deliverPacket(packet, player);
}

void sendClear(Player& player, int dimension, Tick now, std::uint32_t revision) {
    if (!messagesReady.load(std::memory_order_relaxed)) return;
    auto session = panel::sessionOf(player);
    if (!session) return;
    FlashSnapshot packet;
    packet.data.session = session;
    packet.data.revision = revision ? revision : nextRevision();
    packet.data.serverTick = now;
    packet.data.dimension = dimension;
    packet.data.flags = ClearSnapshot;
    deliverPacket(packet, player);
}

} // namespace

bool componentEnabled(detail::Part const& part, std::initializer_list<char const*> keys) {
    if (!part.enabled) return false;
    if (part.cfg && part.cfg->is_object() && !detail::flag(part.cfg, keys, true)) return false;
    return true;
}

Options normalize(effects::Payload const& payload) {
    // Rule-backed flash/tinnitus numbers come from the effective Rules table.
    // Raw effects JSON is only used for channel switches and non-rule tinnitus data.
    Options opt = optionsFromRules(payload.rules, payload.def.kind);
    auto const& effects = payload.def.effects;
    if (!effects.is_object() || effects.empty()) return opt;

    auto flashPart = detail::component(effects, "flash", false);
    auto tinnitusPart = detail::component(effects, "tinnitus", false);
    auto concussPart = effects.contains("concuss")
                           ? detail::component(effects, "concuss", payload.def.kind == Flash)
                           : detail::Part{payload.def.kind == Flash, true, nullptr};
    opt.visual = componentEnabled(flashPart, {"enabled", "visual"});
    opt.hearing = componentEnabled(tinnitusPart, {"enabled", "hearing"});
    opt.concuss = componentEnabled(concussPart, {"enabled"});

    if (opt.hearing && tinnitusPart.cfg) {
        auto const* cfg = tinnitusPart.cfg;
        if (cfg->is_string()) {
            detail::setCustomEvent(opt, cfg->get<std::string>());
        } else if (cfg->is_object()) {
            auto event = detail::text(cfg, {"event", "sound", "id", "name"});
            if (!event.empty()) detail::setCustomEvent(opt, event);
            if (detail::containsAny(cfg, {"gain", "volume"}))
                opt.tinnitusGain =
                    std::clamp(detail::number(cfg, {"gain", "volume"}, opt.tinnitusGain), 0.f, 4.f);
        }
    }
    if ((!opt.visual || opt.config.visualRadius <= 0.f) && (!opt.hearing || opt.config.hearingRadius <= 0.f) &&
        (!opt.concuss || opt.config.concussRadius <= 0.f))
        opt.visual = opt.hearing = opt.concuss = false;
    return opt;
}

namespace {
std::uint64_t actorScope(ActorUniqueID id) {
#ifdef BT_FLASH_UNIT_TEST
    (void)id;
    return 0;
#else
    return bt::scope::of(id.rawID);
#endif
}
std::uint64_t payloadScope(effects::Payload const& payload) {
#ifdef BT_FLASH_UNIT_TEST
    (void)payload;
    return 0;
#else
    // 0 is the valid default world. Never re-read the owner after the throw:
    // the frozen payload scope follows the item even if the owner changes rooms.
    return payload.scopeId;
#endif
}
bool scopeAlive(std::uint64_t scopeId) {
#ifdef BT_FLASH_UNIT_TEST
    (void)scopeId;
    return true;
#else
    return bt::scope::alive(scopeId);
#endif
}
bool sameScope(ActorUniqueID id, std::uint64_t scopeId) {
#ifdef BT_FLASH_UNIT_TEST
    (void)id;
    (void)scopeId;
    return true;
#else
    return bt::scope::of(id.rawID) == scopeId;
#endif
}
} // namespace

bool triggerWithScope(Level& level, Dimension& dim, Vec3 const& origin, ActorUniqueID owner, Rules const& rules,
                      Options const& options, Tick now, std::uint64_t scopeId) {
    if (level.isClientSide() || !rules[enabled] || !scopeAlive(scopeId)) return false;
    auto const& cfg = options.config;
    float radius = 0.f;
    if (options.visual && cfg.visualRadius > 0.f) radius = std::max(radius, cfg.visualRadius);
    if (options.hearing && cfg.hearingRadius > 0.f) radius = std::max(radius, cfg.hearingRadius);
    if (options.concuss && cfg.concussRadius > 0.f) radius = std::max(radius, cfg.concussRadius);
    if (!(radius > 0.f) || !std::isfinite(radius)) return false;
    radius = std::min(radius, 64.f);
    auto& region = dim.getBlockSourceFromMainChunkSource();
    auto span = Vec3{radius, radius, radius};
    std::set<ActorUniqueID> ids;
    for (auto* actor : region.getEntities(AABB{origin - span, origin + span}))
        if (actor && (actor->isPlayer() || actor->hasCategory(ActorCategory::Mob)))
            ids.insert(actor->getOrCreateUniqueID());
    level.forEachPlayer([&](Player& player) {
        if (player.getDimensionId() == dim.getDimensionId() &&
            (player.getFeetPos() - origin).length() <= radius + 2.f)
            ids.insert(player.getOrCreateUniqueID());
        return true;
    });

    int dimension = int(dim.getDimensionId());
    bool changedAny = false;
    std::lock_guard lock(stateLock);
    lastServerTick = now;
    for (auto id : ids) {
        if (!sameScope(id, scopeId)) continue;
#ifndef BT_FLASH_UNIT_TEST
        if (!scope::mayAffect(scopeId, owner.rawID, id.rawID)) continue;
#endif
        auto* actor = actorFor(level, id);
        if (!actor || int(actor->getDimensionId()) != dimension || !eligible(level, *actor, owner, rules))
            continue;
        Vec3 eye = actor->getEyePos();
        Vec3 view = actor->getViewVector(1.f);
        Occlusion occlusion = traceOcclusion(region, cfg, origin, eye);
        float smoke = 0.f;
#ifdef BT_FLASH_UNIT_TEST
        if (options.visual && occlusion.visual > 0.f) smoke = bt::smoke::thickness(dimension, origin, eye);
#else
        if (options.visual && occlusion.visual > 0.f)
            smoke = bt::smoke::thickness(dimension, origin, eye, scopeId);
#endif
        auto exposure = evaluate(cfg, Point{origin.x, origin.y, origin.z}, Point{eye.x, eye.y, eye.z},
                                 Point{view.x, view.y, view.z}, occlusion, smoke);
        if (!options.visual) exposure.strength[Visual] = 0.f;
        if (!options.hearing) exposure.strength[Hearing] = 0.f;
        if (!options.concuss) exposure.strength[Concuss] = 0.f;
        if (bossActor(*actor)) exposure.strength[Concuss] *= bossControlScale(rules);
        float scale = targetScale(level, *actor, owner, options);
        for (auto& value : exposure.strength)
            value = clamp01(value * scale);
        if (exposure.strength[Visual] <= 0.f && exposure.strength[Hearing] <= 0.f &&
            exposure.strength[Concuss] <= 0.f)
            continue;

        auto& rec = states[id];
        auto actorSession = actor->isPlayer() ? panel::sessionOf(static_cast<Player&>(*actor)) : 0;
        if (rec.player && rec.panelSession != actorSession) resetSlow(*actor, rec);
        if (rec.dimension != dimension && (rec.state.channels[0].peak > 0.f || rec.state.channels[1].peak > 0.f ||
                                           rec.state.channels[2].peak > 0.f))
            resetSlow(*actor, rec);
        rec.dimension = dimension;
        rec.player = actor->isPlayer();
        rec.panelSession = actorSession;
        auto before = bt::flash::sample(rec.state, now);
        if (bt::flash::apply(rec.state, exposure, cfg, now)) {
            // apply() merges peak and lifetime independently. A weaker extension
            // must not replace the rules (or slow amount) of the surviving peak.
            auto owns = [&](Channel channel, float hold, float recover) {
                auto strength = exposure.strength[channel];
                return strength > 0.f && strength >= before.channels[channel].intensity &&
                       (toTicks(hold * strength) || toTicks(recover * strength));
            };
            auto policy = perception::Policy::fromRules(rules);
            if (owns(Visual, cfg.visualHold, cfg.visualRecover)) rec.policies[Visual] = policy;
            if (owns(Concuss, cfg.concussHold, cfg.concussRecover)) {
                rec.policies[Concuss] = policy;
                rec.maxSlowdown = clamp01(cfg.maxSlowdown);
                rec.concussStart = now;
            }
            rec.rules = rules;
            rec.state.revision = nextRevision();
            if (owns(Hearing, cfg.hearingHold, cfg.hearingRecover)) {
                rec.policies[Hearing] = policy;
                rec.tinnitusGain = std::clamp(options.tinnitusGain, 0.f, 4.f);
                rec.customTinnitus = options.customTinnitus;
                rec.tinnitusEvent =
                    options.customTinnitus ? options.tinnitusEvent : std::array<char, tinnitusEventBytes>{};
                rec.tinnitusEvent.back() = '\0';
            }
            Sample sampleNow = bt::flash::sample(rec.state, now);
            updateSlow(*actor, rec, sampleNow.channels[Concuss].intensity);
            if (rec.player) sendSnapshot(static_cast<Player&>(*actor), rec, now);
            changedAny = true;
        }
    }
    return changedAny;
}

bool trigger(Level& level, Dimension& dim, Vec3 const& origin, ActorUniqueID owner, Rules const& rules,
             Options const& options, Tick now) {
    return triggerWithScope(level, dim, origin, owner, rules, options, now, actorScope(owner));
}

bool trigger(Level& level, Dimension& dim, effects::Payload const& payload, Vec3 const& origin,
             ActorUniqueID model, Tick now, int face) {
    (void)model;
    (void)face;
    Options options = normalize(payload);
    return triggerWithScope(level, dim, origin, payload.owner, payload.rules, options, now,
                            payloadScope(payload));
}

void tick(Level& level, Tick now) {
    std::vector<PendingQuery> queries;
    {
        std::lock_guard queryGuard(queryLock);
        auto limit = std::min(queryDrainPerTick, pendingQueries.size());
        queries.reserve(limit);
        for (std::size_t i = 0; i < limit; ++i) {
            queries.push_back(std::move(pendingQueries.front()));
            pendingQueries.pop_front();
        }
    }
    std::lock_guard lock(stateLock);
    lastServerTick = now;
    activeMobIds.clear();
    for (auto it = states.begin(); it != states.end();) {
        auto id = it->first;
        auto& rec = it->second;
        auto* actor = actorFor(level, id);
        bool invalid =
            !actor || !actor->isAlive() || actor->isSpectator() || int(actor->getDimensionId()) != rec.dimension;
        if (!invalid && rec.player) {
            auto session = panel::sessionOf(static_cast<Player&>(*actor));
            invalid = session != rec.panelSession;
        }
        if (invalid) {
            if (actor) removeSlow(*actor, rec);
            if (actor && actor->isPlayer())
                sendClear(static_cast<Player&>(*actor), int(actor->getDimensionId()), now, nextRevision());
            it = states.erase(it);
            continue;
        }
        if (!active(rec.state, now)) {
            removeSlow(*actor, rec);
            if (actor->isPlayer()) sendClear(static_cast<Player&>(*actor), rec.dimension, now, nextRevision());
            it = states.erase(it);
            continue;
        }
        if (!rec.player) activeMobIds.push_back(id);
        Sample current = bt::flash::sample(rec.state, now);
        updateSlow(*actor, rec, current.channels[Concuss].intensity);
        ++it;
    }
    for (auto const& query : queries) {
        if (!messagesReady.load(std::memory_order_relaxed) || !query.session) continue;
        Player* target = nullptr;
        level.forEachPlayer([&](Player& player) {
            if (player.getNetworkIdentifier() == query.network) {
                target = &player;
                return false;
            }
            return true;
        });
        if (!target || panel::sessionOf(*target) != query.session) continue;
        auto id = target->getOrCreateUniqueID();
        auto found = states.find(id);
        bool validState = found != states.end() && active(found->second.state, now) &&
                          (!found->second.player || found->second.panelSession == query.session) &&
                          found->second.dimension == int(target->getDimensionId());
        if (!validState) {
            if (found != states.end()) {
                removeSlow(*target, found->second);
                states.erase(found);
            }
            sendClear(*target, int(target->getDimensionId()), now, nextRevision());
            continue;
        }
        found->second.state.revision = nextRevision();
        sendSnapshot(*target, found->second, now);
    }
}

void clear() {
    std::unordered_map<ActorUniqueID, Record> old;
    Tick now = 0;
    {
        std::lock_guard lock(stateLock);
        old.swap(states);
        activeMobIds.clear();
        mobCursor = 0;
        now = lastServerTick;
    }
    {
        std::lock_guard queryGuard(queryLock);
        pendingQueries.clear();
        queryNextAllowed.clear();
    }
    if (auto level = ll::service::getLevel()) {
        for (auto& [id, rec] : old) {
            if (auto* actor = actorFor(*level, id)) {
                if (rec.slowApplied) removeSlow(*actor, rec);
                if (actor->isPlayer())
                    sendClear(static_cast<Player&>(*actor), int(actor->getDimensionId()), now, nextRevision());
            }
        }
    }
}

bool forget(ActorUniqueID id) {
    Record rec;
    Tick now = 0;
    {
        std::lock_guard lock(stateLock);
        auto it = states.find(id);
        if (it == states.end()) return false;
        rec = std::move(it->second);
        now = lastServerTick;
        states.erase(it);
    }
    if (auto level = ll::service::getLevel()) {
        if (auto* actor = actorFor(*level, id)) {
            if (rec.slowApplied) removeSlow(*actor, rec);
            if (actor->isPlayer())
                sendClear(static_cast<Player&>(*actor), int(actor->getDimensionId()), now, nextRevision());
        }
    }
    return true;
}

bool query(ActorUniqueID id, Status& out, Tick now) {
    std::lock_guard lock(stateLock);
    auto it = states.find(id);
    if (it == states.end() || !active(it->second.state, now)) return false;
    out.actor = id;
    out.dimension = it->second.dimension;
    out.revision = it->second.state.revision;
    out.sample = bt::flash::sample(it->second.state, now);
    out.rules = it->second.rules;
    out.policies = it->second.policies;
    out.concussAge = now >= it->second.concussStart ? now - it->second.concussStart : 0;
    return true;
}

std::size_t affectedMobs(std::span<ActorUniqueID> out) {
    std::lock_guard lock(stateLock);
    if (activeMobIds.empty()) return 0;
    std::size_t count = std::min(out.size(), activeMobIds.size());
    std::size_t written = 0;
    for (std::size_t i = 0; i < count; ++i) {
        auto id = activeMobIds[(mobCursor + i) % activeMobIds.size()];
        if (states.contains(id)) out[written++] = id;
    }
    mobCursor = (mobCursor + count) % activeMobIds.size();
    return written;
}

bool installMessages() {
    messagesReady.store(true, std::memory_order_relaxed);
    return true;
}

void uninstallMessages() {
    messagesReady.store(false, std::memory_order_relaxed);
    clear();
}

std::size_t size() {
    std::lock_guard lock(stateLock);
    return states.size();
}

} // namespace bt::flash

namespace bt::flash {
struct QueryHandler final
    : ll::network::PacketHandlerBase<QueryHandler, FlashQuery, ll::network::PacketSide::Server> {
    void handlePacket(NetworkIdentifier const& network, NetEventCallback&, ll::network::PacketSide,
                      FlashQuery const& packet) const {
        if (!packet.data.valid() || !messagesReady.load(std::memory_order_relaxed)) return;
        admitQuery(network, std::chrono::steady_clock::now(), packet.data.session, packet.data.revision);
    }
};
} // namespace bt::flash
