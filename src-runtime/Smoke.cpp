// SPDX-License-Identifier: GPL-3.0-only
#include "Smoke.h"
#include "SmokeConfig.h"
#include "SmokeWake.h"
#include "Effects.h"
#include "Foley.h"
#include "Panel.h"
#include "config/Rules.h"
#include "protocol/Smoke.h"
#include "ll/api/event/EventBus.h"
#include "ll/api/event/world/BlockChangedEvent.h"
#include "ll/api/mod/NativeMod.h"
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
#include <atomic>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdlib>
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
struct RuntimeStats {
    std::uint64_t wakePlayers = 0, wakeMobs = 0, wakeCells = 0, wakeMaxDrop = 0, wakeBudgetHits = 0;
    std::uint64_t carveCalls = 0, carveCells = 0, disperseCells = 0, recoveredCells = 0;
    std::uint64_t deltaPackets = 0, deltaCells = 0, deltaBytes = 0;
    std::uint64_t snapshotPackets = 0, snapshotCells = 0, snapshotBytes = 0;
    std::uint64_t removePackets = 0;
    bool empty() const noexcept {
        return !wakePlayers && !wakeMobs && !wakeCells && !wakeMaxDrop && !wakeBudgetHits && !carveCalls &&
               !carveCells && !disperseCells && !recoveredCells && !deltaPackets && !deltaCells && !deltaBytes &&
               !snapshotPackets && !snapshotCells && !snapshotBytes && !removePackets;
    }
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
    WakeBudget wakeBudget;
    RuntimeStats stats;
    std::atomic_bool anyActiveFlag{false};
};
void refreshActiveLocked(State& s) noexcept {
    s.anyActiveFlag.store(s.world.anyActive(), std::memory_order_release);
}
struct PlayerView {
    Player* player = nullptr;
    NetworkIdentifier network;
    ActorUniqueID actor;
    std::uint32_t session = 0;
    int dimension = 0;
};
struct Outgoing {
    struct Snapshot {
        Player* player = nullptr;
        SmokeSnapshot packet;
    };
    struct Delta {
        Player* player = nullptr;
        SmokeDelta packet;
    };
    struct Remove {
        Player* player = nullptr;
        SmokeRemove packet;
    };
    std::vector<Snapshot> snapshots;
    std::vector<Delta> deltas;
    std::vector<Remove> removes;
    void flush() {
        for (auto& task : removes)
            if (task.player && task.packet.valid()) task.packet.sendTo(*task.player);
        for (auto& task : deltas)
            if (task.player && task.packet.valid()) task.packet.sendTo(*task.player);
        for (auto& task : snapshots)
            if (task.player && task.packet.valid()) task.packet.sendTo(*task.player);
    }
};

State& state() {
    static State value;
    return value;
}

bool debugStatsEnabled() {
    static bool const enabled = [] {
        char const* value = std::getenv("BT_SMOKE_DEBUG");
        return value && *value && std::string_view(value) != "0";
    }();
    return enabled;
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
std::uint32_t particleHash(Voxel v, std::uint32_t volume, std::uint64_t phase) noexcept {
    std::uint32_t h = static_cast<std::uint32_t>(v.x) * 0x9e3779b1u;
    h ^= static_cast<std::uint32_t>(v.y) * 0x85ebca6bu;
    h ^= static_cast<std::uint32_t>(v.z) * 0xc2b2ae35u;
    h ^= volume * 0x27d4eb2du;
    h ^= static_cast<std::uint32_t>(phase) * 0x165667b1u;
    h ^= h >> 16;
    h *= 0x7feb352du;
    h ^= h >> 15;
    h *= 0x846ca68bu;
    return h ^ (h >> 16);
}

Json smokePart(effects::Payload const& item) {
    if (!item.def.effects.is_object()) return {};
    auto it = item.def.effects.find("smoke");
    if (it == item.def.effects.end() || it->is_null() || (it->is_boolean() && !it->get<bool>())) return {};
    return *it;
}

Config configFor(effects::Payload const& item, std::uint32_t requestedDuration) {
    return configFromRules(item.rules, requestedDuration);
}

bool sealed(BlockSource& region, Voxel voxel, float cellSize) {
    Vec3f mid = cellCenter(voxel, cellSize);
    BlockPos block{int(std::floor(mid.x)), int(std::floor(mid.y)), int(std::floor(mid.z))};
    if (block.y < region.getMinHeight() || block.y >= region.getMaxHeight() || !region.hasChunksAt(block, 1, false))
        return true;
    auto const& tile = region.getBlock(block);
    if (tile.isAir()) return false;
    // Query the actual collision shapes inside this smoke voxel. Name substrings
    // are unsafe here: grass_block and flowering_azalea_leaves are solid terrain,
    // while real grass/flowers have no collision shape. Stairs and slabs expose
    // their partial AABBs, so a smoke cell intersects only the solid half.
    float const half = cellSize * .5f - std::min(.01f, cellSize * .05f);
    Vec3 const lo{mid.x - half, mid.y - half, mid.z - half};
    Vec3 const hi{mid.x + half, mid.y + half, mid.z + half};
    std::vector<AABB> shapes;
    shapes.reserve(4);
    region.fetchAABBs(shapes, AABB{lo, hi}, false);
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
                                        ((v.tint & 3u) << TintShift) | (v.hideNames ? PvpHideName : 0) |
                                        (v.customParticle ? CustomParticle : 0));
    h.occlusionMilli = v.occlusionMilli;
}

