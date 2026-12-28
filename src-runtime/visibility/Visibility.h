// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <cstdint>

class Level;

namespace bt::visibility {
// Game-thread lifecycle for smoke outline occlusion. enable() binds the packet
// layer used for flight-actor isolation; disable() releases it. Scope 0 is the
// default world, non-zero scopes are isolated match tables from bt::scope.
bool enable();
void disable();
void clear();
void forget(std::int64_t actorId);
void tick(::Level& level);
bool hidden(std::int64_t viewerId, std::int64_t targetId);
// Same-scope smoke outline decision. Smoke never hides player or mob actors.
bool outlineHidden(std::int64_t viewerId, std::int64_t targetId);
} // namespace bt::visibility
