// SPDX-License-Identifier: MIT
#include "../../sdk/include/bedrock_throw_client_api.h"
#include "../../sdk/examples/perception.cpp"
#include <cassert>
#include <cstdio>
#include <type_traits>

int main() {
    static_assert(std::is_same_v<GetBedrockThrowClientApiFn, const BtClientApi* (BT_CALL*)(void)>);
    static_assert(std::is_same_v<GetBedrockThrowServerApiFn, const BtServerApi* (BT_CALL*)(void)>);
    BtPerceptionResult result{};
    result.struct_size = sizeof(result);
    result.api_version = BT_SERVER_API_VERSION;
    assert(btCppServerApi() == nullptr);
    assert(btCppQueryPerception(nullptr, 1, 2, result) == BT_UNAVAILABLE);
    std::puts("PASS: read-only SDK header, shared result codes and legacy client layout");
}