std::vector<PlayerView> collectPlayers(Level& level) {
    std::vector<PlayerView> out;
    level.forEachPlayer([&](Player& player) {
        out.push_back({&player, player.getNetworkIdentifier(), player.getOrCreateUniqueID(),
                       panel::sessionOf(player), int(player.getDimensionId())});
        return true;
    });
    return out;
}

void queueSnapshot(Outgoing& out, Player& player, std::uint32_t session, Volume const& volume) {
    if (!volume.active() || volume.cells.empty()) return;
    auto const total = static_cast<std::uint16_t>(volume.cells.size());
    auto const chunks = static_cast<std::uint16_t>((total + SnapshotChunkCells - 1) / SnapshotChunkCells);
    for (std::uint16_t i = 0; i < chunks; ++i) {
        std::uint16_t const begin = std::uint16_t(i * SnapshotChunkCells);
        std::uint16_t const size = std::min<std::uint16_t>(SnapshotChunkCells, std::uint16_t(total - begin));
        SmokeSnapshot packet;
        fillSnapshotHeader(packet.header, volume, session, i, chunks, size, total);
        std::copy_n(volume.cells.begin() + begin, size, packet.cells.begin());
        if (packet.valid()) {
            out.snapshots.push_back({&player, std::move(packet)});
            auto& stats = state().stats;
            ++stats.snapshotPackets;
            stats.snapshotCells += size;
            stats.snapshotBytes += sizeof(SnapshotHeader) + std::size_t(size) * sizeof(WireCell);
        }
    }
}

void queueRemoveAll(Outgoing& out, Player& player, std::uint32_t session, std::int32_t dimension,
                    std::uint32_t revision) {
    SmokeRemove packet;
    packet.header.session = session;
    packet.header.volumeId = 0;
    packet.header.revision = std::max(1u, revision);
    packet.header.dimension = dimension;
    packet.header.reason = Resync;
    if (packet.valid()) {
        out.removes.push_back({&player, std::move(packet)});
        ++state().stats.removePackets;
    }
}

void queueVolumeRemoval(Outgoing& out, Player& player, std::uint32_t session, std::uint32_t id,
                        std::uint32_t revision, std::int32_t dimension, std::uint32_t reason) {
    SmokeRemove packet;
    packet.header.session = session;
    packet.header.volumeId = id;
    packet.header.revision = std::max(1u, revision);
    packet.header.dimension = dimension;
    packet.header.reason = reason;
    if (packet.valid()) {
        out.removes.push_back({&player, std::move(packet)});
        ++state().stats.removePackets;
    }
}

void queueDelta(Outgoing& out, Player& player, std::uint32_t session, Change const& change, Volume const& volume) {
    if (change.patches.size() > DeltaPatchCells) return;
    SmokeDelta packet;
    auto& h = packet.header;
    h.sourceEntity = change.sourceEntity;
    h.session = session;
    h.volumeId = change.volumeId;
    h.revision = change.revision;
    h.baseRevision = change.baseRevision;
    h.dimension = change.dimension;
    h.age = change.age;
    h.sourceX = change.source.x;
    h.sourceY = change.source.y;
    h.sourceZ = change.source.z;
    h.cellCount = static_cast<std::uint16_t>(change.patches.size());
    h.op = static_cast<std::uint8_t>(change.sourceChanged ? DeltaOp::Source : DeltaOp::Terrain);
    h.sourceChanged = change.sourceChanged ? 1 : 0;
    h.maxCells = volume.config.maxCells;
    std::copy(change.patches.begin(), change.patches.end(), packet.cells.begin());
    if (packet.valid()) {
        out.deltas.push_back({&player, std::move(packet)});
        auto& stats = state().stats;
        ++stats.deltaPackets;
        stats.deltaCells += change.patches.size();
        stats.deltaBytes += sizeof(DeltaHeader) + std::size_t(change.patches.size()) * sizeof(WireCell);
    }
}

