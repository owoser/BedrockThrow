// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "protocol/Hello.h"
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <type_traits>

namespace bt {
enum class BlastSurface : uint8_t { Ground = 0, Air = 1, Water = 2 };

// One-shot presentation event. The client owns the timed pixel layers, so
// animation frames are never sent as repeated packets.
struct Blast final : ll::network::PacketBase<Blast> {
    static constexpr std::string_view CustomPacketId = "bedrock_throw:blast/" BT_VERSION;
    static constexpr uint PacketVersion = 1;
    static constexpr auto Side = ll::network::PacketSide::Client;
    static constexpr bool Optional = true;
    struct Data {
        uint32_t session = 0;
        int32_t dimension = 0;
        float x = 0, y = 0, z = 0;
        BlastSurface surface = BlastSurface::Ground;
        std::array<uint8_t, 3> reserved{};
        bool valid() const {
            return session && std::isfinite(x) && std::isfinite(y) && std::isfinite(z) && x >= -30000000.f &&
                   x <= 30000000.f && z >= -30000000.f && z <= 30000000.f && y >= -4096.f && y <= 4096.f &&
                   static_cast<unsigned char>(surface) <= static_cast<unsigned char>(BlastSurface::Water);
        }
    } data{};
    static_assert(sizeof(Data) == 24);
    static_assert(offsetof(Data, reserved) == 21);
    static_assert(std::is_standard_layout_v<Data> && std::is_trivially_copyable_v<Data>);
    void write(BinaryStream& out) const override { out.write(reinterpret_cast<char const*>(&data), sizeof(data)); }
    Bedrock::Result<void> read(ReadOnlyBinaryStream& in) override { return in.read(&data, sizeof(data)); }
};
} // namespace bt
