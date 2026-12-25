// SPDX-License-Identifier: GPL-3.0-only
#include "Blast.h"
#include "Panel.h"
#include "Scope.h"
#include "protocol/Blast.h"
#include "mc/deps/core/math/Vec3.h"
#include "mc/world/actor/player/Player.h"
#include "mc/world/level/BlockPos.h"
#include "mc/world/level/BlockSource.h"
#include "mc/world/level/Level.h"
#include "mc/world/level/block/Block.h"
#include "mc/world/level/dimension/Dimension.h"
#include <cmath>

namespace bt::blast {
namespace {
constexpr float SendRadius = 64.f;
BlockPos blockAt(Vec3 const& pos) {
    return {int(std::floor(pos.x)), int(std::floor(pos.y)), int(std::floor(pos.z))};
}
bool waterAt(BlockSource& region, BlockPos const& pos) {
    auto const& name = region.getLiquidBlock(pos).getTypeName();
    return name == "minecraft:water" || name == "minecraft:flowing_water";
}
BlastSurface surfaceAt(BlockSource& region, Vec3 const& pos) {
    auto at = blockAt(pos);
    if (!region.hasChunksAt(at, 2, false)) return BlastSurface::Air;
    if (waterAt(region, at)) return BlastSurface::Water;
    // Projectiles can stop just above the water surface while still wet.
    if (pos.y - float(at.y) < .35f && waterAt(region, BlockPos{at.x, at.y - 1, at.z})) return BlastSurface::Water;
    // Scan a short support column so impact points at or above a floor are ground.
    for (int depth = 0; depth <= 2; ++depth)
        if (region.isSolidBlockingBlock(BlockPos{at.x, at.y - depth, at.z})) return BlastSurface::Ground;
    return BlastSurface::Air;
}
} // namespace

void emit(Level& level, Dimension& dim, Vec3 const& pos, std::uint64_t scopeId) {
    if (level.isClientSide()) return;
    bt::Blast packet;
    packet.data.session = 1; // Temporarily nonzero for coordinate validation.
    packet.data.dimension = int(dim.getDimensionId());
    packet.data.x = pos.x;
    packet.data.y = pos.y;
    packet.data.z = pos.z;
    if (!packet.data.valid()) return;
    auto& region = dim.getBlockSourceFromMainChunkSource();
    packet.data.surface = surfaceAt(region, pos);

    level.forEachPlayer([&](Player& player) {
        if (int(player.getDimensionId()) != packet.data.dimension ||
            scope::of(player.getOrCreateUniqueID().rawID) != scopeId) return true;
        auto session = panel::sessionOf(player);
        if (!session) return true;
        auto delta = pos - player.getEyePos();
        if (delta.x * delta.x + delta.y * delta.y + delta.z * delta.z > SendRadius * SendRadius) return true;
        packet.data.session = session;
        packet.sendTo(player);
        return true;
    });
}
} // namespace bt::blast