void queueAllSnapshots(Outgoing& out, World const& world, Player& player, std::uint32_t session, int dimension,
                       bool clearAll, std::uint32_t knownRevision) {
    if (clearAll) queueRemoveAll(out, player, session, dimension, knownRevision);
    for (auto const& volume : world.volumes())
        if (volume.dimension == dimension && volume.active()) queueSnapshot(out, player, session, volume);
}

void queueChanges(Outgoing& out, std::vector<PlayerView> const& players, World const& world,
                  std::vector<Change> const& changes) {
    for (auto const& change : changes) {
        Volume const* volume = change.removedVolume ? nullptr : world.find(change.volumeId);
        for (auto const& view : players) {
            if (!view.session || view.dimension != change.dimension) continue;
            if (change.removedVolume) {
                queueVolumeRemoval(out, *view.player, view.session, change.volumeId, change.revision, change.dimension,
                                   Expired);
                continue;
            }
            if (!volume) continue;
            if (change.patches.size() > DeltaPatchCells) queueSnapshot(out, *view.player, view.session, *volume);
            else queueDelta(out, *view.player, view.session, change, *volume);
        }
    }
}

bool queueReplay(Outgoing& out, Player& player, std::uint32_t session, World const& world, std::uint32_t volumeId,
                 std::uint32_t knownRevision) {
    std::vector<Change> chain;
    if (!world.replay(volumeId, knownRevision, chain) || chain.empty()) return false;
    for (auto const& change : chain) {
        auto const* volume = world.find(change.volumeId);
        if (!volume || change.removedVolume) return false;
        if (change.patches.size() > DeltaPatchCells) return false;
    }
    for (auto const& change : chain) queueDelta(out, player, session, change, *world.find(change.volumeId));
    return true;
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
    refreshActiveLocked(state());
}

void ensureListener() {
    std::lock_guard lock(state().guard);
    if (state().blockListener) return;
    state().blockListener = ll::event::EventBus::getInstance()
                                .emplaceListener<ll::event::world::BlockChangedEvent>(onBlockChanged);
}

void queueRequest(NetworkIdentifier const& network, RequestHeader const& header) {
    std::lock_guard lock(state().guard);
    auto& queue = state().pendingRequests;
    for (auto& pending : queue) {
        if (pending.network == network && pending.header.session == header.session &&
            pending.header.volumeId == header.volumeId) {
            pending.header = header;
            return;
        }
    }
    if (queue.size() >= 64) queue.pop_front();
    queue.push_back({network, header});
}

void logStats(std::uint64_t now, RuntimeStats const& stats) {
    if (auto mod = ll::mod::NativeMod::current()) {
        mod->getLogger().debug(
            "[BedrockThrow][smoke] tick={} walk_p={} walk_m={} walk_cells={} max_drop={} budget_hits={} "
            "carve_calls={} carve_cells={} disperse_cells={} recovered_cells={} delta_pkts={} delta_cells={} delta_bytes={} "
            "snapshot_pkts={} snapshot_cells={} snapshot_bytes={} remove_pkts={}",
            now, stats.wakePlayers, stats.wakeMobs, stats.wakeCells, stats.wakeMaxDrop,
            stats.wakeBudgetHits, stats.carveCalls, stats.carveCells, stats.disperseCells,
            stats.recoveredCells, stats.deltaPackets,
            stats.deltaCells, stats.deltaBytes, stats.snapshotPackets, stats.snapshotCells,
            stats.snapshotBytes, stats.removePackets);
    }
}
} // namespace
void bind(Level&, Dimension&) { ensureListener(); }

