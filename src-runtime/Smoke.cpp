// SPDX-License-Identifier: GPL-3.0-only
#include "Smoke.h"
#include "Effects.h"
#include "Foley.h"
#include "Panel.h"
#include "config/Rules.h"
#include "protocol/Smoke.h"
#include "ll/api/event/EventBus.h"
#include "ll/api/event/world/BlockChangedEvent.h"
#include "ll/api/service/Bedrock.h"
#include "mc/network/NetEventCallback.h"
#include "mc/network/NetworkIdentifier.h"
#include "mc/world/actor/Actor.h"
#include "mc/world/actor/player/Player.h"
#include "mc/world/level/BlockPos.h"
#include "mc/world/level/BlockSource.h"
#include "mc/world/level/Level.h"
#include "mc/world/level/block/Block.h"
#include "mc/world/level/dimension/Dimension.h"
#include "mc/world/phys/AABB.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <deque>
#include <mutex>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace bt::smoke {
namespace {
using Json = nlohmann::json;
using audio::Cue;

struct RuntimeMeta {
    effects::Payload item{};
    int tint = 0;
    std::string particle;
    bool hiss = false, nozzle = false, cover = true, follow = false;
    ActorUniqueID carrier{};
    std::uint64_t start = 0;
    std::uint32_t duration = 0;
    float radius = 6, grow = 2, fade = 3, density = 100;
};

struct SeenPlayer {
    std::uint32_t session = 0;
    std::int32_t dimension = 0;
};

struct CarveKey {
    int dimension = 0;
    std::uint64_t source = 0, segment = 0;
    friend bool operator==(CarveKey const&, CarveKey const&) = default;
};
struct CarveHash {
    std::size_t operator()(CarveKey const& key) const noexcept {
        std::uint64_t h = static_cast<std::uint32_t>(key.dimension);
        h = h * 0x9e3779b185ebca87ull ^ key.source;
        h = h * 0xc2b2ae3d27d4eb4full ^ key.segment;
        return static_cast<std::size_t>(h ^ (h >> 29));
    }
};
struct PendingRequest {
    NetworkIdentifier network;
    RequestHeader header{};
};
struct ResyncBudget {
    std::uint64_t fullAfter = 0;
    std::unordered_map<std::uint32_t, std::uint64_t> volumeAfter;
};
struct State {
    std::mutex guard;
    World world;
    std::unordered_map<std::uint32_t, RuntimeMeta> meta;
    std::unordered_map<ActorUniqueID, Vec3> carriers;
    std::unordered_map<ActorUniqueID, SeenPlayer> seen;
    std::unordered_map<CarveKey, std::uint64_t, CarveHash> carveSeen;
    std::unordered_map<ActorUniqueID, ResyncBudget> resync;
    std::deque<PendingRequest> pendingRequests;
    ll::event::ListenerPtr blockListener;
    std::uint64_t clock = 0;
};

State& state() {
    static State value;
    return value;
}

Vec3f toVec(Vec3 const& v) noexcept { return {v.x, v.y, v.z}; }
Vec3 fromVec(Vec3f const& v) noexcept { return {v.x, v.y, v.z}; }

Json const* part(Json const* cfg, char const* key) {
    if (!cfg || !cfg->is_object()) return nullptr;
    auto it = cfg->find(key);
    if (it == cfg->end() || it->is_null() || (it->is_boolean() && !it->get<bool>())) return nullptr;
    return &*it;
}
bool component(Json const& effects, char const* key, bool fallback) {
    if (!effects.is_object() || effects.empty()) return fallback;
    auto it = effects.find(key);
    if (it == effects.end() || it->is_null() || (it->is_boolean() && !it->get<bool>())) return false;
    return true;
}
float number(Json const* cfg, std::initializer_list<char const*> keys, float fallback) {
    if (!cfg) return fallback;
    if (cfg->is_number()) return cfg->get<float>();
    if (!cfg->is_object()) return fallback;
    for (auto key : keys) {
        auto it = cfg->find(key);
        if (it != cfg->end() && it->is_number()) return it->get<float>();
    }
    return fallback;
}
bool flag(Json const* cfg, std::initializer_list<char const*> keys, bool fallback) {
    if (!cfg) return fallback;
    if (cfg->is_boolean()) return cfg->get<bool>();
    if (!cfg->is_object()) return fallback;
    for (auto key : keys) {
        auto it = cfg->find(key);
        if (it != cfg->end() && it->is_boolean()) return it->get<bool>();
    }
    return fallback;
}
std::string text(Json const* cfg, std::initializer_list<char const*> keys) {
    if (!cfg || !cfg->is_object()) return {};
    for (auto key : keys) {
        auto it = cfg->find(key);
        if (it != cfg->end() && it->is_string()) return it->get<std::string>();
    }
    return {};
}
Json smokePart(effects::Payload const& item) {
    if (!item.def.effects.is_object()) return {};
    auto it = item.def.effects.find("smoke");
    if (it == item.def.effects.end() || it->is_null() || (it->is_boolean() && !it->get<bool>())) return {};
    return *it;
}

Config configFor(effects::Payload const& item, std::uint32_t requestedDuration) {
    auto const& r = item.rules;
    Json cfgValue = smokePart(item);
    Json const* settings = cfgValue.is_object() ? &cfgValue : nullptr;
    Config c;
    c.cellSize = std::clamp(number(settings, {"voxelSize", "smokeVoxelSize"}, r[rule::smokeVoxelSize]), .25f, 1.f);
    c.radius = std::clamp(number(settings, {"radius"}, r[rule::smokeRadius]), .5f, 16.f);
    c.height = std::clamp(number(settings, {"height", "smokeHeight"}, r[rule::smokeHeight]), .5f, 16.f);
    c.maxCells = static_cast<std::uint16_t>(std::clamp(
        int(std::lround(number(settings, {"maxVoxels", "voxels", "smokeVoxels"}, r[rule::smokeVoxels]))), 256,
        int(DefaultMaxCells)));
    c.maxVolumes = static_cast<std::uint16_t>(std::clamp(
        int(std::lround(number(settings, {"maxActive", "smokeActive"}, r[rule::smokeActive]))), 1,
        int(MaxActiveVolumes)));
    std::uint32_t duration = requestedDuration
                                 ? requestedDuration
                                 : std::uint32_t(std::max(1.f, number(settings, {"duration", "life"}, r[rule::smokeLife]) * 20.f));
    c.durationTicks = static_cast<std::uint16_t>(std::clamp<std::uint32_t>(duration, 1, 1200));
    c.spreadTicks = static_cast<std::uint16_t>(std::clamp(
        int(std::lround(number(settings, {"grow"}, r[rule::grow]) * 20.f)), 0, int(c.durationTicks)));
    c.fadeTicks = static_cast<std::uint16_t>(std::clamp(
        int(std::lround(number(settings, {"fade"}, r[rule::fade]) * 20.f)), 0, int(c.durationTicks)));
    c.densityScale = std::clamp(number(settings, {"density"}, r[rule::density]) * .01f, .01f, 1.f);
    c.carveHoldTicks = static_cast<std::uint16_t>(std::clamp(int(std::lround(r[rule::smokeCarveHold] * 20.f)), 0, 1200));
    c.carveRegrowTicks = static_cast<std::uint16_t>(std::clamp(int(std::lround(r[rule::smokeCarveRefill] * 20.f)), 0, 1200));
    return c;
}

bool sealed(BlockSource& region, Voxel voxel, float cellSize) {
    Vec3f mid = cellCenter(voxel, cellSize);
    BlockPos block{int(std::floor(mid.x)), int(std::floor(mid.y)), int(std::floor(mid.z))};
    if (block.y < region.getMinHeight() || block.y >= region.getMaxHeight() || !region.hasChunksAt(block, 1, false))
        return true;
    auto const& tile = region.getBlock(block);
    if (tile.isAir()) return false;
    std::string_view name = tile.getTypeName();
    for (auto s : {"water", "lava", "fire", "grass", "flower", "sapling", "fern", "vine", "torch", "rail",
                   "redstone_wire", "button", "pressure_plate", "crop", "wheat", "petal", "carpet", "ladder"})
        if (name.find(s) != std::string_view::npos) return false;
    if (region.isSolidBlockingBlock(block)) return true;
    std::vector<AABB> shapes;
    Vec3 base{float(block.x), float(block.y), float(block.z)};
    region.fetchAABBs(shapes, AABB{base + Vec3{.001f, .001f, .001f}, base + Vec3{.999f, .999f, .999f}}, false);
    return !shapes.empty();
}

void fillSnapshotHeader(SnapshotHeader& h, Volume const& v, std::uint32_t session, std::uint16_t index,
                        std::uint16_t count, std::uint16_t cellCount, std::uint16_t total) {
    h.sourceEntity = v.sourceEntity;
    h.session = session;
    h.volumeId = v.id;
    h.revision = v.revision;
    h.dimension = v.dimension;
    h.age = v.age;
    h.durationTicks = v.config.durationTicks;
    h.spreadTicks = v.config.spreadTicks;
    h.fadeTicks = v.config.fadeTicks;
    h.maxCells = v.config.maxCells;
    h.chunkIndex = index;
    h.chunkCount = count;
    h.cellCount = cellCount;
    h.totalCells = total;
    h.sourceX = v.source.x;
    h.sourceY = v.source.y;
    h.sourceZ = v.source.z;
    h.cellSize = v.config.cellSize;
    h.radius = v.config.radius;
    h.height = v.config.height;
    h.mode = static_cast<std::uint8_t>(v.mode);
    h.flags = static_cast<std::uint8_t>((v.mode == Mode::Follow ? FollowSource : 0) |
                                        ((v.tint & 3u) << TintShift) | (v.hideNames ? PvpHideName : 0));
    h.occlusionMilli = v.occlusionMilli;
}

bool sendSnapshot(Player& player, std::uint32_t session, Volume const& volume) {
    if (!volume.active() || volume.cells.empty()) return false;
    auto const total = static_cast<std::uint16_t>(volume.cells.size());
    auto const chunks = static_cast<std::uint16_t>((total + SnapshotChunkCells - 1) / SnapshotChunkCells);
    for (std::uint16_t i = 0; i < chunks; ++i) {
        std::uint16_t const begin = std::uint16_t(i * SnapshotChunkCells);
        std::uint16_t const size = std::min<std::uint16_t>(SnapshotChunkCells, std::uint16_t(total - begin));
        SmokeSnapshot packet;
        fillSnapshotHeader(packet.header, volume, session, i, chunks, size, total);
        std::copy_n(volume.cells.begin() + begin, size, packet.cells.begin());
        if (packet.valid()) packet.sendTo(player);
    }
    return true;
}

void sendRemoveAll(Player& player, std::uint32_t session, std::int32_t dimension, std::uint32_t revision) {
    SmokeRemove packet;
    packet.header.session = session;
    packet.header.volumeId = 0;
    packet.header.revision = std::max(1u, revision);
    packet.header.dimension = dimension;
    packet.header.reason = Resync;
    if (packet.valid()) packet.sendTo(player);
}

void sendVolumeRemoval(Player& player, std::uint32_t session, std::uint32_t id, std::uint32_t revision,
                       std::int32_t dimension, std::uint32_t reason) {
    SmokeRemove packet;
    packet.header.session = session;
    packet.header.volumeId = id;
    packet.header.revision = std::max(1u, revision);
    packet.header.dimension = dimension;
    packet.header.reason = reason;
    if (packet.valid()) packet.sendTo(player);
}

void sendAllSnapshots(Level& level, World const& world, Player& player, std::uint32_t session, bool clearAll,
                      std::uint32_t knownRevision) {
    int const dim = int(player.getDimensionId());
    if (clearAll) sendRemoveAll(player, session, dim, knownRevision);
    for (auto const& volume : world.volumes())
        if (volume.dimension == dim && volume.active()) sendSnapshot(player, session, volume);
}

void broadcastChanges(Level& level, State& s, std::vector<Change> const& changes) {
    if (changes.empty()) return;
    for (auto const& change : changes) {
        Volume const* volume = change.removedVolume ? nullptr : s.world.find(change.volumeId);
        level.forEachPlayer([&](Player& player) {
            if (int(player.getDimensionId()) != change.dimension) return true;
            auto session = panel::sessionOf(player);
            if (!session) return true;
            if (change.removedVolume) {
                sendVolumeRemoval(player, session, change.volumeId, change.revision, change.dimension, Expired);
                return true;
            }
            if (!volume) return true;
            if (change.patches.size() > DeltaPatchCells) {
                sendSnapshot(player, session, *volume);
                return true;
            }
            SmokeDelta packet;
            auto& h = packet.header;
            h.sourceEntity = change.sourceEntity;
            h.session = session;
            h.volumeId = change.volumeId;
            h.revision = change.revision;
            h.dimension = change.dimension;
            h.age = change.age;
            h.sourceX = change.source.x;
            h.sourceY = change.source.y;
            h.sourceZ = change.source.z;
            h.cellCount = static_cast<std::uint16_t>(change.patches.size());
            h.op = static_cast<std::uint8_t>(change.sourceChanged ? DeltaOp::Source : DeltaOp::Terrain);
            h.sourceChanged = change.sourceChanged ? 1 : 0;
            h.maxCells = volume->config.maxCells;
            std::copy(change.patches.begin(), change.patches.end(), packet.cells.begin());
            if (packet.valid()) packet.sendTo(player);
            return true;
        });
    }
}
void onBlockChanged(ll::event::world::BlockChangedEvent& event) {
    auto& region = event.blockSource();
    auto const pos = event.pos();
    int const dimension = int(region.getDimensionId());
    std::lock_guard lock(state().guard);
    std::vector<std::uint32_t> ids;
    for (auto const& volume : state().world.volumes())
        if (volume.dimension == dimension && volume.active()) ids.push_back(volume.id);
    for (auto id : ids) {
        auto* volume = state().world.find(id);
        if (!volume) continue;
        float const cell = volume->config.cellSize;
        int const x0 = toCell(float(pos.x), cell);
        int const x1 = toCell(float(pos.x) + 1.f - 1.e-4f, cell);
        int const y0 = toCell(float(pos.y), cell);
        int const y1 = toCell(float(pos.y) + 1.f - 1.e-4f, cell);
        int const z0 = toCell(float(pos.z), cell);
        int const z1 = toCell(float(pos.z) + 1.f - 1.e-4f, cell);
        std::vector<Voxel> changed;
        for (int x = x0; x <= x1; ++x)
            for (int y = y0; y <= y1; ++y)
                for (int z = z0; z <= z1; ++z) changed.push_back({x, y, z});
        state().world.updateTerrainVolume(id, changed, [&](Voxel v) { return sealed(region, v, cell); });
    }
}

void ensureListener() {
    std::lock_guard lock(state().guard);
    if (state().blockListener) return;
    state().blockListener = ll::event::EventBus::getInstance()
                                .emplaceListener<ll::event::world::BlockChangedEvent>(onBlockChanged);
}
} // namespace
void bind(Level&, Dimension&) { ensureListener(); }

