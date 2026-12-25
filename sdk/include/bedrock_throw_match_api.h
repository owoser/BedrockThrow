// SPDX-License-Identifier: MIT
#pragma once
#include "bedrock_throw_common.h"

#ifdef __cplusplus
extern "C" {
#endif

enum { BT_MATCH_API_VERSION = 1 };
enum { BT_CAN_THROW = 1, BT_TARGETABLE = 2, BT_FRIENDLY_FIRE = 4 };
typedef struct BtMatchStatus {
    uint32_t struct_size, api_version;
    uint64_t consumed;
    uint8_t ready, busy;
    uint8_t reserved[6];
} BtMatchStatus;

/* Authoritative thread only. Manage a fresh nonzero scope before binding.
 * A managed scope denies actions until configure_actor. Team zero is FFA.
 * Revoke while alive to disarm (spent items are not refunded). Destroy the
 * scope at round end. Death while still bound may drop an armed item.
 * consumed is monotonic for the binding. busy includes 520 ms after release.
 * status requires a player and caller-initialized struct_size and api_version.
 * reset_actor clears flash and release recovery, not permissions or consumed.
 * damage_item copies the id only inside a synchronous matching hurt call.
 * No pointers are retained. Actor ids are signed ActorUniqueID.rawID. */
typedef struct BtMatchApi {
    uint32_t struct_size, api_version;
    int32_t(BT_CALL* manage)(uint64_t scope);
    int32_t(BT_CALL* configure_actor)(uint64_t scope, int64_t actor, uint32_t team, uint32_t flags, int32_t slot);
    /* Clears flash state before respawn/exit. Disable actions separately. */
    int32_t(BT_CALL* reset_actor)(uint64_t scope, int64_t actor);
    int32_t(BT_CALL* status)(int64_t actor, BtMatchStatus* out);
    int32_t(BT_CALL* has_item)(const char* id);
    int32_t(BT_CALL* damage_item)(int64_t target, int64_t owner, char* out, uint32_t capacity);
} BtMatchApi;
typedef const BtMatchApi*(BT_CALL* GetBedrockThrowMatchApiFn)(void);
#ifdef __cplusplus
}
#endif