std::vector<WakeBounds> wakeBounds() {
    std::vector<WakeBounds> out;
    auto& s = state();
    if (!s.anyActiveFlag.load(std::memory_order_acquire)) return out;
    std::lock_guard lock(s.guard);
    out.reserve(s.world.volumes().size());
    for (auto const& volume : s.world.volumes()) {
        if (!volume.active()) continue;
        Aabb const box = bounds(volume);
        float const cell = volume.config.cellSize;
        WakeBounds item;
        item.dimension = volume.dimension;
        item.min = Vec3{static_cast<float>(box.min.x) * cell, static_cast<float>(box.min.y) * cell,
                        static_cast<float>(box.min.z) * cell};
        item.max = Vec3{static_cast<float>(box.max.x + 1) * cell, static_cast<float>(box.max.y + 1) * cell,
                        static_cast<float>(box.max.z + 1) * cell};
        if (auto meta = s.meta.find(volume.id); meta != s.meta.end()) {
            item.walkRadius = std::clamp(meta->second.item.rules[rule::smokeWalkRadius], .25f, 2.f);
        }
        out.push_back(item);
    }
    return out;
}

void disturb(int dim, Vec3 const& previousCenter, Vec3 const& currentCenter, Vec3 const& halfSize,
             bool player) {
    auto finite3 = [](Vec3 const& v) {
        return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
    };
    if (!finite3(previousCenter) || !finite3(currentCenter) || !finite3(halfSize)) return;
    auto& s = state();
    if (!s.anyActiveFlag.load(std::memory_order_acquire)) return;
    std::lock_guard lock(s.guard);
    s.wakeBudget.begin(s.clock);
    Vec3f const previous = toVec(previousCenter);
    Vec3f const current = toVec(currentCenter);
    Vec3f const half = toVec(halfSize);
    bool touched = false;
    bool hitBudget = false;
    for (auto const& volume : s.world.volumes()) {
        if (volume.dimension != dim || !volume.active()) continue;
        auto meta = s.meta.find(volume.id);
        if (meta == s.meta.end()) continue;
        auto const& r = meta->second.item.rules;
        float const radius = std::clamp(r[rule::smokeWalkRadius], .25f, 2.f);
        float const strength = std::clamp(r[rule::smokeWalkStrength], 0.f, 100.f);
        if (strength <= 0.f) continue;
        std::uint16_t const refill = static_cast<std::uint16_t>(
            std::clamp<int>(int(std::lround(r[rule::smokeWalkRefill] * 20.f)), 0, 1200));
        std::uint16_t const hold = refill ? 0 : 1;
        Vec3f const extent{std::max(std::abs(half.x), radius), std::max(std::abs(half.y), radius),
                           std::max(std::abs(half.z), radius)};
        Aabb const box = bounds(volume);
        float const cell = volume.config.cellSize;
        float const minX = std::min(previous.x, current.x) - extent.x;
        float const maxX = std::max(previous.x, current.x) + extent.x;
        float const minY = std::min(previous.y, current.y) - extent.y;
        float const maxY = std::max(previous.y, current.y) + extent.y;
        float const minZ = std::min(previous.z, current.z) - extent.z;
        float const maxZ = std::max(previous.z, current.z) + extent.z;
        if (maxX < static_cast<float>(box.min.x) * cell ||
            minX > static_cast<float>(box.max.x + 1) * cell ||
            maxY < static_cast<float>(box.min.y) * cell ||
            minY > static_cast<float>(box.max.y + 1) * cell ||
            maxZ < static_cast<float>(box.min.z) * cell ||
            minZ > static_cast<float>(box.max.z + 1) * cell)
            continue;
        touched = true;
        std::size_t const budget = s.wakeBudget.available(volume.id);
        if (!budget) {
            hitBudget = true;
            if (s.wakeBudget.totalUsed() >= WakePatchBudgetTotal) break;
            continue;
        }
        auto result = s.world.disturbVolume(volume.id, previous, current, half, radius,
                                            strength, hold, refill, budget);
        s.stats.wakeCells += result.changed;
        s.stats.wakeMaxDrop = std::max<std::uint64_t>(s.stats.wakeMaxDrop, result.maxReduction);
        s.wakeBudget.consume(volume.id, result.changed);
        if (result.budgetExhausted || s.wakeBudget.available(volume.id) == 0) hitBudget = true;
        if (s.wakeBudget.totalUsed() >= WakePatchBudgetTotal) {
            hitBudget = true;
            break;
        }
    }
    if (touched) (player ? s.stats.wakePlayers : s.stats.wakeMobs) += 1;
    if (hitBudget) ++s.stats.wakeBudgetHits;
}

