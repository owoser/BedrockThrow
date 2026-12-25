// SPDX-License-Identifier: MIT
// C11. Use bt_scope_api() from scope.c and call on the authoritative game thread.
#include "bedrock_throw_match_api.h"
#include "bedrock_throw_scope_api.h"
#include <stddef.h>
#ifdef _WIN32
#include <windows.h>
#endif

const BtMatchApi* bt_match_api(void) {
#ifdef _WIN32
    HMODULE module = GetModuleHandleW(L"BedrockThrow.dll");
    if (!module) return NULL;
    GetBedrockThrowMatchApiFn load =
        (GetBedrockThrowMatchApiFn)GetProcAddress(module, "GetBedrockThrowMatchApi");
    const BtMatchApi* m = load ? load() : NULL;
    if (m && m->api_version == BT_MATCH_API_VERSION && m->struct_size >= sizeof(*m) &&
        m->manage && m->configure_actor && m->reset_actor && m->status && m->has_item && m->damage_item)
        return m;
#endif
    return NULL;
}

// One fresh room, one player, team 1, hotbar slot 3 (zero-based index 2).
// The caller owns the returned room and must destroy it when the round ends.
int32_t bt_example_start(const BtScopeApi* s, const BtMatchApi* m, int64_t actor, uint64_t* room) {
    if (!room || !s || s->api_version != BT_SCOPE_API_VERSION || s->struct_size < sizeof(*s) ||
        !s->create_scope || !s->bind_player || !s->destroy_scope ||
        !m || m->api_version != BT_MATCH_API_VERSION || m->struct_size < sizeof(*m) ||
        !m->manage || !m->configure_actor || !m->has_item || !m->status) return BT_INVALID;
    BtMatchStatus state = {sizeof(state), BT_MATCH_API_VERSION};
    int32_t rc = m->status(actor, &state);
    if (rc != BT_OK) return rc;
    if (!state.ready || state.busy) return BT_UNAVAILABLE;
    rc = m->has_item("bedrock_throw:m67_frag");
    if (rc != BT_OK) return rc;
    BtScopeRequest req = {sizeof(req), BT_SCOPE_API_VERSION};
    BtScopeCreateResult result = {sizeof(result), BT_SCOPE_API_VERSION};
    rc = s->create_scope(&req, &result);
    if (rc != BT_OK) return rc;
    uint64_t id = result.scope_id;
    BtScopeActorRequest member = {sizeof(member), BT_SCOPE_API_VERSION, id, actor};
    rc = m->manage(id);
    if (rc == BT_OK) rc = s->bind_player(&member);
    if (rc == BT_OK) rc = m->configure_actor(id, actor, 1, BT_CAN_THROW | BT_TARGETABLE, 2);
    if (rc != BT_OK) {
        BtScopeIdRequest cleanup = {sizeof(cleanup), BT_SCOPE_API_VERSION, id};
        s->destroy_scope(&cleanup);
        return rc;
    }
    *room = id;
    return BT_OK;
}
