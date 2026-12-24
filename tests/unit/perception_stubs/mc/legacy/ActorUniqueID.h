// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <cstdint>

struct ActorUniqueID {
    std::int64_t rawID = -1;
    bool operator==(ActorUniqueID const&) const = default;
    static ActorUniqueID INVALID_ID() { return {-1}; }
    ActorUniqueID get() const { return *this; }
};