void trigger(Level& level, Dimension& dim, Vec3 const& pos, effects::Payload const& item, std::uint32_t durationTicks,
             ActorUniqueID model) {
    if (!std::isfinite(pos.x) || !std::isfinite(pos.y) || !std::isfinite(pos.z)) return;
    ensureListener();
    auto& region = dim.getBlockSourceFromMainChunkSource();
    auto const policy = policyFromRules(item.rules, durationTicks);
    Config const& cfg = policy.volume;
    if (!cfg.valid()) return;
    Json cfgValue = smokePart(item);
    Json const* settings = cfgValue.is_object() ? &cfgValue : nullptr;
    auto const& r = item.rules;
    bool const follow = model.rawID && r[rule::smokeFollow] > .5f && level.fetchEntity(model, false);
    Mode const mode = follow ? Mode::Follow : Mode::Fixed;

    RuntimeMeta meta;
    meta.item = item;
    meta.tint = policy.tint;
    meta.particle = text(settings, {"particle"});
    if (!item.def.smokeParticle.empty()) meta.particle = item.def.smokeParticle;
    meta.hiss = component(item.def.effects, "sound", true);
    meta.nozzle = follow && r[rule::smokeEmitter] > .5f && component(item.def.effects, "particle", true);
    meta.cover = policy.cover;
    meta.follow = follow;
    meta.carrier = follow ? model : ActorUniqueID{};
    meta.duration = cfg.durationTicks;
    meta.radius = cfg.radius;
    meta.grow = std::clamp(r[rule::grow], 0.f, float(cfg.durationTicks) / 20.f);
    meta.fade = std::clamp(r[rule::fade], 0.f, float(cfg.durationTicks) / 20.f);
    meta.density = policy.density;

    int const dimId = int(dim.getDimensionId());
    auto viewers = collectPlayers(level);
    Outgoing out;
    std::uint32_t id = 0;
    {
        std::lock_guard lock(state().guard);
        Vec3f source = toVec(pos);
        id = state().world.create(dimId, source, mode, cfg,
                                  [&](Voxel v) { return sealed(region, v, cfg.cellSize); }, model.rawID);
        if (!id) return;
        if (auto* volume = state().world.find(id)) {
            volume->tint = static_cast<std::uint8_t>(meta.tint);
            volume->occlusionMilli = static_cast<std::uint16_t>(
                std::clamp<int>(int(std::lround(r[rule::perceptionThickness] * 1000.f)), 250, 8000));
            volume->hideNames = r[rule::pvpHideName] > .5f;
            volume->customParticle = !meta.particle.empty();
        }
        meta.start = state().clock;
        state().meta.insert_or_assign(id, std::move(meta));
        refreshActiveLocked(state());
        Volume const* created = state().world.find(id);
        if (created) {
            for (auto const& view : viewers) {
                if (!view.session || view.dimension != created->dimension) continue;
                queueSnapshot(out, *view.player, view.session, *created);
                state().seen[view.actor] = {view.session, view.dimension};
            }
        }
    }
    out.flush();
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
    std::lock_guard lock(state().guard);
    float const reduction = std::clamp(strength / 100.f, 0.f, 1.f);
    std::size_t changed = 0;
    int const dimension = int(dim.getDimensionId());
    std::vector<std::uint32_t> ids;
    for (auto const& volume : state().world.volumes())
        if (volume.dimension == dimension && volume.active()) ids.push_back(volume.id);
    for (auto id : ids) {
        auto const* volume = state().world.find(id);
        if (!volume) continue;
        std::uint8_t const base = targetDensity(volume->config);
        std::uint8_t const residual =
            static_cast<std::uint8_t>(std::lround(static_cast<float>(base) * (1.f - reduction)));
        changed += state().world.carveSphereVolume(id, toVec(origin), radius, hold, regrow, residual);
    }
    state().stats.disperseCells += changed;
    refreshActiveLocked(state());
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
    auto& s = state();
    bool idle = false;
    {
        std::lock_guard lock(s.guard);
        s.clock = now;
        idle = s.world.empty() && s.pendingRequests.empty();
        if (idle) {
            s.meta.clear();
            s.carriers.clear();
            s.seen.clear();
            s.resync.clear();
            refreshActiveLocked(s);
        }
    }
    if (idle) {
        bt::smoke::wake::clear();
        return;
    }
    bt::smoke::wake::tick(level, now);

    auto viewers = collectPlayers(level);
    Outgoing out;
    std::vector<ParticleTask> particles;
    std::vector<SoundTask> sounds;
    std::unique_lock<std::mutex> lock(s.guard);
    s.clock = now;
    bool const active = !s.world.empty();

    if (active) {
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

        if (debugStatsEnabled()) s.stats.recoveredCells += s.world.stepRecovered(1);
        else s.world.step(1);
        std::erase_if(s.meta, [&](auto const& entry) { return !s.world.find(entry.first); });
        refreshActiveLocked(s);

        // A new session or dimension switch receives a complete authoritative snapshot.
        std::unordered_map<ActorUniqueID, SeenPlayer> current;
        for (auto const& view : viewers) {
            if (!view.session) continue;
            SeenPlayer next{view.session, view.dimension};
            auto it = s.seen.find(view.actor);
            if (it == s.seen.end() || it->second.session != next.session || it->second.dimension != next.dimension) {
                queueAllSnapshots(out, s.world, *view.player, view.session, view.dimension, false, 0);
                auto& budget = s.resync[view.actor];
                budget.fullAfter = now + 20;
                budget.volumeAfter.clear();
            }
            current.insert_or_assign(view.actor, next);
        }
        s.seen.swap(current);
        std::erase_if(s.resync, [&](auto const& entry) { return !s.seen.contains(entry.first); });

        auto changes = s.world.takeChanges();
        queueChanges(out, viewers, s.world, changes);
    }

    // Network callbacks only enqueue requests. Resolve and answer them on the game thread
    // with per-player/per-volume throttling so a burst cannot trigger repeated full snapshots.
    std::size_t processed = 0;
    while (!s.pendingRequests.empty() && processed++ < 16) {
        PendingRequest request = std::move(s.pendingRequests.front());
        s.pendingRequests.pop_front();
        auto found = std::find_if(viewers.begin(), viewers.end(),
                                  [&](auto const& view) { return view.network == request.network; });
        if (found == viewers.end()) continue;
        auto const& view = *found;
        if (!view.session || view.session != request.header.session || view.dimension != request.header.dimension)
            continue;
        auto& budget = s.resync[view.actor];
        if (!request.header.volumeId) {
            if (now < budget.fullAfter) continue;
            budget.fullAfter = now + 20;
            if (request.header.knownRevision == 0 || s.world.empty()) {
                queueAllSnapshots(out, s.world, *view.player, view.session, view.dimension, true,
                                  request.header.knownRevision);
            } else {
                for (auto const& volume : s.world.volumes()) {
                    if (volume.dimension != view.dimension || !volume.active()) continue;
                    if (request.header.knownRevision >= volume.revision) continue;
                    if (queueReplay(out, *view.player, view.session, s.world, volume.id,
                                    request.header.knownRevision))
                        continue;
                    queueSnapshot(out, *view.player, view.session, volume);
                }
            }
            continue;
        }
        if (now < budget.fullAfter) continue;
        auto& after = budget.volumeAfter[request.header.volumeId];
        if (now < after) continue;
        after = now + 12;
        auto const* volume = s.world.find(request.header.volumeId);
        if (volume && volume->dimension == view.dimension && volume->active()) {
            if (request.header.knownRevision >= volume->revision) continue;
            if (queueReplay(out, *view.player, view.session, s.world, volume->id,
                            request.header.knownRevision))
                continue;
            queueSnapshot(out, *view.player, view.session, *volume);
        } else {
            auto const removed = s.world.lastRemovedRevision(request.header.volumeId);
            if (removed && request.header.knownRevision >= removed) continue;
            auto revision = std::max(request.header.knownRevision + 1, removed);
            if (!revision) revision = 1;
            queueVolumeRemoval(out, *view.player, view.session, request.header.volumeId, revision,
                               view.dimension, Resync);
        }
    }

    if (active) {
        for (auto const& [id, meta] : s.meta) {
            auto const* volume = s.world.find(id);
            if (!volume || !volume->active()) continue;
            if (now < meta.start) continue;
            std::uint64_t const age = now - meta.start;
            if (age > meta.duration) continue;
            std::uint64_t const remainingTicks = meta.duration - age;
            Vec3 center = fromVec(volume->source);
            if (meta.hiss && age >= 10 && (age - 10) % 29 == 0 && remainingTicks > 4)
                sounds.push_back({volume->dimension, center,
                                  .5f * std::min(1.f, float(remainingTicks) / 32.f),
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
                constexpr std::uint8_t ParticleDensity = 24;
                std::vector<std::uint32_t> eligible;
                eligible.reserve(volume->cells.size());
                std::uint64_t densitySum = 0;
                for (std::uint32_t i = 0; i < volume->cells.size(); ++i) {
                    std::uint8_t const density = effectiveDensity(*volume, volume->cells[i]);
                    if (density < ParticleDensity) continue;
                    eligible.push_back(i);
                    densitySum += density;
                }
                if (!eligible.empty()) {
                    float const elapsed = float(age) / 20.f;
                    float const remaining = float(remainingTicks) / 20.f;
                    float const scale = std::min({1.f, meta.grow > 0 ? elapsed / meta.grow : 1.f,
                                                  meta.fade > 0 ? remaining / meta.fade : 1.f});
                    float const weighted = float(densitySum) / 255.f;
                    int const count = std::clamp(int(std::ceil(weighted * scale / 128.f)), 1, 28);
                    std::size_t const stride = std::max<std::size_t>(1, eligible.size() / std::size_t(count));
                    std::size_t const start =
                        (std::size_t((age / 6u) * 31u + volume->id * 17u)) % eligible.size();
                    float const jitter = volume->config.cellSize * .18f;
                    int emitted = 0;
                    for (std::size_t step = 0; step < eligible.size() && emitted < count; ++step) {
                        Cell const& cell = volume->cells[eligible[(start + step * stride) % eligible.size()]];
                        std::uint32_t const hash = particleHash(cell.voxel, volume->id, age / 6u);
                        Vec3f const at = cellCenter(cell.voxel, volume->config.cellSize);
                        float const dx = (float(hash & 0xffu) / 255.f - .5f) * 2.f * jitter;
                        float const dy = (float((hash >> 8) & 0xffu) / 255.f - .5f) * 2.f * jitter;
                        float const dz = (float((hash >> 16) & 0xffu) / 255.f - .5f) * 2.f * jitter;
                        particles.push_back(
                            {volume->dimension, meta.particle, fromVec({at.x + dx, at.y + dy, at.z + dz})});
                        ++emitted;
                    }
                }
            }
        }
    }

    RuntimeStats logWindowStats;
    bool const logWindow = (now % 20u) == 0;
    if (logWindow) {
        logWindowStats = s.stats;
        s.stats = {};
    }
    lock.unlock();
    out.flush();
    if (logWindow && debugStatsEnabled() && !logWindowStats.empty()) logStats(now, logWindowStats);
    // Engine callbacks happen after the state lock is released.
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
        state().carveSeen.clear();
        state().resync.clear();
        state().pendingRequests.clear();
        state().clock = 0;
        state().wakeBudget.reset();
        state().stats = {};
        state().anyActiveFlag.store(false, std::memory_order_release);
    }
    bt::smoke::wake::clear();
    if (listener) ll::event::EventBus::getInstance().removeListener(listener);
}

