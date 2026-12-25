// SPDX-License-Identifier: MIT
#include "../../sdk/examples/match.c"
#include <assert.h>

_Static_assert(BT_MATCH_API_VERSION == 1, "match API v1");
_Static_assert(sizeof(BtMatchApi) == 56 && sizeof(BtMatchStatus) == 24, "Windows x64 layout");
_Static_assert(offsetof(BtMatchStatus, consumed) == 8 && offsetof(BtMatchStatus, busy) == 17, "status fields");
_Static_assert(offsetof(BtMatchApi, damage_item) == 48, "match table tail");

static int calls;
static int32_t BT_CALL ready(int64_t actor, BtMatchStatus* out) {
    assert(actor == 99 && out->struct_size == 24 && out->api_version == 1);
    out->ready = 1;
    return BT_OK;
}
static int32_t BT_CALL item(const char* id) { return id ? BT_OK : BT_INVALID; }
static int32_t BT_CALL create(const BtScopeRequest* in, BtScopeCreateResult* out) {
    assert(in && ++calls == 1);
    out->scope_id = 42;
    return BT_OK;
}
static int32_t BT_CALL manage(uint64_t id) { assert(id == 42 && ++calls == 2); return BT_OK; }
static int32_t BT_CALL join(const BtScopeActorRequest* in) {
    assert(in->scope_id == 42 && in->actor_id == 99 && ++calls == 3);
    return BT_OK;
}
static int32_t BT_CALL configure(uint64_t id, int64_t actor, uint32_t team, uint32_t flags, int32_t slot) {
    assert(++calls == 4 && id == 42 && actor == 99 && team == 1 && flags == 3 && slot == 2);
    return BT_INVALID;
}
static int32_t BT_CALL destroy(const BtScopeIdRequest* in) {
    assert(in->scope_id == 42 && ++calls == 5);
    return BT_OK;
}
int main(void) {
    BtScopeApi s = {sizeof(s), BT_SCOPE_API_VERSION};
    s.create_scope = create; s.bind_player = join; s.destroy_scope = destroy;
    BtMatchApi m = {sizeof(m), BT_MATCH_API_VERSION, manage, configure, NULL, ready, item, NULL};
    uint64_t room = 0;
    assert(bt_example_start(&s, NULL, 99, &room) == BT_INVALID && !calls);
    assert(bt_example_start(&s, &m, 99, &room) == BT_INVALID && calls == 5 && !room);
    return 0;
}
