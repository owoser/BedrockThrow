// SPDX-License-Identifier: MIT
// C11 consumer for the 0.4.0 versioned scope/multi-match table.
#include "bedrock_throw_scope_api.h"
#ifdef _WIN32
#include <windows.h>
#endif

const BtScopeApi* bt_scope_api(void) {
#ifdef _WIN32
    HMODULE module = GetModuleHandleW(L"BedrockThrow.dll");
    if (!module) return NULL;
    GetBedrockThrowScopeApiFn load =
        (GetBedrockThrowScopeApiFn)GetProcAddress(module, "GetBedrockThrowScopeApi");
    const BtScopeApi* api = load ? load() : NULL;
    if (!api || api->api_version != BT_SCOPE_API_VERSION || api->struct_size < sizeof(*api)) return NULL;
    return api;
#else
    return NULL;
#endif
}

int32_t bt_example_create_scope(const BtScopeApi* api, uint64_t* scope_id) {
    if (!api || !scope_id || api->api_version != BT_SCOPE_API_VERSION || api->struct_size < sizeof(*api) ||
        !api->create_scope)
        return BT_INVALID;
    BtScopeRequest request = {sizeof(request), BT_SCOPE_API_VERSION};
    BtScopeCreateResult result = {sizeof(result), BT_SCOPE_API_VERSION, 0};
    int32_t status = api->create_scope(&request, &result);
    if (status == BT_OK) *scope_id = result.scope_id;
    return status;
}

int32_t bt_example_bind_inputs(const BtScopeApi* api, uint64_t scope_id, int64_t player_id, int64_t mob_id,
                               int64_t spectator_id) {
    if (!api || !scope_id || api->api_version != BT_SCOPE_API_VERSION || api->struct_size < sizeof(*api) ||
        !api->bind_player || !api->bind_mob || !api->spectate)
        return BT_INVALID;
    BtScopeActorRequest player = {sizeof(player), BT_SCOPE_API_VERSION, scope_id, player_id};
    BtScopeActorRequest mob = {sizeof(mob), BT_SCOPE_API_VERSION, scope_id, mob_id};
    BtScopeActorRequest spectator = {sizeof(spectator), BT_SCOPE_API_VERSION, scope_id, spectator_id};
    int32_t status = api->bind_player(&player);
    if (status != BT_OK) return status;
    status = api->bind_mob(&mob);
    if (status != BT_OK) return status;
    return api->spectate(&spectator);
}

int32_t bt_example_query_scope_stats(const BtScopeApi* api, uint64_t scope_id, BtScopeCountResult* result) {
    if (!api || !result || api->api_version != BT_SCOPE_API_VERSION ||
        api->struct_size < sizeof(*api) || !api->query_scope_stats)
        return BT_INVALID;
    BtScopeIdRequest request = {sizeof(request), BT_SCOPE_API_VERSION, scope_id};
    result->struct_size = sizeof(*result);
    result->api_version = BT_SCOPE_API_VERSION;
    return api->query_scope_stats(&request, result);
}

int32_t bt_example_destroy_scope(const BtScopeApi* api, uint64_t scope_id) {
    if (!api || !scope_id || api->api_version != BT_SCOPE_API_VERSION || api->struct_size < sizeof(*api) ||
        !api->destroy_scope)
        return BT_INVALID;
    BtScopeIdRequest request = {sizeof(request), BT_SCOPE_API_VERSION, scope_id};
    return api->destroy_scope(&request);
}
