// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <cstdint>

class Level;

namespace bt::visibility {
// Game-thread lifecycle for per-observer smoke visibility. enable() binds the
// packets layer; disable() restores and releases it. Scope 0 is the default
// world, non-zero scopes are isolated match tables from bt::scope.
bool enable();
void disable();
void clear();
void forget(std::int64_t actorId);
void tick(::Level& level);
bool hidden(std::int64_t viewerId, std::int64_t targetId);
// Independent outline decision for smokeHideOutlines; does not change entity hiding.
bool outlineHidden(std::int64_t viewerId, std::int64_t targetId);
} // namespace bt::visibility