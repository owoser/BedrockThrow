// SPDX-License-Identifier: MIT
#include "../../sdk/include/bedrock_throw_scope_api.h"
#include "../../sdk/examples/scope.c"
#include <stddef.h>

_Static_assert(BT_SCOPE_API_VERSION == 1, "scope API version");
_Static_assert(sizeof(BtScopeRequest) == 8, "request header layout");
_Static_assert(sizeof(BtScopeIdRequest) == 16, "scope request layout");
_Static_assert(sizeof(BtScopeActorRequest) == 24, "actor request layout");
_Static_assert(sizeof(BtScopeUnbindRequest) == 16, "unbind request layout");
_Static_assert(sizeof(BtScopeCreateResult) == 16, "create result layout");
_Static_assert(sizeof(BtScopeStats) == 40, "stats layout");
_Static_assert(sizeof(BtScopeSmokeLineRequest) == 56, "smoke request layout");
_Static_assert(sizeof(BtScopeSmokeLineResult) == 16, "smoke result layout");
_Static_assert(sizeof(BtScopeVisibilityRequest) == 24, "visibility request layout");
_Static_assert(sizeof(BtScopeVisibilityResult) == 12, "visibility result layout");
_Static_assert(sizeof(BtScopeApi) == 88, "scope table layout");
_Static_assert(offsetof(BtScopeApi, create_scope) == 8, "scope table header");
_Static_assert(offsetof(BtScopeApi, query_outline) == 80, "scope table tail");

int main(void) {
    uint64_t scope_id = 0;
    if (bt_scope_api() != NULL) return 1;
    if (bt_example_create_scope(NULL, &scope_id) != BT_INVALID) return 2;
    if (bt_example_bind_inputs(NULL, 1, 2, 3, 4) != BT_INVALID) return 3;
    if (bt_example_destroy_scope(NULL, 1) != BT_INVALID) return 4;
    return 0;
}
