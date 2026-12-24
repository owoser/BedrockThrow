// SPDX-License-Identifier: MIT
#pragma once
#include <stdint.h>

#ifndef BT_CALL
#if defined(_WIN32)
#define BT_CALL __cdecl
#else
#define BT_CALL
#endif
#endif

#ifndef BT_COMMON_RESULT_CODES
#define BT_COMMON_RESULT_CODES
enum {
    BT_OK = 0,
    BT_INVALID = 1,
    BT_DUPLICATE = 2,
    BT_NOT_FOUND = 3,
    BT_CAPACITY = 4,
    BT_UNAVAILABLE = 5
};
#endif

typedef struct BtVec3 {
    float x, y, z;
} BtVec3;