void trigger(Level& level, Dimension& dim, Vec3 const& pos, effects::Payload const& item, std::uint32_t durationTicks,
             ActorUniqueID model) {
    if (!std::isfinite(pos.x) || !std::isfinite(pos.y) || !std::isfinite(pos.z)) return;
    ensureListener();
    auto& region = dim.getBlockSourceFromMainChunkSource();
    Config cfg = configFor(item, durationTicks);
    if (!cfg.valid()) return;
    Json cfgValue = smokePart(item);
    Json const* settings = cfgValue.is_object() ? &cfgValue : nullptr;
    auto const& r = item.rules;
    bool const follow = model.rawID && r[rule::smokeFollow] > .5f && level.fetchEntity(model, false);
    Mode const mode = follow ? Mode::Follow : Mode::Fixed;

    RuntimeMeta meta;
    meta.item = item;
    meta.tint = std::clamp(int(std::lround(number(settings, {"tint"}, r[rule::tint]))), 0, 3);
    meta.particle = text(settings, {"particle"});
    if (!item.def.smokeParticle.empty()) meta.particle = item.def.smokeParticle;
    meta.hiss = component(item.def.effects, "sound", true);
    meta.nozzle = follow && r[rule::smokeEmitter] > .5f && component(item.def.effects, "particle", true);
    meta.cover = flag(settings, {"cover", "aiCover", "ai_cover"}, r[rule::aiCover] > .5f);
    meta.follow = follow;
    meta.carrier = follow ? model : ActorUniqueID{};
    meta.duration = cfg.durationTicks;
    meta.radius = cfg.radius;
    meta.grow = std::clamp(r[rule::grow], 0.f, float(cfg.durationTicks) / 20.f);
    meta.fade = std::clamp(r[rule::fade], 0.f, float(cfg.durationTicks) / 20.f);
    meta.density = std::clamp(number(settings, {"density"}, r[rule::density]), 1.f, 100.f);

    std::lock_guard lock(state().guard);
    Vec3f source = toVec(pos);
    auto id = state().world.create(int(dim.getDimensionId()), source, mode, cfg,
                                   [&](Voxel v) { return sealed(region, v, cfg.cellSize); },
                                   model.rawID);
    if (!id) return;
    if (auto* volume = state().world.find(id)) {
        volume->tint = static_cast<std::uint8_t>(meta.tint);
        volume->occlusionMilli = static_cast<std::uint16_t>(
            std::clamp<int>(int(std::lround(r[rule::perceptionThickness] * 1000.f)), 250, 8000));
        volume->hideNames = r[rule::pvpHideName] > .5f;
    }
    meta.start = state().clock;
    state().meta.insert_or_assign(id, std::move(meta));
    Volume const* created = state().world.find(id);
    if (!created) return;
    level.forEachPlayer([&](Player& player) {
        if (int(player.getDimensionId()) != created->dimension) return true;
        auto session = panel::sessionOf(player);
        if (session) sendSnapshot(player, session, *created);
        return true;
    });
}

