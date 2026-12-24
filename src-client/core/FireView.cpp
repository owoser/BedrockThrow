// SPDX-License-Identifier: GPL-3.0-only
#include "FireView.h"
#include "FireSurface.h"
#include "BlastView.h"
#include "ClientWorld.h"
#include "protocol/FireArea.h"
#include "state/FirePrefs.h"
#include "ll/api/service/TargetedBedrock.h"
#include "mc/client/game/ClientInstance.h"
#include "mc/client/player/LocalPlayer.h"
#include "mc/network/MinecraftPackets.h"
#include "mc/network/NetEventCallback.h"
#include "mc/network/NetworkIdentifier.h"
#include "mc/network/packet/UpdateBlockPacket.h"
#include "mc/world/level/BlockPalette.h"
#include "mc/world/level/Level.h"
#include "mc/world/level/BlockSource.h"
#include "mc/world/level/block/Block.h"
#include "mc/world/level/block/BlockChangeContext.h"
#include "mc/world/level/dimension/Dimension.h"
#include "Audio.h"
#include <mutex>
#include <vector>

namespace bt::fireview {
namespace {
using namespace firezone;
struct View {
    FireArea::Header h;
    std::vector<Cell> cells;
    std::vector<surface::Links> links;
};
std::mutex guard;
std::vector<View> pending;
std::map<uint32_t, View> areas;
using Lights = std::map<Pos, int>;
Lights lights, ground;
int dimension = -1;
uint32_t current = 0;
unsigned frame = 0;
BlockPos blockAt(Pos p) { return {p.x, p.y, p.z}; }
std::string name(int b) { return "minecraft:light_block_" + std::to_string(b); }

// getLiquidBlock can return the solid layer for a non-waterlogged cell.
// Reuse our own light only while both layers still match its placement.
bool available(BlockSource& region, Pos p) {
    auto at = blockAt(p);
    if (!region.hasChunksAt(at, 0, false) || !region.getExtraBlock(at).isAir()) return false;
    auto const& block = region.getBlock(at);
    if (block.isAir()) return true;
    auto found = lights.find(p);
    return found != lights.end() && block.getTypeName() == name(found->second);
}
// Dispatch to the current client dimension just like a received block update.
// Never send to the server. A previous dimension has no active packet target.
bool update(BlockSource& region, BlockPos const& at, Block const& block, bool active) {
    auto& level = region.getLevel();
    if (!level.isClientSide()) return false;
    if (active) {
        auto callback = level.getNetEventCallback();
        auto id = level.blockNetworkIdsAreHashes() ? block.mSerializationIdHashForNetwork : block.mNetworkId;
        if (callback && level.getBlockPalette().getBlock(id) == block) {
            auto pkt = std::static_pointer_cast<UpdateBlockPacket>(MinecraftPackets::createPacket(MinecraftPacketIds::UpdateBlock));
            if (pkt) {
                auto const& before = region.getBlock(at);
                pkt->mPos = at;
                pkt->mLayer = 0u;
                pkt->mUpdateFlags = 3;
                pkt->mRuntimeId = id;
                callback->handle(NetworkIdentifier::INVALID_ID(), std::move(pkt));
                auto const& after = region.getBlock(at);
                if (after == block) return true;
                if (!(after == before) || !region.getExtraBlock(at).isAir()) return false;
            }
        }
    }
    return region.setBlock(at, block, 2, nullptr, BlockChangeContext{});
}
// Only the local render world. Never restore a stale saved block over new server data.
void reconcile(BlockSource& region, Lights const& wanted, bool active = true) {
    if (!region.getLevel().isClientSide()) return;
    auto air = Block::tryGetFromRegistry(HashedString("minecraft:air"));
    if (!air) return;
    std::erase_if(lights, [&](auto const& entry) {
        auto [pos, b] = entry;
        auto at = blockAt(pos);
        if (!region.hasChunksAt(at, 0, false) || region.getBlock(at).getTypeName() != name(b)) return true;
        if (auto it = wanted.find(pos); it != wanted.end() && it->second == b) return false;
        return update(region, at, *air, active);
    });
    for (auto const& [pos, b] : wanted) {
        if (lights.contains(pos)) continue;
        auto at = blockAt(pos);
        if (!region.hasChunksAt(at, 0, false) || !region.getBlock(at).isAir() || !region.getExtraBlock(at).isAir())
            continue;
        auto lamp = Block::tryGetFromRegistry(HashedString(name(b)));
        if (lamp && update(region, at, *lamp, active)) lights.emplace(pos, b);
    }
}
void choose(Lights& wanted, BlockSource& region, Pos pos, int b) {
    if (wanted.size() >= 48 || b <= 0) return;
    for (auto& [other, strength] : wanted) {
        int dx = pos.x - other.x, dy = pos.y - other.y, dz = pos.z - other.z;
        if (dx * dx + dy * dy + dz * dz < 12) {
            strength = std::max(strength, b);
            return;
        }
    }
    if (available(region, pos)) wanted.emplace(pos, b);
}
} // namespace
struct Handler final : ll::network::PacketHandlerBase<Handler, FireArea, ll::network::PacketSide::Client> {
    void handlePacket(NetworkIdentifier const&, NetEventCallback&, ll::network::PacketSide,
                      FireArea const& p) const {
        if (!p.valid()) return;
        std::lock_guard lock(guard);
        if (pending.size() < 512)
            pending.push_back({p.header, {p.cells.begin(), p.cells.begin() + p.header.count}, {}});
    }
};
void clear() {
    bt::blastview::clear();
    std::lock_guard lock(guard);
    pending.clear();
    areas.clear();
    lights.clear();
    ground.clear();
    dimension = -1;
    current = 0;
}
void tick(Level& level, uint32_t session, unsigned prefs, std::span<Lamp const> moving) {
    auto ci = ll::service::getClientInstance();
    auto* player = ci ? ci->getLocalPlayer() : nullptr;
    if (!ci || !player || !clientworld::bound(*player, level, *ci)) return;
    auto& region = player->getDimensionBlockSource();

    std::vector<Lamp> movingLamps(moving.begin(), moving.end());
    bt::blastview::tick(level, session, prefs, movingLamps);

    int d = int(player->getDimensionId());
    std::lock_guard lock(guard);
    if (d != dimension || session != current) {
        if (!lights.empty()) {
            if (auto old = level.getDimension(DimensionType(dimension)).lock())
                reconcile(old->getBlockSourceFromMainChunkSource(), {}, d == dimension);
            lights.clear();
        }
        areas.clear();
        ground.clear();
        dimension = d;
        current = session;
    }
    bool changed = !pending.empty();
    for (auto& v : pending) {
        auto id = v.h.id;
        if (v.h.session != session || v.h.dimension != d) continue;
        if (v.h.op == FireArea::Remove)
            areas.erase(id);
        else if (areas.size() < 192 || areas.contains(id)) {
            v.links = surface::connect(v.cells);
            areas.insert_or_assign(id, std::move(v));
        }
    }
    pending.clear();
    changed |= std::erase_if(areas, [](auto const& pair) { return pair.second.h.age >= pair.second.h.life; }) > 0;
    if (areas.empty() && lights.empty() && movingLamps.empty()) {
        ground.clear();
        return;
    }
    auto eye = player->getEyePos();
    ++frame;
    bool refresh = changed || (frame % 5 == 0) || areas.empty();
    Lights desired;
    struct Particle {
        char const* name;
        Vec3 at;
    };
    surface::Layer<Particle> base, seams, detail;
    bool soundPlayed = false;
    auto emit = [&](char const* effect, Vec3 at) { detail.add({effect, at}); };
    // Rotate the starting area when many simultaneous splashes exhaust the particle budget.
    auto area = areas.begin();
    // Keep light selection stable on refresh to avoid moving lights between overlapping areas.
    if (!refresh && !areas.empty()) std::advance(area, (frame + frame / 10) % areas.size());
    for (size_t i = 0; i < areas.size(); ++i) {
        if (area == areas.end()) area = areas.begin();
        auto& [id, a] = *area++;
        auto& h = a.h;
        unsigned age = h.age++;
        Vec3 center{h.x + .5f, h.y + .35f, h.z + .5f};
        auto delta = center - eye;
        float dist = delta.x * delta.x + delta.y * delta.y + delta.z * delta.z;
        if (dist > 64 * 64) continue;
        int quality = blastview::effectiveQuality(prefs, dist);
        if (!age && h.op == FireArea::Create) {
            if (prefs & visual::audio) audio::play(audio::Cue::Spread, center, .61f);
            if (quality && (prefs & visual::glass)) emit("bedrock_throw:shards", center);
            if (quality) emit("bedrock_throw:splash", center);
        }
        if (!soundPlayed && (prefs & visual::audio) && dist < 16 * 16 && age % 28 == 7 && age + 5 < h.life) {
            audio::play(audio::Cue::Fire, center, .51f);
            soundPlayed = true;
        }
        // Check each participating surface at most once per tick, including neighbours.
        std::array<uint8_t, capacity> visibility{};
        auto visible = [&](unsigned i) {
            auto& state = visibility[i];
            if (state) return state == 2;
            state = 1;
            auto c = a.cells[i];
            if (!c.active(age, h.ceilingTicks)) return false;
            Pos p{h.x + c.x, h.y + c.y, h.z + c.z};
            if (c.face == ceiling) {
                auto support = blockAt(p.step(1));
                if (!available(region, p) || !region.hasChunksAt(support, 0, false) ||
                    region.getBlock(support).isAir() || !region.getExtraBlock(support).isAir())
                    return false;
            } else if (!region.hasChunksAt(blockAt(p), 0, false)) {
                return false;
            }
            state = 2;
            return true;
        };
        for (unsigned index = 0; index < a.cells.size(); ++index) {
            auto c = a.cells[index];
            if (!c.active(age, h.ceilingTicks)) continue;
            bool isCeiling = c.face == ceiling;
            bool illuminate = refresh && (prefs & visual::light) && age + 3 < h.life && c.face != falling &&
                              (!isCeiling || h.ceilingLight);
            Pos p{h.x + c.x, h.y + c.y, h.z + c.z};
            unsigned seed = unsigned(c.x * 151 + c.z * 43 + c.y * 7) + id * 13;
            seed = (seed ^ (seed >> 16)) * 0x7feb352du;
            seed ^= seed >> 15;
            bool draw = surface::due(age, c.delay, seed, h.op == FireArea::Snapshot);
            auto links = a.links[index];
            auto starting = [&](unsigned i) { return i != surface::absent && age == a.cells[i].delay; };
            bool stitch =
                draw || starting(links.u) || starting(links.v) || starting(links.diagonal) || starting(links.foot);
            if (!illuminate && !stitch && c.face != falling) continue;
            float ox = (int(seed % 31) - 15) * .011f, oz = (int((seed >> 6) % 31) - 15) * .011f;
            Vec3 at{p.x + .5f, p.y + c.height / 16.f + .02f, p.z + .5f};
            if (c.face == falling) {
                if (quality && (prefs & visual::drops) && (age + seed) % 9 == 0) {
                    if (c.y == 0 && a.cells.front().face == ceiling)
                        emit("bedrock_throw:ceiling_drip", at + Vec3{ox, .97f, oz});
                    else
                        emit("bedrock_throw:drip", at);
                }
                continue;
            }
            if (!visible(index)) continue;
            if (illuminate) {
                int b = std::max(1, visual::brightness(prefs) -
                                        std::min(5, (std::abs(c.x) + std::abs(c.y) + std::abs(c.z))));
                bool raise =
                    !isCeiling && (c.height || (!lights.contains(p) && !region.getBlock(blockAt(p)).isAir()));
                choose(desired, region, raise ? p.step(1) : p, b);
            }
            if (!stitch) continue;
            if (isCeiling) at.y = h.y + c.y + 1.f;
            if (c.face >= 2) {
                auto offset = c.face % 2 ? -.465f : .465f;
                if (c.face >= 4)
                    at.x += offset;
                else
                    at.z += offset;
            }
            auto film = isCeiling             ? "bedrock_throw:ceiling_film"
                        : c.face == floorFace ? "bedrock_throw:pool"
                        : c.face >= 4         ? "bedrock_throw:wall_x"
                                              : "bedrock_throw:wall_z";
            if (draw) base.add({film, at});
            if (seams.count < surface::budget)
                surface::join(links, c.face, quality, visible, [&](Pos half) {
                    // A newly lit neighbour must not repaint an unrelated edge.
                    bool u = c.face >= 4 ? half.z : half.x;
                    bool v = c.face < 2 ? half.z : half.y;
                    if (draw || (u && starting(links.u)) || (v && starting(links.v)) || (u && v))
                        seams.add({film, at + Vec3{half.x * .5f, half.y * .5f, half.z * .5f}});
                });
            if (links.foot != surface::absent && (draw || starting(links.foot)) && visible(links.foot)) {
                auto foot = p.step(0);
                auto support = foot.step(c.face ^ 1);
                if (available(region, foot) && region.hasChunksAt(blockAt(support), 0, false) &&
                    region.isSolidBlockingBlock(support.x, support.y, support.z)) {
                    seams.add({film, at + Vec3{0, -.5f, 0}});
                    seams.add({film, at + Vec3{0, -1.f, 0}});
                }
            }
            if (!draw) continue;

            auto cycle = (age - c.delay) / surface::period + seed;
            unsigned remaining = h.life - age;
            if (isCeiling) remaining = std::min(remaining, h.ceilingTicks - (age - c.delay));
            auto lifetime = isCeiling ? std::min(h.ceilingTicks, h.life) : h.life;
            bool fading = remaining <= std::min(40u, lifetime / 5u);
            bool low = fading || (seed % 4 == 0 && (c.x || c.z));
            if (isCeiling) {
                if ((!fading && quality && cycle % 4 != 0) || cycle % 3 == 0)
                    emit("bedrock_throw:ceiling_tongue", at + Vec3{ox, 0, oz});
                continue;
            }
            if (c.face >= 2) {
                if (quality && !low) {
                    if (c.face >= 4)
                        at.z += oz;
                    else
                        at.x += ox;
                    emit("bedrock_throw:lick", at + Vec3{0, .12f + std::abs(ox), 0});
                }
            } else {
                // Keep the roots registered. Only the upright tongues drift in the breeze.
                at.x += ox * .55f;
                at.z += oz * .55f;
                emit(low        ? "bedrock_throw:flame_low"
                     : seed % 2 ? "bedrock_throw:flame"
                                : "bedrock_throw:flame_alt",
                     at);
                if (quality == 2 && !low && seed % 3 == 0)
                    emit("bedrock_throw:tip", at + Vec3{-.22f - ox, 0, -oz});
            }
            if (quality == 2 && (prefs & visual::sparks) && (age / 10 + seed) % 8 == 0)
                emit("bedrock_throw:cinder", at + Vec3{0, .48f, 0});
            if (quality == 2 && (prefs & visual::smoke) && (age / 10 + seed) % 13 == 0)
                emit("bedrock_throw:soot", at + Vec3{0, .55f, 0});
        }
        h.op = FireArea::Update;
    }
    unsigned remaining = surface::budget;
    auto spawn = [&](Particle const& p) {
        static_cast<ILevel&>(level).addParticleEffect(HashedString(p.name), p.at);
    };
    base.flush(remaining, spawn);
    seams.flush(remaining, spawn);
    detail.flush(remaining, spawn);
    if (refresh) ground = std::move(desired);
    // Moving lights use exact cells, never the ground-area distance clustering.
    // Merge by maximum so crossing a pool or a second bottle cannot darken it.
    Lights target;
    if (prefs & visual::light) {
        target = ground;
        for (auto lamp : movingLamps) {
            if (!std::isfinite(lamp.x + lamp.y + lamp.z)) continue;
            auto delta = Vec3{lamp.x, lamp.y, lamp.z} - eye;
            if (delta.x * delta.x + delta.y * delta.y + delta.z * delta.z > 64 * 64) continue;
            Pos pos{int(std::floor(lamp.x)), int(std::floor(lamp.y)), int(std::floor(lamp.z))};
            if (target.size() >= 64 && !target.contains(pos)) continue;
            if (!available(region, pos)) continue;
            auto& brightness = target[pos];
            brightness = std::max(brightness, lamp.brightness);
        }
    }
    if (refresh || target != lights) reconcile(region, target);
}
} // namespace bt::fireview
