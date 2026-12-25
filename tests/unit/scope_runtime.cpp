// SPDX-License-Identifier: GPL-3.0-only
#define BT_SCOPE_UNIT_TEST
#include "../../sdk/include/bedrock_throw_scope_api.h"
#include <cassert>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <unordered_map>

struct Vec3 {
    float x = 0.f, y = 0.f, z = 0.f;
};

namespace test_state {
inline std::uint64_t thicknessScope = ~std::uint64_t{0};
inline int thicknessCalls = 0;
inline float thicknessValue = 0.f;
inline std::int64_t hiddenViewer = 0;
inline std::int64_t hiddenTarget = 0;
inline bool hiddenValue = false;
inline int hiddenCalls = 0;
inline std::int64_t outlineViewer = 0;
inline std::int64_t outlineTarget = 0;
inline bool outlineValue = false;
inline int outlineCalls = 0;
inline std::unordered_map<std::uint64_t, std::size_t> smokeCounts;
} // namespace test_state

namespace bt::smoke {
inline float thickness(int, Vec3 const&, Vec3 const&, std::uint64_t scopeId) {
    ++test_state::thicknessCalls;
    test_state::thicknessScope = scopeId;
    return test_state::thicknessValue;
}
inline std::size_t scopeSize(std::uint64_t scopeId) {
    auto it = test_state::smokeCounts.find(scopeId);
    return it == test_state::smokeCounts.end() ? 0 : it->second;
}
} // namespace bt::smoke

namespace bt::visibility {
inline bool hidden(std::int64_t viewerId, std::int64_t targetId) {
    ++test_state::hiddenCalls;
    test_state::hiddenViewer = viewerId;
    test_state::hiddenTarget = targetId;
    return test_state::hiddenValue;
}
inline bool outlineHidden(std::int64_t viewerId, std::int64_t targetId) {
    ++test_state::outlineCalls;
    test_state::outlineViewer = viewerId;
    test_state::outlineTarget = targetId;
    return test_state::outlineValue;
}
} // namespace bt::visibility

#include "../../src-runtime/Scope.cpp"

namespace {
template <class T>
void initHeader(T& value) {
    value.struct_size = sizeof(value);
    value.api_version = BT_SCOPE_API_VERSION;
}

bt::scope::ScopeStats const& entryFor(bt::scope::Stats const& stats, std::uint64_t scopeId) {
    for (auto const& entry : stats.byScope)
        if (entry.scopeId == scopeId) return entry;
    assert(false);
    return stats.byScope.front();
}
} // namespace

