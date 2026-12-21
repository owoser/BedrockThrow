// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "ll/api/network/packet/Packet.h"
#include "mc/deps/core/utility/BinaryStream.h"
#include "mc/deps/core/utility/ReadOnlyBinaryStream.h"
#include <array>
#include <string_view>

namespace bt {
// A distinct runtime id also keeps incompatible builds off this channel.
struct Hello final : ll::network::PacketBase<Hello> {
    static constexpr std::string_view CustomPacketId = "bedrock_throw:hello/" BT_VERSION;
    static constexpr uint PacketVersion = 1;
    // LL's connection capability cache can be stale after a local disconnect.
    // Check the actual client on every join using a per-connection challenge.
    static constexpr bool Optional = true;
    std::array<unsigned char, 8> bytes{'B', 'T', 1, 0};
    uint32_t serial() const {
        uint32_t result = 0;
        for (unsigned i = 0; i < 4; ++i)
            result |= uint32_t(bytes[4 + i]) << (8 * i);
        return result;
    }
    void setSerial(uint32_t value) {
        for (unsigned i = 0; i < 4; ++i)
            bytes[4 + i] = static_cast<unsigned char>(value >> (8 * i));
    }
    void write(BinaryStream& out) const override {
        out.write(reinterpret_cast<char const*>(bytes.data()), bytes.size());
    }
    Bedrock::Result<void> read(ReadOnlyBinaryStream& in) override { return in.read(bytes.data(), bytes.size()); }
    bool valid(unsigned char op) const {
        return bytes[0] == 'B' && bytes[1] == 'T' && bytes[2] == 1 && bytes[3] == op;
    }
};
} // namespace bt