void moveCarrier(ActorUniqueID model, Vec3 const& pos) {
    if (!model.rawID || !std::isfinite(pos.x) || !std::isfinite(pos.y) || !std::isfinite(pos.z)) return;
    std::lock_guard lock(state().guard);
    state().carriers.insert_or_assign(model, pos);
}

void disperse(Level& level, Dimension& dim, Vec3 const& origin, effects::Payload const& item) {
    auto const& r = item.rules;
    float const radius = std::clamp(r[rule::dispelRadius], 0.f, 12.f);
    float const strength = std::clamp(r[rule::dispelStrength], 0.f, 100.f);
    if (radius <= 0 || strength <= 0 || !std::isfinite(origin.x) || !std::isfinite(origin.y) ||
        !std::isfinite(origin.z))
        return;
    ensureListener();
    std::uint16_t const hold = static_cast<std::uint16_t>(std::clamp(int(std::lround(r[rule::dispelHold] * 20.f)), 0, 1200));
    std::uint16_t const regrow =
        static_cast<std::uint16_t>(std::clamp(int(std::lround(r[rule::dispelRefill] * 20.f)), 0, 1200));
    std::uint8_t const residual =
        static_cast<std::uint8_t>(255 - std::clamp(int(std::lround(strength * 2.55f)), 0, 255));
    std::lock_guard lock(state().guard);
    state().world.carveSphere(int(dim.getDimensionId()), 0, 0, toVec(origin), radius, hold, regrow, residual);
}
void tick(Level& level, std::uint64_t now) {
    struct ParticleTask {
        int dimension = 0;
        std::string id;
        Vec3 pos{};
    };
    struct SoundTask {
        int dimension = 0;
        Vec3 pos{};
        float gain = 0;
        std::string event;
    };
    std::vector<ParticleTask> particles;
    std::vector<SoundTask> sounds;
    Rules const global = panel::current();
    std::unique_lock<std::mutex> lock(state().guard);
    auto& s = state();
    s.clock = now;

    // Apply carrier positions before aging the cloud.
    for (auto const& [actor, pos] : s.carriers) {
        for (auto& [id, meta] : s.meta) {
            if (!meta.follow || !(meta.carrier == actor)) continue;
            auto* volume = s.world.find(id);
            if (!volume) continue;
            auto dim = level.getDimension(DimensionType(volume->dimension)).lock();
            if (!dim) continue;
            auto& region = dim->getBlockSourceFromMainChunkSource();
            float const cell = volume->config.cellSize;
            s.world.moveSource(id, toVec(pos),
                               [&](Voxel v) { return sealed(region, v, cell); }, actor.rawID);
        }
    }
    s.carriers.clear();
    for (auto& [id, meta] : s.meta) {
        if (!meta.follow || !meta.carrier.rawID) continue;
        if (level.fetchEntity(meta.carrier, false)) continue;
        meta.follow = false;
        meta.nozzle = false;
        meta.carrier = {};
    }

    // Walking through smoke opens a temporary low-density channel.
    if ((now & 3u) == 0) {
        float const walkRadius = std::clamp(global[rule::smokeWalkRadius], .25f, 2.f);
        float const walkStrength = std::clamp(global[rule::smokeWalkStrength], 0.f, 100.f);
        std::uint16_t const refill = static_cast<std::uint16_t>(
            std::clamp<int>(int(std::lround(global[rule::smokeWalkRefill] * 20.f)), 0, 1200));
        std::uint8_t const residual =
            static_cast<std::uint8_t>(255 - std::clamp<int>(int(std::lround(walkStrength * 2.55f)), 0, 255));
        level.forEachPlayer([&](Player& player) {
            int const dim = int(player.getDimensionId());
            if (!s.world.active(dim)) return true;
            Vec3f const eye = toVec(player.getEyePos());
            bool inside = false;
            for (auto const& volume : s.world.volumes()) {
                if (volume.dimension != dim || !volume.active()) continue;
                auto it = s.meta.find(volume.id);
                if (it != s.meta.end() && !it->second.cover) continue;
                if (densityAt(volume, eye) > 0) {
                    inside = true;
                    break;
                }
            }
            if (!inside) return true;
            Vec3 const feet = player.getFeetPos();
            Vec3 const top = player.getEyePos();
            Vec3f const lo{float(feet.x) - walkRadius, float(feet.y) - .05f, float(feet.z) - walkRadius};
            Vec3f const hi{float(feet.x) + walkRadius, float(top.y) + .35f, float(feet.z) + walkRadius};
            s.world.carveBox(dim, 0, 0, lo, hi, 1, refill, residual);
            return true;
        });
    }

    s.world.step(1);
    std::erase_if(s.meta, [&](auto const& entry) { return !s.world.find(entry.first); });

    // A new session or dimension switch receives a complete authoritative snapshot.
    std::unordered_map<ActorUniqueID, SeenPlayer> current;
    level.forEachPlayer([&](Player& player) {
        auto session = panel::sessionOf(player);
        if (!session) return true;
        auto actor = player.getOrCreateUniqueID();
        SeenPlayer next{session, int(player.getDimensionId())};
        auto it = s.seen.find(actor);
        if (it == s.seen.end() || it->second.session != next.session || it->second.dimension != next.dimension)
            sendAllSnapshots(level, s.world, player, session, false, 0);
        current.insert_or_assign(actor, next);
        return true;
    });
    s.seen.swap(current);

    auto changes = s.world.takeChanges();
    broadcastChanges(level, s, changes);

    for (auto const& [id, meta] : s.meta) {
        auto const* volume = s.world.find(id);
        if (!volume || !volume->active()) continue;
        if (now < meta.start) continue;
        std::uint64_t const age = now - meta.start;
        if (age > meta.duration) continue;
        std::uint64_t const remainingTicks = meta.duration - age;
        Vec3 center = fromVec(volume->source);
        if (meta.hiss && age >= 10 && (age - 10) % 29 == 0 && remainingTicks > 4)
            sounds.push_back({volume->dimension, center, .5f * std::min(1.f, float(remainingTicks) / 32.f),
                              foley::event(meta.item.def, Cue::Hiss)});
        if (meta.follow && meta.nozzle && age % 3 == 0 && remainingTicks > 4) {
            static constexpr std::array jets{"bedrock_throw:vent_white", "bedrock_throw:vent_red",
                                             "bedrock_throw:vent_green", "bedrock_throw:vent_purple"};
            if (meta.particle.empty() || age % 6 == 0)
                particles.push_back({volume->dimension,
                                     meta.particle.empty() ? jets[std::clamp(meta.tint, 0, 3)] : meta.particle,
                                     center + Vec3{0, .24f, 0}});
        }
        if (!meta.particle.empty() && age % 6 == 0 && remainingTicks > 1) {
            float const elapsed = float(age) / 20.f;
            float const remaining = float(remainingTicks) / 20.f;
            float const scale = std::min({1.f, meta.grow > 0 ? elapsed / meta.grow : 1.f,
                                          meta.fade > 0 ? remaining / meta.fade : 1.f});
            float const rad = scale * meta.radius;
            int const count = std::clamp(int(rad * meta.density / 35.f), 2, 28);
            for (int i = 0; i < count; ++i) {
                float const angle = 2.39996f * i + float(age) * .08f;
                float const dist = rad * std::sqrt(float(i) / count);
                particles.push_back({volume->dimension, meta.particle,
                                     center + Vec3{dist * std::cos(angle), .1f + rad * .25f * float(i % 4),
                                                   dist * std::sin(angle)}});
            }
        }
    }

    lock.unlock();
    // Particle dispatch happens after the lock so engine callbacks cannot reenter state.
    for (auto const& task : particles) {
        auto dim = level.getDimension(DimensionType(task.dimension)).lock();
        if (dim) level.spawnParticleEffect(task.id, task.pos, dim.get());
    }
    for (auto const& task : sounds) {
        if (!task.event.empty()) foley::emit(level, task.dimension, task.pos, Cue::Hiss, task.gain, 1, task.event);
    }
}

