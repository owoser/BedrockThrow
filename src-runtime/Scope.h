// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <cstdint>
#include <vector>

namespace bt::scope {
using Id = std::uint64_t;

struct ScopeStats {
    Id scopeId = 0;
    std::uint64_t players = 0;
    std::uint64_t mobs = 0;
    std::uint64_t spectators = 0;
    std::uint64_t activeSmoke = 0;
};

struct Stats {
    std::uint64_t scopes = 0;
    std::uint64_t players = 0;
    std::uint64_t mobs = 0;
    std::uint64_t spectators = 0;
    std::uint64_t activeSmoke = 0;
    std::vector<ScopeStats> byScope;
};

// All lifecycle operations are authoritative game-thread operations. Scope 0
// is the default world and is always alive. Non-zero scope generations are
// unique for the lifetime of the process and are never reused after destroy.
Id create();
bool manage(Id);
bool managed(Id);
bool configure(Id, std::int64_t actor, unsigned team, unsigned flags, int slot);
bool mayThrow(Id, std::int64_t actor, int slot);
bool mayAffect(Id, std::int64_t owner, std::int64_t target, bool* ally = nullptr);
std::uint64_t consumption(std::int64_t actor, bool commit);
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
bool scopeStats(Id id, ScopeStats& out);
} // namespace bt::scope
