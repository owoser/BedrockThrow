// SPDX-License-Identifier: GPL-3.0-only
#define BT_SCOPE_UNIT_TEST
#include "../../sdk/include/bedrock_throw_scope_api.h"
#include <cassert>
#include <cmath>
#include <cstdint>
#include <cstdio>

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
} // namespace test_state

namespace bt::smoke {
inline float thickness(int, Vec3 const&, Vec3 const&, std::uint64_t scopeId) {
    ++test_state::thicknessCalls;
    test_state::thicknessScope = scopeId;
    return test_state::thicknessValue;
}
} // namespace bt::smoke

namespace bt::visibility {
inline bool hidden(std::int64_t viewerId, std::int64_t targetId) {
    ++test_state::hiddenCalls;
    test_state::hiddenViewer = viewerId;
    test_state::hiddenTarget = targetId;
    return test_state::hiddenValue;
}
} // namespace bt::visibility

#include "../../src-runtime/Scope.cpp"

namespace {
template <class T>
void initHeader(T& value) {
    value.struct_size = sizeof(value);
    value.api_version = BT_SCOPE_API_VERSION;
}
} // namespace

int main() {
    static_assert(sizeof(BtScopeApi) == 88);
    static_assert(sizeof(BtScopeSmokeLineRequest) == 56);
    static_assert(sizeof(BtScopeSmokeLineResult) == 16);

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
    assert(fourth && fourth != first && fourth != second && fourth != third);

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
    auto counted = bt::scope::stats();
    assert(counted.scopes == 1 && counted.players == 1 && counted.mobs == 1 && counted.spectators == 1);
    assert(!bt::scope::spectate(fourth, 77));

    bt::scope::forget(-212);
    assert(bt::scope::of(-212) == 0);
    assert(bt::scope::unbind(44) && !bt::scope::unbind(44));
    assert(bt::scope::destroy(fourth));
    assert(bt::scope::of(77) == 0 && !bt::scope::spectator(77));
    assert(bt::scope::stats().scopes == 0);

    const BtScopeApi* api = GetBedrockThrowScopeApi();
    assert(api && api->struct_size == sizeof(BtScopeApi) && api->api_version == BT_SCOPE_API_VERSION);
    assert(api->create_scope && api->destroy_scope && api->bind_player && api->bind_mob && api->spectate &&
           api->unbind && api->stats && api->query_smoke_line && api->query_hidden && api->query_outline);

    BtScopeRequest request{};
    initHeader(request);
    BtScopeCreateResult created{};
    initHeader(created);
    assert(api->create_scope(&request, &created) == BT_OK && created.scope_id);
    auto scopeId = created.scope_id;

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
    actor.actor_id = -1;
    assert(api->bind_player(&actor) == BT_INVALID);

    BtScopeStats stats{};
    initHeader(stats);
    assert(api->stats(&request, &stats) == BT_OK);
    assert(stats.scopes == 1 && stats.players == 1 && stats.mobs == 1 && stats.spectators == 1);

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

    test_state::hiddenValue = true;
    BtScopeVisibilityRequest visibility{};
    initHeader(visibility);
    visibility.viewer_id = 701;
    visibility.target_id = 702;
    BtScopeVisibilityResult visibilityResult{};
    initHeader(visibilityResult);
    assert(api->query_hidden(&visibility, &visibilityResult) == BT_OK);
    assert(visibilityResult.hidden == 1 && visibilityResult.outline_visible == 0);
    assert(test_state::hiddenViewer == 701 && test_state::hiddenTarget == 702);
    assert(api->query_outline(&visibility, &visibilityResult) == BT_OK);
    assert(visibilityResult.hidden == 1 && visibilityResult.outline_visible == 0);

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
    assert(api->query_smoke_line(&line, &lineResult) == BT_NOT_FOUND);

    std::puts("PASS: scope generations, roles, lifecycle, smoke line and visibility ABI");
    return 0;
}