std::size_t size() {
    std::lock_guard lock(state().guard);
    return static_cast<std::size_t>(std::count_if(state().meta.begin(), state().meta.end(), [&](auto const& entry) {
        return !entry.second.follow && state().world.find(entry.first);
    }));
}

bool anyActive() { return state().anyActiveFlag.load(std::memory_order_acquire); }
std::vector<VolumeRule> volumeRules(int dim) {
    std::lock_guard lock(state().guard);
    std::vector<VolumeRule> out;
    for (auto const& volume : state().world.volumes()) {
        if (volume.dimension != dim || !volume.active()) continue;
        auto meta = state().meta.find(volume.id);
        if (meta == state().meta.end()) continue;
        VolumeRule item;
        item.volumeId = volume.id;
        item.revision = volume.revision;
        item.rules = meta->second.item.rules;
        item.cover = meta->second.cover;
        item.tint = volume.tint;
        item.occlusionMilli = volume.occlusionMilli;
        item.hideNames = volume.hideNames;
        out.push_back(std::move(item));
    }
    return out;
}

bool volumeRule(std::uint32_t volumeId, VolumeRule& out) {
    std::lock_guard lock(state().guard);
    auto const* volume = state().world.find(volumeId);
    if (!volume || !volume->active()) return false;
    auto meta = state().meta.find(volumeId);
    if (meta == state().meta.end()) return false;
    out.volumeId = volume->id;
    out.revision = volume->revision;
    out.rules = meta->second.item.rules;
    out.cover = meta->second.cover;
    out.tint = volume->tint;
    out.occlusionMilli = volume->occlusionMilli;
    out.hideNames = volume->hideNames;
    return true;
}

