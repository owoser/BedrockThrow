// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <compare>
#include <cstdint>
#include <functional>

struct ActorUniqueID {
    std::int64_t rawID = 0;
    constexpr ActorUniqueID() = default;
    constexpr explicit ActorUniqueID(std::int64_t id) : rawID(id) {}
    auto operator<=>(ActorUniqueID const&) const = default;
};
template <>
struct std::hash<ActorUniqueID> {
    std::size_t operator()(ActorUniqueID const& id) const noexcept {
        return std::hash<std::int64_t>{}(id.rawID);
    }
};
