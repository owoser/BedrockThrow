// SPDX-License-Identifier: MIT
#include "../../sdk/include/bedrock_throw_client_api.h"
#include "../../sdk/include/bedrock_throw_server_api.h"
#include "../../sdk/examples/perception.c"
#include <stddef.h>

_Static_assert(BT_OK == 0 && BT_INVALID == 1 && BT_DUPLICATE == 2, "legacy result codes changed");
_Static_assert(BT_NOT_FOUND == 3 && BT_CAPACITY == 4 && BT_UNAVAILABLE == 5, "legacy result codes changed");
_Static_assert(BT_SERVER_API_VERSION == 1, "server API version");
_Static_assert(sizeof(BtVec3) == 12, "vector layout");
_Static_assert(sizeof(BtClientApi) == 56, "client table layout changed");
_Static_assert(offsetof(BtClientApi, refresh_item_icons) == 48, "client function offset changed");
_Static_assert(sizeof(BtServerApi) == 40, "server table layout");
_Static_assert(offsetof(BtServerApi, query_smoke_line) == 8, "server table header");
_Static_assert(offsetof(BtServerApi, query_perception_snapshot) == 32, "server table layout");
_Static_assert(sizeof(BtSmokeLineRequest) == 40, "line request layout");
_Static_assert(sizeof(BtSmokeLineResult) == 16, "line result layout");
_Static_assert(sizeof(BtFlashRequest) == 24, "flash request layout");
_Static_assert(sizeof(BtFlashChannel) == 12, "flash channel layout");
_Static_assert(sizeof(BtFlashResult) == 52, "flash result layout");
_Static_assert(sizeof(BtPerceptionRequest) == 32, "perception request layout");
_Static_assert(sizeof(BtPerceptionSnapshotRequest) == 16, "snapshot request layout");
_Static_assert(sizeof(BtPerceptionResult) == 80, "perception result layout");
_Static_assert(offsetof(BtPerceptionResult, reserved) == 78, "perception reserved tail");

int main(void) {
    BtSmokeLineRequest line_request = {sizeof(line_request), BT_SERVER_API_VERSION, 0, {0, 0, 0}, {0, 0, 0}, 1.0f};
    BtPerceptionRequest perception_request = {sizeof(perception_request), BT_SERVER_API_VERSION, 1, 2, 0};
    BtSmokeLineResult line_result = {sizeof(line_result), BT_SERVER_API_VERSION, 0.0f, 0, {0, 0, 0}};
    if (line_request.api_version != 1 || perception_request.api_version != 1) return 1;
    if (bt_example_query_line(NULL, 0, NULL, NULL, &line_result) != BT_UNAVAILABLE) return 2;
    return 0;
}
