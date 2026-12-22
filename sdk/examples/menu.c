// SPDX-License-Identifier: MIT
// Call bt_menu_load on client enable, bt_menu_unload before disabling the extension.
// Load after BedrockThrow. This example only registers presentation and a menu page.
#include "bedrock_throw_client_api.h"
#include <windows.h>
static const char item_id[] = "minecraft:snowball";
static const BtClientApi* query(void) {
    HMODULE mod = GetModuleHandleW(L"BedrockThrow.dll");
    if (!mod) return NULL;
    GetBedrockThrowClientApiFn fn = (GetBedrockThrowClientApiFn)GetProcAddress(mod, "GetBedrockThrowClientApi");
    const BtClientApi* api = fn ? fn() : NULL;
    return api && api->api_version == 1 && api->struct_size >= sizeof(*api) ? api : NULL;
}
int bt_menu_load(void) {
    const BtClientApi* api = query();
    if (!api || api->register_presentation(item_id, NULL) != BT_OK) return 0;
    if (api->register_menu_entry(item_id, "Snowball") != BT_OK) {
        api->unregister_presentation(item_id);
        return 0;
    }
    return 1;
}
void bt_menu_unload(void) {
    const BtClientApi* api = query();
    if (!api) return;
    api->unregister_menu_entry(item_id);
    api->unregister_presentation(item_id);
}
