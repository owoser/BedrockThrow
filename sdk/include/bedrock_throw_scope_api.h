// SPDX-License-Identifier: MIT
#pragma once
#include "bedrock_throw_common.h"

#ifdef __cplusplus
extern "C" {
#endif

enum { BT_SCOPE_API_VERSION = 1 };

typedef uint64_t BtScopeId;

typedef struct BtScopeRequest {
    uint32_t struct_size;
    uint32_t api_version;
} BtScopeRequest;

typedef struct BtScopeIdRequest {
    uint32_t struct_size;
    uint32_t api_version;
    uint64_t scope_id;
} BtScopeIdRequest;

typedef struct BtScopeActorRequest {
    uint32_t struct_size;
    uint32_t api_version;
    uint64_t scope_id;
    int64_t actor_id;
} BtScopeActorRequest;

typedef struct BtScopeUnbindRequest {
    uint32_t struct_size;
    uint32_t api_version;
    int64_t actor_id;
} BtScopeUnbindRequest;

typedef struct BtScopeCreateResult {
    uint32_t struct_size;
    uint32_t api_version;
    uint64_t scope_id;
} BtScopeCreateResult;

typedef struct BtScopeStats {
    uint32_t struct_size;
    uint32_t api_version;
    uint64_t scopes;
    uint64_t players;
    uint64_t mobs;
    uint64_t spectators;
    uint64_t active_smoke;
} BtScopeStats;

typedef struct BtScopeCountResult {
    uint32_t struct_size;
    uint32_t api_version;
    uint64_t scope_id;
    uint64_t players;
    uint64_t mobs;
    uint64_t spectators;
    uint64_t active_smoke;
} BtScopeCountResult;

typedef struct BtScopeSmokeLineRequest {
    uint32_t struct_size;
    uint32_t api_version;
    uint64_t scope_id;
    int32_t dimension;
    uint32_t reserved;
    float from[3];
    float to[3];
    float min_thickness;
} BtScopeSmokeLineRequest;

typedef struct BtScopeSmokeLineResult {
    uint32_t struct_size;
    uint32_t api_version;
    float thickness;
    uint8_t occluded;
    uint8_t reserved[3];
} BtScopeSmokeLineResult;

typedef struct BtScopeVisibilityRequest {
    uint32_t struct_size;
    uint32_t api_version;
    int64_t viewer_id;
    int64_t target_id;
} BtScopeVisibilityRequest;

typedef struct BtScopeVisibilityResult {
    uint32_t struct_size;
    uint32_t api_version;
    uint8_t hidden;
    uint8_t outline_visible;
    uint8_t reserved[2];
} BtScopeVisibilityResult;

/* Version 1 scope and multi-match table. All functions are authoritative
 * game-thread operations. Scope 0 addresses the default world; non-zero scope
 * generations are unique and invalidated by destroy_scope. Spectators are
 * receive-only bindings. actor_id is the real signed ActorUniqueID.rawID.
 * query_smoke_line uses min_thickness 0 for the default one-block threshold.
 * stats reports global totals; query_scope_stats reports one scope (0 is the
 * default world). active_smoke counts active smoke volumes in that scope. */
typedef struct BtScopeApi {
    uint32_t struct_size;
    uint32_t api_version;
    int32_t(BT_CALL* create_scope)(const BtScopeRequest* request, BtScopeCreateResult* result);
    int32_t(BT_CALL* destroy_scope)(const BtScopeIdRequest* request);
    int32_t(BT_CALL* bind_player)(const BtScopeActorRequest* request);
    int32_t(BT_CALL* bind_mob)(const BtScopeActorRequest* request);
    int32_t(BT_CALL* spectate)(const BtScopeActorRequest* request);
    int32_t(BT_CALL* unbind)(const BtScopeUnbindRequest* request);
    int32_t(BT_CALL* stats)(const BtScopeRequest* request, BtScopeStats* result);
    int32_t(BT_CALL* query_smoke_line)(const BtScopeSmokeLineRequest* request,
                                       BtScopeSmokeLineResult* result);
    int32_t(BT_CALL* query_hidden)(const BtScopeVisibilityRequest* request,
                                   BtScopeVisibilityResult* result);
    int32_t(BT_CALL* query_outline)(const BtScopeVisibilityRequest* request,
                                    BtScopeVisibilityResult* result);
    int32_t(BT_CALL* query_scope_stats)(const BtScopeIdRequest* request,
                                        BtScopeCountResult* result);
} BtScopeApi;

typedef const BtScopeApi*(BT_CALL* GetBedrockThrowScopeApiFn)(void);

#ifdef __cplusplus
}
#endif