int main() {
    static_assert(sizeof(BtScopeApi) == 96);
    static_assert(sizeof(BtScopeStats) == 48);
    static_assert(sizeof(BtScopeCountResult) == 48);
    static_assert(sizeof(BtScopeSmokeLineRequest) == 56);
    static_assert(sizeof(BtScopeSmokeLineResult) == 16);

    test_state::smokeCounts.clear();
    bt::scope::clear();
    assert(bt::scope::alive(0));
    assert(!bt::scope::alive(1));
    assert(!bt::scope::destroy(0));
    auto first = bt::scope::create();
    auto second = bt::scope::create();
    assert(first && second && first != second);
    assert(bt::scope::alive(first) && bt::scope::alive(second));
    assert(bt::scope::destroy(first) && !bt::scope::alive(first));
    auto third = bt::scope::create();
    assert(third && third != first && third != second);
    bt::scope::clear();
    assert(!bt::scope::alive(second) && !bt::scope::alive(third));
    auto fourth = bt::scope::create();
    auto fifth = bt::scope::create();
    assert(fourth && fifth && fourth != first && fourth != second && fourth != third);

    assert(!bt::scope::bindPlayer(fourth, 0));
    assert(!bt::scope::bindPlayer(fourth, -1));
    assert(!bt::scope::bindMob(0, 10));
    assert(bt::scope::bindPlayer(fourth, -212));
    assert(!bt::scope::bindMob(fourth, -212));
    assert(bt::scope::of(-212) == fourth);
    assert(!bt::scope::spectator(-212));
    assert(bt::scope::bindMob(fourth, 44));
    assert(bt::scope::spectate(fourth, 77));
    assert(bt::scope::spectator(77) && bt::scope::of(77) == fourth);
    assert(!bt::scope::spectate(fourth, 77));
    assert(bt::scope::bindPlayer(fifth, 88));
    assert(bt::scope::bindMob(fifth, 99));

    test_state::smokeCounts[0] = 3;
    test_state::smokeCounts[fourth] = 2;
    test_state::smokeCounts[fifth] = 1;
    auto counted = bt::scope::stats();
    assert(counted.scopes == 2 && counted.players == 2 && counted.mobs == 2 && counted.spectators == 1);
    assert(counted.activeSmoke == 6 && counted.byScope.size() == 3);
    assert(counted.byScope[0].scopeId == 0 && counted.byScope[0].activeSmoke == 3);
    auto const& firstCount = entryFor(counted, fourth);
    assert(firstCount.players == 1 && firstCount.mobs == 1 && firstCount.spectators == 1 &&
           firstCount.activeSmoke == 2);
    auto const& secondCount = entryFor(counted, fifth);
    assert(secondCount.players == 1 && secondCount.mobs == 1 && secondCount.spectators == 0 &&
           secondCount.activeSmoke == 1);
    bt::scope::ScopeStats selected{};
    assert(bt::scope::scopeStats(fourth, selected) && selected.spectators == 1 && selected.activeSmoke == 2);
    assert(!bt::scope::scopeStats(9999, selected));

    bt::scope::forget(-212);
    assert(bt::scope::of(-212) == 0);
    assert(bt::scope::unbind(44) && !bt::scope::unbind(44));
    assert(bt::scope::destroy(fourth));
    assert(bt::scope::of(77) == 0 && !bt::scope::spectator(77));
    assert(bt::scope::destroy(fifth) && bt::scope::stats().scopes == 0);

    const BtScopeApi* api = GetBedrockThrowScopeApi();
    assert(api && api->struct_size == sizeof(BtScopeApi) && api->api_version == BT_SCOPE_API_VERSION);
    assert(api->create_scope && api->destroy_scope && api->bind_player && api->bind_mob && api->spectate &&
           api->unbind && api->stats && api->query_smoke_line && api->query_hidden && api->query_outline &&
           api->query_scope_stats);

    BtScopeRequest request{};
    initHeader(request);
    BtScopeCreateResult created{};
    initHeader(created);
    assert(api->create_scope(&request, &created) == BT_OK && created.scope_id);
    auto scopeId = created.scope_id;
    BtScopeCreateResult otherCreated{};
    initHeader(otherCreated);
    assert(api->create_scope(&request, &otherCreated) == BT_OK && otherCreated.scope_id != scopeId);
    auto otherScope = otherCreated.scope_id;

    BtScopeActorRequest actor{};
    initHeader(actor);
    actor.scope_id = scopeId;
    actor.actor_id = -501;
    assert(api->bind_player(&actor) == BT_OK);
    assert(api->bind_player(&actor) == BT_DUPLICATE);
    actor.actor_id = 502;
    assert(api->bind_mob(&actor) == BT_OK);
    actor.actor_id = 503;
    assert(api->spectate(&actor) == BT_OK);
    actor.actor_id = 602;
    actor.scope_id = otherScope;
    assert(api->bind_player(&actor) == BT_OK);
    actor.actor_id = -1;
    assert(api->bind_player(&actor) == BT_INVALID);

    test_state::smokeCounts.clear();
    test_state::smokeCounts[scopeId] = 4;
    test_state::smokeCounts[otherScope] = 1;
    BtScopeStats stats{};
    initHeader(stats);
    assert(api->stats(&request, &stats) == BT_OK);
    assert(stats.scopes == 2 && stats.players == 2 && stats.mobs == 1 && stats.spectators == 1 &&
           stats.active_smoke == 5);

    BtScopeIdRequest countRequest{};
    initHeader(countRequest);
    countRequest.scope_id = scopeId;
    BtScopeCountResult count{};
    initHeader(count);
    assert(api->query_scope_stats(&countRequest, &count) == BT_OK);
    assert(count.scope_id == scopeId && count.players == 1 && count.mobs == 1 && count.spectators == 1 &&
           count.active_smoke == 4);
    countRequest.scope_id = otherScope;
    assert(api->query_scope_stats(&countRequest, &count) == BT_OK);
    assert(count.scope_id == otherScope && count.players == 1 && count.mobs == 0 && count.spectators == 0 &&
           count.active_smoke == 1);

    test_state::thicknessValue = 1.5f;
    BtScopeSmokeLineRequest line{};
    initHeader(line);
    line.scope_id = scopeId;
    line.from[0] = 0.f;
    line.from[1] = 1.f;
    line.from[2] = 0.f;
    line.to[0] = 2.f;
    line.to[1] = 1.f;
    line.to[2] = 0.f;
    BtScopeSmokeLineResult lineResult{};
    initHeader(lineResult);
    assert(api->query_smoke_line(&line, &lineResult) == BT_OK);
    assert(test_state::thicknessScope == scopeId && lineResult.occluded == 1 &&
           std::abs(lineResult.thickness - 1.5f) < 1.e-6f);
    line.min_thickness = 2.f;
    assert(api->query_smoke_line(&line, &lineResult) == BT_OK && lineResult.occluded == 0);

    BtScopeVisibilityRequest visibility{};
    initHeader(visibility);
    visibility.viewer_id = -501;
    visibility.target_id = 502;
    BtScopeVisibilityResult visibilityResult{};
    initHeader(visibilityResult);
    test_state::hiddenValue = true;
    test_state::outlineValue = false;
    auto hiddenCalls = test_state::hiddenCalls;
    auto outlineCalls = test_state::outlineCalls;
    assert(api->query_hidden(&visibility, &visibilityResult) == BT_OK);
    assert(visibilityResult.hidden == 1 && visibilityResult.outline_visible == 1);
    assert(test_state::hiddenCalls == hiddenCalls + 1 && test_state::outlineCalls == outlineCalls + 1);
    assert(test_state::hiddenViewer == -501 && test_state::hiddenTarget == 502);
    assert(test_state::outlineViewer == -501 && test_state::outlineTarget == 502);

    test_state::hiddenValue = false;
    test_state::outlineValue = true;
    assert(api->query_outline(&visibility, &visibilityResult) == BT_OK);
    assert(visibilityResult.hidden == 0 && visibilityResult.outline_visible == 0);

    // Cross-match lookup reveals neither entity visibility nor outline state.
    visibility.target_id = 602;
    hiddenCalls = test_state::hiddenCalls;
    outlineCalls = test_state::outlineCalls;
    assert(api->query_outline(&visibility, &visibilityResult) == BT_OK);
    assert(visibilityResult.hidden == 1 && visibilityResult.outline_visible == 0);
    assert(test_state::hiddenCalls == hiddenCalls && test_state::outlineCalls == outlineCalls);
    assert(api->query_hidden(&visibility, &visibilityResult) == BT_OK);
    assert(visibilityResult.hidden == 1 && visibilityResult.outline_visible == 0);

    visibility.target_id = visibility.viewer_id;
    assert(api->query_hidden(&visibility, &visibilityResult) == BT_OK);
    assert(visibilityResult.hidden == 0 && visibilityResult.outline_visible == 1);

    BtScopeUnbindRequest unbindRequest{};
    initHeader(unbindRequest);
    unbindRequest.actor_id = -501;
    assert(api->unbind(&unbindRequest) == BT_OK);
    assert(api->unbind(&unbindRequest) == BT_NOT_FOUND);

    BtScopeIdRequest destroyRequest{};
    initHeader(destroyRequest);
    destroyRequest.scope_id = scopeId;
    assert(api->destroy_scope(&destroyRequest) == BT_OK);
    assert(api->destroy_scope(&destroyRequest) == BT_NOT_FOUND);
    countRequest.scope_id = scopeId;
    assert(api->query_scope_stats(&countRequest, &count) == BT_NOT_FOUND);
    assert(api->query_smoke_line(&line, &lineResult) == BT_NOT_FOUND);

    auto const ordinary = bt::scope::create();
    assert(bt::scope::bindPlayer(ordinary, 10100));
    assert(!bt::scope::manage(ordinary) && bt::scope::mayThrow(ordinary, 10100, 0));
    assert(bt::scope::destroy(ordinary));
    assert(!bt::scope::manage(0));
    auto const arena = bt::scope::create();
    assert(bt::scope::manage(arena));
    assert(bt::scope::bindPlayer(arena, 10101));
    assert(bt::scope::bindPlayer(arena, 10102));
    assert(!bt::scope::mayThrow(arena, 10101, 2));
    assert(bt::scope::configure(arena, 10101, 1, BT_CAN_THROW, 2));
    assert(bt::scope::mayThrow(arena, 10101, 2));
    assert(!bt::scope::mayThrow(arena, 10101, 1));
    assert(!bt::scope::mayAffect(arena, 10101, 10102));
    assert(!bt::scope::mayAffect(0, 777, 10102));
    assert(bt::scope::configure(arena, 10102, 1, BT_TARGETABLE, 2));
    assert(!bt::scope::mayAffect(arena, 10101, 10102));
    assert(!bt::scope::configure(arena, 10101, 1, 8, 2));
    assert(!bt::scope::configure(arena, 10101, 1, BT_CAN_THROW, 9));
    assert(bt::scope::spectate(arena, 10103));
    assert(!bt::scope::configure(arena, 10103, 1, BT_TARGETABLE, 2));
    assert(!bt::scope::mayAffect(arena, 10101, 10103));
    assert(bt::scope::configure(arena, 10101, 1, BT_CAN_THROW | BT_FRIENDLY_FIRE, 2));
    bool ally = false;
    assert(bt::scope::mayAffect(arena, 10101, 10102, &ally) && ally);
    assert(bt::scope::configure(arena, 10101, 0, BT_CAN_THROW | BT_TARGETABLE, 2));
    assert(bt::scope::mayAffect(arena, 10101, 10102, &ally) && !ally);
    assert(bt::scope::mayAffect(arena, 10101, 10101, &ally) && !ally);
    assert(bt::scope::configure(arena, 10101, 1, BT_CAN_THROW, 2));
    assert(bt::scope::configure(arena, 10102, 2, BT_TARGETABLE, 2));
    assert(bt::scope::mayAffect(arena, 10101, 10102));
    assert(bt::scope::consumption(10101, true) == 1);
    assert(bt::scope::consumption(10101, false) == 1);
    assert(bt::scope::configure(arena, 10101, 1, 0, 2));
    assert(!bt::scope::mayThrow(arena, 10101, 2));
    assert(bt::scope::mayAffect(arena, 10101, 10102)); // Released before death.
    assert(bt::scope::unbind(10101));
    assert(!bt::scope::mayAffect(arena, 10101, 10102));
    assert(bt::scope::destroy(arena));
    assert(!bt::scope::mayAffect(arena, 10101, 10102));

    std::puts("PASS: scope generations, per-scope stats, smoke line and independent visibility ABI");
    return 0;
}
