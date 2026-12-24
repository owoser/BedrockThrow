// SPDX-License-Identifier: MIT
// Read-only 0.4.0 server API example. Load after BedrockThrow is enabled.
#include "bedrock_throw_server_api.h"
#ifdef _WIN32
#include <windows.h>
#endif

#if defined(_WIN32)
const BtServerApi* bt_server_api(void) {
    HMODULE mod = GetModuleHandleW(L"BedrockThrow.dll");
    if (!mod) return NULL;
    GetBedrockThrowServerApiFn fn = (GetBedrockThrowServerApiFn)GetProcAddress(
        mod, "GetBedrockThrowServerApi");
    const BtServerApi* api = fn ? fn() : NULL;
    return api && api->api_version == BT_SERVER_API_VERSION && api->struct_size >= sizeof(*api) ? api : NULL;
}
#endif

int bt_example_query_line(const BtServerApi* api, int dimension, const BtVec3* from, const BtVec3* to,
                          BtSmokeLineResult* result) {
    BtSmokeLineRequest request = {sizeof(request), BT_SERVER_API_VERSION, dimension, {0, 0, 0}, {0, 0, 0}, 1.0f};
    if (!api || !from || !to || !result || api->api_version != BT_SERVER_API_VERSION ||
        api->struct_size < sizeof(*api))
        return BT_UNAVAILABLE;
    request.from[0] = from->x;
    request.from[1] = from->y;
    request.from[2] = from->z;
    request.to[0] = to->x;
    request.to[1] = to->y;
    request.to[2] = to->z;
    result->struct_size = sizeof(*result);
    result->api_version = BT_SERVER_API_VERSION;
    return api->query_smoke_line(&request, result);
}