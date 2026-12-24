// SPDX-License-Identifier: GPL-3.0-only
#include "BlastView.h"
#include "ClientWorld.h"
#include "protocol/Blast.h"
#include "ll/api/service/TargetedBedrock.h"
#include "mc/client/game/ClientInstance.h"
#include "mc/client/player/LocalPlayer.h"
#include "mc/deps/core/string/HashedString.h"
#include "mc/deps/core/math/Vec3.h"
#include "mc/network/NetEventCallback.h"
#include "mc/network/NetworkIdentifier.h"
#include "mc/world/level/BlockPos.h"
#include "mc/world/level/BlockSource.h"
#include "mc/world/level/block/Block.h"
#include "mc/world/level/Level.h"
#include "mc/world/level/dimension/Dimension.h"
#include <algorithm>
#include <cmath>
#include <mutex>
#include <optional>

namespace bt::blastview {
namespace {
constexpr uint32_t Core = 1u << 0, Fireball = 1u << 1, Wave = 1u << 2, Debris = 1u << 3, Dust = 1u << 4,
                   Ember = 1u << 5, Smoke = 1u << 6, Splash = 1u << 7, Bubble = 1u << 8, Foam = 1u << 9,
                   EmberTail = 1u << 10, SmokeTail = 1u << 11, BubbleTail = 1u << 12, FoamTail = 1u << 13;
struct Active {
    bt::Blast::Data data;
    unsigned age = 0;
    uint32_t emitted = 0;
    std::optional<Vec3> spray;
};
std::mutex guard;
std::vector<bt::Blast::Data> pending;
std::vector<Active> active;
int dimension = -1;
uint32_t current = 0;

struct Handler final : ll::network::PacketHandlerBase<Handler, bt::Blast, ll::network::PacketSide::Client> {
    void handlePacket(NetworkIdentifier const&, NetEventCallback&, ll::network::PacketSide,
                      bt::Blast const& packet) const {
        if (!packet.data.valid()) return;
        std::lock_guard lock(guard);
        if (pending.size() < maxPending) pending.push_back(packet.data);
    }
};
} // namespace

void clear() {
    std::lock_guard lock(guard);
    pending.clear();
    active.clear();
    dimension = -1;
    current = 0;
}

void tick(Level& level, uint32_t session, unsigned prefs, std::vector<bt::fireview::Lamp>& movingLamps) {
    auto ci = ll::service::getClientInstance();
    auto* player = ci ? ci->getLocalPlayer() : nullptr;
    if (!ci || !player || !session || !clientworld::bound(*player, level, *ci)) return;
    int dim = int(player->getDimensionId());
    auto& region = player->getDimensionBlockSource();
    auto eye = player->getEyePos();

    std::lock_guard lock(guard);
    if (dim != dimension || session != current) {
        active.clear();
        dimension = dim;
        current = session;
    }
    for (auto const& data : pending) {
        if (data.session != session || data.dimension != dim) continue;
        auto delta = Vec3{data.x, data.y, data.z} - eye;
        if (delta.x * delta.x + delta.y * delta.y + delta.z * delta.z > radius * radius) continue;
        if (active.size() >= maxActive) break;
        active.push_back({data, 0, 0});
    }
    pending.clear();
    if (active.empty()) return;

    unsigned budget = particleBudget;
    auto emit = [&](char const* effect, Vec3 const& at) {
        if (!budget) return false;
        --budget;
        static_cast<ILevel&>(level).addParticleEffect(HashedString(effect), at);
        return true;
    };

    for (auto& a : active) {
        auto const& data = a.data;
        Vec3 pos{data.x, data.y, data.z};
        auto delta = pos - eye;
        float distance2 = delta.x * delta.x + delta.y * delta.y + delta.z * delta.z;
        auto at = BlockPos{int(std::floor(data.x)), int(std::floor(data.y)), int(std::floor(data.z))};
        bool loaded = distance2 <= radius * radius && region.hasChunksAt(at, 2, false);
        float lift = data.surface == BlastSurface::Ground ? .06f : 0.f;
        Vec3 center{data.x, data.y + lift, data.z};
        if (loaded && (prefs & visual::light) && a.age < lightTicks)
            movingLamps.push_back({center.x, center.y, center.z, lightLevel});
        if (loaded) {
            int quality = effectiveQuality(prefs, distance2);
            auto once = [&](uint32_t layer, unsigned from, unsigned to, auto&& fn) {
                if (a.age < from || a.age > to || (a.emitted & layer)) return;
                if (fn()) a.emitted |= layer;
            };
            if (data.surface == BlastSurface::Water) {
                // Only raise the spray through contiguous water to an open surface.
                if (!a.spray && a.age <= 2) {
                    for (int dy = 0; dy <= 4 && at.y + dy < region.getMaxHeight(); ++dy) {
                        BlockPos p{at.x, at.y + dy, at.z};
                        auto name = region.getLiquidBlock(p).getTypeName();
                        if (name == "minecraft:water" || name == "minecraft:flowing_water") continue;
                        if (region.getBlock(p).isAir()) a.spray = Vec3{center.x, float(p.y) - .10f, center.z};
                        break;
                    }
                }
                once(Bubble, 0, 3, [&] { return emit("bedrock_throw:blast_bubble", center); });
                if (a.spray) once(Splash, 0, 2, [&] { return emit("bedrock_throw:blast_splash", *a.spray); });
                if (quality >= 1) {
                    if (prefs & visual::smoke)
                        once(Foam, 2, 4, [&] { return emit("bedrock_throw:blast_foam", a.spray.value_or(center)); });
                    if (quality >= 2) {
                        once(BubbleTail, 6, 8,
                             [&] { return emit("bedrock_throw:blast_bubble", center + Vec3{0, .16f, 0}); });
                        if (prefs & visual::smoke)
                            once(FoamTail, 7, 9,
                                 [&] { return emit("bedrock_throw:blast_foam", a.spray.value_or(center) + Vec3{0, .22f, 0}); });
                    }
                }
            } else {
                once(Core, 0, 2, [&] { return emit("bedrock_throw:blast_core", center); });
                once(Fireball, 0, 2, [&] { return emit("bedrock_throw:blast_fireball", center); });
                if (quality >= 1) {
                    once(Wave, 0, 2, [&] {
                        return emit(data.surface == BlastSurface::Ground ? "bedrock_throw:blast_wave_ground"
                                                                         : "bedrock_throw:blast_wave_air",
                                    center);
                    });
                    once(Debris, 1, 3, [&] { return emit("bedrock_throw:blast_debris", center); });
                    if (prefs & visual::smoke) {
                        if (data.surface == BlastSurface::Ground || quality >= 2)
                            once(Dust, 1, 3, [&] { return emit("bedrock_throw:blast_dust", center); });
                        once(Smoke, 2, 4,
                             [&] { return emit("bedrock_throw:blast_smoke", center + Vec3{0, .20f, 0}); });
                    }
                    if (prefs & visual::sparks)
                        once(Ember, 1, 3, [&] { return emit("bedrock_throw:blast_ember", center); });
                    if (quality >= 2) {
                        if (prefs & visual::smoke)
                            once(SmokeTail, 7, 9,
                                 [&] { return emit("bedrock_throw:blast_smoke", center + Vec3{0, .35f, 0}); });
                        if (prefs & visual::sparks)
                            once(EmberTail, 4, 6,
                                 [&] { return emit("bedrock_throw:blast_ember", center + Vec3{0, .15f, 0}); });
                    }
                }
            }
        }
        ++a.age;
    }
    std::erase_if(active, [](Active const& a) { return a.age >= maxAge; });
}
} // namespace bt::blastview
