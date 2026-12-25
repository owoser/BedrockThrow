// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <cstdint>
#include <vector>

class Actor;
class Player;

namespace bt::visibility::packets {

// Game-thread lifecycle. enable() installs the outbound packet hooks and
// returns false when they cannot be installed. disable() uninstalls them and
// restores every hidden pair before clearing the per-observer cache.
bool enable();
void disable();

// Drops all per-observer visibility state. Any still-live hidden pair is
// restored first when the level is available. Hooks stay enabled.
void clear();
// A smoke reset must not reveal active flight actors from another match.
void clearSmoke();
void setFlightHidden(::Player& viewer, ::Actor& target, bool hidden);

// Marks target as hidden (true) or visible (false) for one viewer. Callers
// must pass only tracked, fully smoke-occluded observer/target pairs for
// hidden=true. The pair is rejected when viewer and target are the same actor.
// The cache is keyed by recipient network identifier and sub-client ID.
void setHidden(::Player& viewer, ::Actor& target, bool hidden);

// Removes every hidden mapping for actorId without sending restoration
// packets. Call when the target is removed, despawned or otherwise forgotten.
void forget(std::int64_t actorId);

// Returns the unique IDs of players and mobs natively tracked for viewer,
// including targets currently hidden only at the packet layer. Uses the
// viewer's engine tracking table rather than a level-wide scan and applies no
// 64-block cutoff. Untracked, cross-dimension and self entries are omitted.
std::vector<std::int64_t> tracked(::Player& viewer);

} // namespace bt::visibility::packets
