// SPDX-License-Identifier: MIT
// C++20 consumer for the read-only 0.4.0 server query table.
#include "bedrock_throw_server_api.h"
#ifdef _WIN32
#include <windows.h>
#endif
#include <cstdint>

const BtServerApi* btCppServerApi() {
#ifdef _WIN32
    HMODULE module = GetModuleHandleW(L"BedrockThrow.dll");
    if (!module) return nullptr;
    auto load = reinterpret_cast<GetBedrockThrowServerApiFn>(GetProcAddress(module, "GetBedrockThrowServerApi"));
    const BtServerApi* api = load ? load() : nullptr;
    if (!api || api->api_version != BT_SERVER_API_VERSION || api->struct_size < sizeof(*api)) return nullptr;
    return api;
#else
    return nullptr;
#endif
}

int32_t btCppQueryPerception(const BtServerApi* api, std::uint64_t observer, std::uint64_t target,
                             BtPerceptionResult& result) {
    if (!api || api->api_version != BT_SERVER_API_VERSION || api->struct_size < sizeof(*api)) return BT_UNAVAILABLE;
    BtPerceptionRequest request{sizeof(request), BT_SERVER_API_VERSION, observer, target, 0};
    result.struct_size = sizeof(result);
    result.api_version = BT_SERVER_API_VERSION;
    return api->query_perception(&request, &result);
}