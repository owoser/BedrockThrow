// SPDX-License-Identifier: MIT
#pragma once
#include "bedrock_throw_common.h"

#ifdef __cplusplus
extern "C" {
#endif

enum { BT_SERVER_API_VERSION = 1 };

enum {
    BT_PERCEPTION_SMOKE_OCCLUDED = 1u << 0,
    BT_PERCEPTION_VISUAL_BLINDED = 1u << 1,
    BT_PERCEPTION_HEARING_DEAF = 1u << 2,
    BT_PERCEPTION_CONTACT_SENSE = 1u << 3,
    BT_PERCEPTION_RECOVERY_DELAY = 1u << 4,
    BT_PERCEPTION_LAST_KNOWN = 1u << 5,
    BT_PERCEPTION_WARDEN_OVERLOAD = 1u << 6,
    BT_PERCEPTION_CONTROL_BLOCKED = 1u << 7,
    BT_PERCEPTION_NAME_TAG_HIDDEN = 1u << 8
};

typedef struct BtSmokeLineRequest {
    uint32_t struct_size;
    uint32_t api_version;
    int32_t dimension;
    float from[3];
    float to[3];
    float min_thickness;
} BtSmokeLineRequest;

typedef struct BtSmokeLineResult {
    uint32_t struct_size;
    uint32_t api_version;
    float thickness;
    uint8_t occluded;
    uint8_t reserved[3];
} BtSmokeLineResult;

typedef struct BtFlashRequest {
    uint32_t struct_size;
    uint32_t api_version;
    uint64_t target;
    uint64_t now;
} BtFlashRequest;

typedef struct BtFlashChannel {
    float intensity;
    uint32_t hold_remaining;
    uint32_t recover_remaining;
} BtFlashChannel;

typedef struct BtFlashResult {
    uint32_t struct_size;
    uint32_t api_version;
    int32_t dimension;
    uint32_t revision;
    BtFlashChannel channels[3];
} BtFlashResult;

typedef struct BtPerceptionRequest {
    uint32_t struct_size;
    uint32_t api_version;
    uint64_t observer;
    uint64_t target;
    uint64_t now;
} BtPerceptionRequest;

typedef struct BtPerceptionSnapshotRequest {
    uint32_t struct_size;
    uint32_t api_version;
    uint64_t observer;
} BtPerceptionSnapshotRequest;

typedef struct BtPerceptionResult {
    uint32_t struct_size;
    uint32_t api_version;
    int32_t dimension;
    uint32_t flags;
    uint64_t updated_at;
    uint64_t last_seen_at;
    BtVec3 last_known;
    float thickness;
    float effective_thickness;
    float blind;
    float deaf;
    float concuss;
    float effective_blind;
    float effective_deaf;
    uint8_t sight_allowed;
    uint8_t hearing_allowed;
    uint8_t contact_allowed;
    uint8_t target_visible;
    uint8_t last_known_valid;
    uint8_t warden_overload;
    uint8_t reserved[2];
} BtPerceptionResult;

/* All query functions are read-only and must be called on the game thread.
 * The caller initializes every request/result header with struct_size and
 * api_version. A zero request.now means the current server tick. A zero
 * min_thickness selects the default one-block-equivalent threshold. */
typedef struct BtServerApi {
    uint32_t struct_size;
    uint32_t api_version;
    int32_t(BT_CALL* query_smoke_line)(const BtSmokeLineRequest* request, BtSmokeLineResult* result);
    int32_t(BT_CALL* query_flash)(const BtFlashRequest* request, BtFlashResult* result);
    int32_t(BT_CALL* query_perception)(const BtPerceptionRequest* request, BtPerceptionResult* result);
    int32_t(BT_CALL* query_perception_snapshot)(const BtPerceptionSnapshotRequest* request,
                                                BtPerceptionResult* result);
} BtServerApi;

typedef const BtServerApi*(BT_CALL* GetBedrockThrowServerApiFn)(void);

#ifdef __cplusplus
}
#endif