SegmentInfluence segmentInfluence(int dim, Vec3 const& from, Vec3 const& to) {
    SegmentInfluence result;
    std::lock_guard lock(state().guard);
    auto const& s = state();
    std::vector<Volume const*> all;
    std::vector<Volume const*> cover;
    all.reserve(s.world.volumes().size());
    cover.reserve(s.world.volumes().size());
    for (auto const& volume : s.world.volumes()) {
        if (volume.dimension != dim || !volume.active()) continue;
        all.push_back(&volume);
        auto meta = s.meta.find(volume.id);
        if (meta != s.meta.end() && meta->second.cover) cover.push_back(&volume);
        Volume const* single = &volume;
        float const t = ::bt::smoke::thickness(std::span<Volume const* const>(&single, 1), toVec(from), toVec(to));
        if (!(t > 0.f) || meta == s.meta.end()) continue;
        SmokeInfluence item;
        item.volumeId = volume.id;
        item.revision = volume.revision;
        item.thickness = t;
        item.rules = meta->second.item.rules;
        item.aiCover = meta->second.cover;
        item.tint = volume.tint;
        item.occlusionMilli = volume.occlusionMilli;
        item.hideNames = volume.hideNames;
        result.volumes.push_back(std::move(item));
    }
    result.thickness = ::bt::smoke::thickness(all, toVec(from), toVec(to));
    result.coverThickness = ::bt::smoke::thickness(cover, toVec(from), toVec(to));
    std::sort(result.volumes.begin(), result.volumes.end(), [](auto const& a, auto const& b) {
        if (a.thickness != b.thickness) return a.thickness > b.thickness;
        return a.volumeId < b.volumeId;
    });
    if (!result.volumes.empty()) result.primaryVolumeId = result.volumes.front().volumeId;
    return result;
}

