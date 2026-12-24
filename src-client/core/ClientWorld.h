// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "mc/client/game/ClientInstance.h"
#include "mc/client/multiplayer/ClientLevel.h"
#include "mc/world/actor/player/Player.h"
#include "mc/world/level/Level.h"
#include "mc/world/level/dimension/Dimension.h"

namespace bt::clientworld {

// Client actors keep Actor::mLevel empty; never use Actor::getLevel() here.
inline bool playerReady(Player const& player) noexcept {
    return player.mInitialized && player.mAdded && !player.mRemoved;
}

inline Level* clientLevel(IClientInstance& client) noexcept {
    auto* level = client.getLevel();
    return level ? static_cast<Level*>(level) : nullptr;
}

inline bool usable(Player const& player, Level& level) {
    if (!level.isClientSide() || !playerReady(player)) return false;
    return bool(level.getDimension(player.getDimensionId()).lock());
}

inline bool bound(Player const& player, Level& level, IClientInstance& client) {
    auto* current = clientLevel(client);
    return current && current == &level && usable(player, level);
}

inline bool usable(Player const& player, IClientInstance& client) {
    auto* current = clientLevel(client);
    return current && usable(player, *current);
}

} // namespace bt::clientworld
