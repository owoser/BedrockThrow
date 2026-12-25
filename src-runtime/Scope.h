// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <cstdint>

namespace bt::scope {
using Id = std::uint64_t;

struct Stats {
    std::uint64_t scopes = 0;
    std::uint64_t players = 0;
    std::uint64_t mobs = 0;
    std::uint64_t spectators = 0;
};

// All lifecycle operations are authoritative game-thread operations. Scope 0
// is the default world and is always alive. Non-zero scope generations are
// unique for the lifetime of the process and are never reused after destroy.
Id create();
bool destroy(Id id);
Id of(std::int64_t actorId);
bool alive(Id id);
bool bindPlayer(Id id, std::int64_t actorId);
bool bindMob(Id id, std::int64_t actorId);
bool spectate(Id id, std::int64_t actorId);
bool unbind(std::int64_t actorId);
bool spectator(std::int64_t actorId);
void forget(std::int64_t actorId);
void clear();
Stats stats();
} // namespace bt::scope
