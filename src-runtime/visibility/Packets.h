// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <cstdint>
#include <vector>

class Actor;
class Player;

namespace bt::visibility::packets {

// Game-thread lifecycle. enable() installs the outbound packet hooks and
// returns false when they cannot be installed. disable() uninstalls them and
// restores every isolated flight actor before clearing the per-observer cache.
bool enable();
void disable();

// Drops all per-observer flight-actor visibility state. Hooks stay enabled.
void clear();
void setFlightHidden(::Player& viewer, ::Actor& target, bool hidden);

// Removes every flight mapping for actorId without sending restoration
// packets. Call when the target is removed, despawned or otherwise forgotten.
void forget(std::int64_t actorId);

// Returns the unique IDs of actors natively tracked for viewer. Uses the
// viewer's engine tracking table rather than a level-wide scan and applies no
// 64-block cutoff. Untracked, cross-dimension and self entries are omitted.
std::vector<std::int64_t> tracked(::Player& viewer);

} // namespace bt::visibility::packets