void clear() {
    ll::event::ListenerPtr listener;
    {
        std::lock_guard lock(state().guard);
        listener = std::move(state().blockListener);
        state().world.clear();
        state().meta.clear();
        state().carriers.clear();
        state().seen.clear();
        state().clock = 0;
    }
    if (listener) ll::event::EventBus::getInstance().removeListener(listener);
}

std::size_t size() {
    std::lock_guard lock(state().guard);
    return static_cast<std::size_t>(std::count_if(state().meta.begin(), state().meta.end(), [&](auto const& entry) {
        return !entry.second.follow && state().world.find(entry.first);
    }));
}
float thickness(int dim, Vec3 const& from, Vec3 const& to) {
    std::lock_guard lock(state().guard);
    std::vector<Volume const*> list;
    list.reserve(state().world.volumes().size());
    for (auto const& volume : state().world.volumes()) {
        if (volume.dimension != dim || !volume.active()) continue;
        auto it = state().meta.find(volume.id);
        if (it != state().meta.end() && !it->second.cover) continue;
        list.push_back(&volume);
    }
    return bt::smoke::thickness(list, toVec(from), toVec(to));
}

bool active(int dim) {
    std::lock_guard lock(state().guard);
    for (auto const& volume : state().world.volumes()) {
        if (volume.dimension != dim || !volume.active()) continue;
        auto it = state().meta.find(volume.id);
        if (it == state().meta.end() || it->second.cover) return true;
    }
    return false;
}

