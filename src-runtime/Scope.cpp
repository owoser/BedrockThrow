// SPDX-License-Identifier: GPL-3.0-only
#include "Scope.h"
#include "../sdk/include/bedrock_throw_match_api.h"
#include "../sdk/include/bedrock_throw_scope_api.h"
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <mutex>
#include <unordered_map>

#ifndef BT_SCOPE_UNIT_TEST
#include "Smoke.h"
#include "visibility/Visibility.h"
#endif

namespace bt::scope {
namespace {
enum class Role : std::uint8_t { Player = 1, Mob = 2, Spectator = 3 };

struct Binding {
    Id scope = 0;
    Role role = Role::Player;
    unsigned team{}, flags{};
    int slot = -1;
    std::uint64_t spent{};
};

struct State {
    std::mutex guard;
    std::unordered_map<Id, std::uint8_t> scopes;
    std::unordered_map<std::int64_t, Binding> actors;
    Id generation = 0;
};

State& state() {
    static State value;
    return value;
}

bool validActor(std::int64_t actorId) noexcept { return actorId != 0 && actorId != -1; }

bool bindRole(State& s, Id id, std::int64_t actorId, Role role) {
    if (!id || !validActor(actorId)) return false;
    std::lock_guard lock(s.guard);
    if (!s.scopes.contains(id) || s.actors.contains(actorId)) return false;
    s.actors.emplace(actorId, Binding{id, role});
    return true;
}
} // namespace

Id create() {
    auto& s = state();
    std::lock_guard lock(s.guard);
    for (std::size_t attempt = 0; attempt < std::numeric_limits<Id>::max(); ++attempt) {
        ++s.generation;
        if (!s.generation) continue;
        if (!s.scopes.contains(s.generation)) {
            s.scopes.emplace(s.generation, 0);
            return s.generation;
        }
    }
    return 0;
}

bool manage(Id id) {
    auto& s = state();
    std::lock_guard lock(s.guard);
    auto it = s.scopes.find(id);
    if (!id || it == s.scopes.end()) return false;
    if (it->second) return true;
    // Changing policy on a populated room would reinterpret in-flight payloads.
    for (auto const& [actor, binding] : s.actors)
        if (binding.scope == id) return false;
    it->second = 1;
    return true;
}

bool managed(Id id) {
    if (!id) return false;
    auto& s = state();
    std::lock_guard lock(s.guard);
    auto it = s.scopes.find(id);
    return it != s.scopes.end() && it->second;
}

bool configure(Id id, std::int64_t actor, unsigned team, unsigned flags, int slot) {
    if (!managed(id) || slot < 0 || slot > 8 ||
        (flags & ~(BT_CAN_THROW | BT_TARGETABLE | BT_FRIENDLY_FIRE))) return false;
    auto& s = state();
    std::lock_guard lock(s.guard);
    auto it = s.actors.find(actor);
    if (it == s.actors.end() || it->second.scope != id || it->second.role == Role::Spectator) return false;
    auto& b = it->second;
    b.team = team;
    b.flags = flags;
    b.slot = slot;
    return true;
}

bool mayThrow(Id id, std::int64_t actor, int slot) {
    if (!id) return of(actor) == 0;
    auto& s = state();
    std::lock_guard lock(s.guard);
    auto it = s.actors.find(actor);
    if (it == s.actors.end() || it->second.scope != id || it->second.role != Role::Player) return false;
    auto const& b = it->second;
    return !s.scopes.at(id) || ((b.flags & BT_CAN_THROW) && b.slot == slot);
}

bool mayAffect(Id id, std::int64_t owner, std::int64_t target, bool* ally) {
    if (ally) *ally = false;
    auto& s = state();
    std::lock_guard lock(s.guard);
    auto t = s.actors.find(target);
    if (!id) return t == s.actors.end();
    if (t == s.actors.end() || t->second.scope != id || t->second.role == Role::Spectator) return false;
    if (!s.scopes.at(id)) return true;
    auto from = s.actors.find(owner);
    if (from == s.actors.end() || from->second.scope != id || !(t->second.flags & BT_TARGETABLE)) return false;
    auto const& b = from->second;
    bool const teammate = owner != target && b.team && b.team == t->second.team;
    if (ally) *ally = teammate;
    return !teammate || (b.flags & BT_FRIENDLY_FIRE);
}

std::uint64_t consumption(std::int64_t actor, bool commit) {
    auto& s = state();
    std::lock_guard lock(s.guard);
    auto it = s.actors.find(actor);
    if (it == s.actors.end()) return 0;
    if (commit) ++it->second.spent;
    return it->second.spent;
}

bool destroy(Id id) {
    if (!id) return false;
    auto& s = state();
    std::lock_guard lock(s.guard);
    if (!s.scopes.erase(id)) return false;
    for (auto it = s.actors.begin(); it != s.actors.end();) {
        if (it->second.scope == id)
            it = s.actors.erase(it);
        else
            ++it;
    }
    return true;
}

Id of(std::int64_t actorId) {
    if (!validActor(actorId)) return 0;
    auto& s = state();
    std::lock_guard lock(s.guard);
    auto it = s.actors.find(actorId);
    return it == s.actors.end() ? 0 : it->second.scope;
}

bool alive(Id id) {
    if (!id) return true;
    auto& s = state();
    std::lock_guard lock(s.guard);
    return s.scopes.contains(id);
}

bool bindPlayer(Id id, std::int64_t actorId) { return bindRole(state(), id, actorId, Role::Player); }

bool bindMob(Id id, std::int64_t actorId) { return bindRole(state(), id, actorId, Role::Mob); }

bool spectate(Id id, std::int64_t actorId) { return bindRole(state(), id, actorId, Role::Spectator); }

bool unbind(std::int64_t actorId) {
    if (!validActor(actorId)) return false;
    auto& s = state();
    std::lock_guard lock(s.guard);
    return s.actors.erase(actorId) != 0;
}

bool spectator(std::int64_t actorId) {
    if (!validActor(actorId)) return false;
    auto& s = state();
    std::lock_guard lock(s.guard);
    auto it = s.actors.find(actorId);
    return it != s.actors.end() && it->second.role == Role::Spectator;
}

void forget(std::int64_t actorId) {
    if (!validActor(actorId)) return;
    auto& s = state();
    std::lock_guard lock(s.guard);
    s.actors.erase(actorId);
}

void clear() {
    auto& s = state();
    std::lock_guard lock(s.guard);
    s.scopes.clear();
    s.actors.clear();
}

Stats stats() {
    Stats result;
    std::unordered_map<Id, ScopeStats> byScope;
    {
        auto& s = state();
        std::lock_guard lock(s.guard);
        result.scopes = s.scopes.size();
        byScope.emplace(0, ScopeStats{0});
        for (auto const& [scopeId, unused] : s.scopes) {
            (void)unused;
            byScope.emplace(scopeId, ScopeStats{scopeId});
        }
        for (auto const& [actor, binding] : s.actors) {
            (void)actor;
            auto& entry = byScope.try_emplace(binding.scope, ScopeStats{binding.scope}).first->second;
            switch (binding.role) {
            case Role::Player:
                ++entry.players;
                ++result.players;
                break;
            case Role::Mob:
                ++entry.mobs;
                ++result.mobs;
                break;
            case Role::Spectator:
                ++entry.spectators;
                ++result.spectators;
                break;
            }
        }
    }
    result.byScope.reserve(byScope.size());
    for (auto& [scopeId, entry] : byScope) {
        entry.activeSmoke = bt::smoke::scopeSize(scopeId);
        result.activeSmoke += entry.activeSmoke;
        result.byScope.push_back(entry);
    }
    std::sort(result.byScope.begin(), result.byScope.end(),
              [](ScopeStats const& a, ScopeStats const& b) { return a.scopeId < b.scopeId; });
    return result;
}

bool scopeStats(Id id, ScopeStats& out) {
    if (!alive(id)) return false;
    auto const snapshot = stats();
    for (auto const& entry : snapshot.byScope) {
        if (entry.scopeId != id) continue;
        out = entry;
        return true;
    }
    out = ScopeStats{id};
    return true;
}
} // namespace bt::scope

