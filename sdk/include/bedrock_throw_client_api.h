// SPDX-License-Identifier: MIT
#pragma once
#include "bedrock_throw_common.h"
#ifdef __cplusplus
extern "C" {
#endif
/* All calls on the client game thread. Strings are UTF-8, copied on registration.
 * icon_key is an optional item_texture.json key. NULL selects the active item icon.
 * Output paths exclude file extension. No engine objects cross this boundary. */
typedef struct BtClientApi {
    uint32_t struct_size, api_version;
    int32_t(BT_CALL* register_presentation)(const char* item_id, const char* icon_key);
    int32_t(BT_CALL* unregister_presentation)(const char* item_id);
    int32_t(BT_CALL* resolve_item_icon)(const char* item_id, char* path, uint32_t capacity);
    int32_t(BT_CALL* register_menu_entry)(const char* item_id, const char* display_name);
    int32_t(BT_CALL* unregister_menu_entry)(const char* item_id);
    void(BT_CALL* refresh_item_icons)(void);
} BtClientApi;
typedef const BtClientApi*(BT_CALL* GetBedrockThrowClientApiFn)(void);
#ifdef __cplusplus
}
#endif
