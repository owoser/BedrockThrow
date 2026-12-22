// SPDX-License-Identifier: MIT
#pragma once
#include <stdint.h>
#if defined(_WIN32)
#define BT_CALL __cdecl
#else
#define BT_CALL
#endif
#ifdef __cplusplus
extern "C" {
#endif
enum { BT_OK = 0, BT_INVALID = 1, BT_DUPLICATE = 2, BT_NOT_FOUND = 3, BT_CAPACITY = 4, BT_UNAVAILABLE = 5 };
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