void carve(int dim, Vec3 const& from, Vec3 const& to, std::uint64_t source, std::uint64_t segment) {
    std::lock_guard lock(state().guard);
    state().world.carveRay(dim, source, segment, toVec(from), toVec(to), .5f, 12, 8);
}

bool occludes(int dim, Vec3 const& from, Vec3 const& to, float minThickness) {
    std::lock_guard lock(state().guard);
    std::vector<Volume const*> list;
    list.reserve(state().world.volumes().size());
    for (auto const& volume : state().world.volumes()) {
        if (volume.dimension != dim || !volume.active()) continue;
        auto it = state().meta.find(volume.id);
        if (it != state().meta.end() && !it->second.cover) continue;
        list.push_back(&volume);
    }
    return bt::smoke::occluded(list, toVec(from), toVec(to), minThickness);
}

struct SmokeRequestHandler final
    : ll::network::PacketHandlerBase<SmokeRequestHandler, SmokeRequest, ll::network::PacketSide::Server> {
    void handlePacket(NetworkIdentifier const& network, NetEventCallback&, ll::network::PacketSide,
                      SmokeRequest const& packet) const {
        if (!packet.valid()) return;
        auto level = ll::service::getLevel();
        if (!level) return;
        Player* target = nullptr;
        level->forEachPlayer([&](Player& player) {
            if (player.getNetworkIdentifier() == network) target = &player;
            return !target;
        });
        if (!target || panel::sessionOf(*target) != packet.header.session ||
            int(target->getDimensionId()) != packet.header.dimension)
            return;
        std::lock_guard lock(state().guard);
        auto& s = state();
        int const dim = packet.header.dimension;
        if (!packet.header.volumeId) {
            sendRemoveAll(*target, packet.header.session, dim, packet.header.knownRevision);
            for (auto const& volume : s.world.volumes())
                if (volume.dimension == dim && volume.active()) sendSnapshot(*target, packet.header.session, volume);
            return;
        }
        auto const* volume = s.world.find(packet.header.volumeId);
        if (volume && volume->dimension == dim && volume->active()) {
            sendSnapshot(*target, packet.header.session, *volume);
        } else {
            sendVolumeRemoval(*target, packet.header.session, packet.header.volumeId,
                              packet.header.knownRevision + 1, dim, Resync);
        }
    }
};
} // namespace bt::smoke