float thickness(int dim, Vec3 const& from, Vec3 const& to) {
    std::lock_guard lock(state().guard);
    std::vector<Volume const*> list;
    list.reserve(state().world.volumes().size());
    for (auto const& volume : state().world.volumes())
        if (volume.dimension == dim && volume.active()) list.push_back(&volume);
    return bt::smoke::thickness(list, toVec(from), toVec(to));
}

float coverThickness(int dim, Vec3 const& from, Vec3 const& to) {
    std::lock_guard lock(state().guard);
    std::vector<Volume const*> list;
    list.reserve(state().world.volumes().size());
    for (auto const& volume : state().world.volumes()) {
        if (volume.dimension != dim || !volume.active()) continue;
        auto meta = state().meta.find(volume.id);
        if (meta == state().meta.end() || !meta->second.cover) continue;
        list.push_back(&volume);
    }
    return bt::smoke::thickness(list, toVec(from), toVec(to));
}

bool active(int dim) {
    std::lock_guard lock(state().guard);
    for (auto const& volume : state().world.volumes())
        if (volume.dimension == dim && volume.active()) return true;
    return false;
}

void carve(int dim, Vec3 const& from, Vec3 const& to, std::uint64_t source, std::uint64_t segment) {
    if (!std::isfinite(from.x) || !std::isfinite(from.y) || !std::isfinite(from.z) || !std::isfinite(to.x) ||
        !std::isfinite(to.y) || !std::isfinite(to.z))
        return;
    std::lock_guard lock(state().guard);
    auto& s = state();
    CarveKey key{dim, source, segment};
    if (source || segment) {
        auto seen = s.carveSeen.find(key);
        if (seen != s.carveSeen.end() && s.clock - seen->second <= 2) return;
        s.carveSeen[key] = s.clock;
        if (s.carveSeen.size() > 256) {
            std::erase_if(s.carveSeen, [&](auto const& entry) { return s.clock - entry.second > 2; });
        }
    }
    std::vector<std::uint32_t> ids;
    for (auto const& volume : s.world.volumes())
        if (volume.dimension == dim && volume.active()) ids.push_back(volume.id);
    std::size_t total = 0;
    for (auto id : ids) {
        auto meta = s.meta.find(id);
        if (meta == s.meta.end()) continue;
        auto const& r = meta->second.item.rules;
        float const radius = std::clamp(r[rule::smokeCarveRadius], .25f, 2.f);
        std::uint16_t const hold = static_cast<std::uint16_t>(
            std::clamp<int>(int(std::lround(r[rule::smokeCarveHold] * 20.f)), 0, 1200));
        std::uint16_t const regrow = static_cast<std::uint16_t>(
            std::clamp<int>(int(std::lround(r[rule::smokeCarveRefill] * 20.f)), 0, 1200));
        if (hold == 0 && regrow == 0) continue;
        total += s.world.carveRayVolume(id, toVec(from), toVec(to), radius, hold, regrow);
    }
    if (total) {
        ++s.stats.carveCalls;
        s.stats.carveCells += total;
    }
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
        queueRequest(network, packet.header);
    }
};
} // namespace bt::smoke