namespace {
template <class T>
bool validHeader(T const* value) {
    return value && value->api_version == BT_SCOPE_API_VERSION && value->struct_size >= sizeof(T);
}

bool validActorId(std::int64_t actorId) noexcept { return actorId != 0 && actorId != -1; }

bool finite3(float const value[3]) noexcept {
    return std::isfinite(value[0]) && std::isfinite(value[1]) && std::isfinite(value[2]);
}

bool withinWorld(float const value[3]) noexcept {
    return std::abs(value[0]) <= 30'000'000.f && std::abs(value[2]) <= 30'000'000.f &&
           std::abs(value[1]) <= 4096.f;
}

bool validSegment(float const from[3], float const to[3]) noexcept {
    if (!finite3(from) || !finite3(to) || !withinWorld(from) || !withinWorld(to)) return false;
    float const dx = to[0] - from[0];
    float const dy = to[1] - from[1];
    float const dz = to[2] - from[2];
    float const squared = dx * dx + dy * dy + dz * dz;
    return std::isfinite(squared) && squared >= 1.e-8f;
}

int32_t BT_CALL createScope(BtScopeRequest const* request, BtScopeCreateResult* result) {
    if (!validHeader(request) || !validHeader(result)) return BT_INVALID;
    auto id = bt::scope::create();
    if (!id) return BT_CAPACITY;
    result->scope_id = id;
    return BT_OK;
}

int32_t BT_CALL destroyScope(BtScopeIdRequest const* request) {
    if (!validHeader(request) || !request->scope_id) return BT_INVALID;
    return bt::scope::destroy(request->scope_id) ? BT_OK : BT_NOT_FOUND;
}

int32_t bindActor(BtScopeActorRequest const* request, bool mob, bool spectator) {
    if (!validHeader(request) || !request->scope_id || !validActorId(request->actor_id)) return BT_INVALID;
    if (!bt::scope::alive(request->scope_id)) return BT_NOT_FOUND;
    bool bound = spectator ? bt::scope::spectate(request->scope_id, request->actor_id)
                           : mob ? bt::scope::bindMob(request->scope_id, request->actor_id)
                                 : bt::scope::bindPlayer(request->scope_id, request->actor_id);
    return bound ? BT_OK : BT_DUPLICATE;
}

int32_t BT_CALL bindPlayer(BtScopeActorRequest const* request) { return bindActor(request, false, false); }

int32_t BT_CALL bindMob(BtScopeActorRequest const* request) { return bindActor(request, true, false); }

int32_t BT_CALL spectate(BtScopeActorRequest const* request) { return bindActor(request, false, true); }

int32_t BT_CALL unbind(BtScopeUnbindRequest const* request) {
    if (!validHeader(request) || !validActorId(request->actor_id)) return BT_INVALID;
    return bt::scope::unbind(request->actor_id) ? BT_OK : BT_NOT_FOUND;
}

int32_t BT_CALL stats(BtScopeRequest const* request, BtScopeStats* result) {
    if (!validHeader(request) || !validHeader(result)) return BT_INVALID;
    auto const current = bt::scope::stats();
    result->scopes = current.scopes;
    result->players = current.players;
    result->mobs = current.mobs;
    result->spectators = current.spectators;
    result->active_smoke = current.activeSmoke;
    return BT_OK;
}

int32_t BT_CALL queryScopeStats(BtScopeIdRequest const* request, BtScopeCountResult* result) {
    if (!validHeader(request) || !validHeader(result)) return BT_INVALID;
    bt::scope::ScopeStats current;
    if (!bt::scope::scopeStats(request->scope_id, current)) return BT_NOT_FOUND;
    result->scope_id = current.scopeId;
    result->players = current.players;
    result->mobs = current.mobs;
    result->spectators = current.spectators;
    result->active_smoke = current.activeSmoke;
    return BT_OK;
}

int32_t BT_CALL querySmokeLine(BtScopeSmokeLineRequest const* request, BtScopeSmokeLineResult* result) {
    if (!validHeader(request) || !validHeader(result) || request->dimension < 0 ||
        !validSegment(request->from, request->to) || !std::isfinite(request->min_thickness) ||
        request->min_thickness < 0.f)
        return BT_INVALID;
    if (request->scope_id && !bt::scope::alive(request->scope_id)) return BT_NOT_FOUND;
    Vec3 from{request->from[0], request->from[1], request->from[2]};
    Vec3 to{request->to[0], request->to[1], request->to[2]};
    float const thickness = bt::smoke::thickness(request->dimension, from, to, request->scope_id);
    if (!std::isfinite(thickness) || thickness < 0.f) return BT_UNAVAILABLE;
    float const threshold = request->min_thickness > 0.f ? request->min_thickness : 1.f;
    result->thickness = thickness;
    result->occluded = thickness >= threshold ? 1 : 0;
    result->reserved[0] = result->reserved[1] = result->reserved[2] = 0;
    return BT_OK;
}

int32_t queryVisibility(BtScopeVisibilityRequest const* request, BtScopeVisibilityResult* result) {
    if (!validHeader(request) || !validHeader(result) || !validActorId(request->viewer_id) ||
        !validActorId(request->target_id))
        return BT_INVALID;
    bool hidden = false;
    bool outlineHidden = false;
    if (bt::scope::of(request->viewer_id) != bt::scope::of(request->target_id)) {
        // A cross-match viewer must never learn whether the target is present,
        // and the target outline is hidden even when no smoke is active.
        hidden = true;
        outlineHidden = true;
    } else if (request->viewer_id != request->target_id) {
        hidden = bt::visibility::hidden(request->viewer_id, request->target_id);
        outlineHidden = bt::visibility::outlineHidden(request->viewer_id, request->target_id);
    }
    result->hidden = hidden ? 1 : 0;
    result->outline_visible = outlineHidden ? 0 : 1;
    result->reserved[0] = result->reserved[1] = 0;
    return BT_OK;
}

int32_t BT_CALL queryHidden(BtScopeVisibilityRequest const* request, BtScopeVisibilityResult* result) {
    return queryVisibility(request, result);
}

int32_t BT_CALL queryOutline(BtScopeVisibilityRequest const* request, BtScopeVisibilityResult* result) {
    return queryVisibility(request, result);
}

constexpr BtScopeApi api{sizeof(BtScopeApi),
                         BT_SCOPE_API_VERSION,
                         createScope,
                         destroyScope,
                         bindPlayer,
                         bindMob,
                         spectate,
                         unbind,
                         stats,
                         querySmokeLine,
                         queryHidden,
                         queryOutline,
                         queryScopeStats};
} // namespace

#ifdef _WIN32
extern "C" __declspec(dllexport) BtScopeApi const* BT_CALL GetBedrockThrowScopeApi() { return &api; }
#else
extern "C" BtScopeApi const* BT_CALL GetBedrockThrowScopeApi() { return &api; }
#endif
