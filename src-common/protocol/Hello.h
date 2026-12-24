// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <array>
#include <cstddef>
#include <cstdint>
#include <string_view>
#ifndef BT_UNIT_TEST
#include "ll/api/network/packet/Packet.h"
#include "mc/deps/core/utility/BinaryStream.h"
#include "mc/deps/core/utility/ReadOnlyBinaryStream.h"
#endif

namespace bt::hello_protocol {
inline constexpr unsigned char Generation = 2;
inline constexpr unsigned char Greeting = 0, Ack = 1, Confirm = 2;
inline constexpr std::size_t WireSize = 12;
inline bool valid(std::array<unsigned char, WireSize> const& bytes, unsigned char op) noexcept {
    return bytes[0] == 'B' && bytes[1] == 'T' && bytes[2] == Generation && bytes[3] == op;
}
} // namespace bt::hello_protocol

namespace bt {
#ifndef BT_UNIT_TEST
// A distinct runtime id also keeps incompatible builds off this channel.
struct Hello final : ll::network::PacketBase<Hello> {
    static constexpr std::string_view CustomPacketId = "bedrock_throw:hello/" BT_VERSION;
    static constexpr uint PacketVersion = 1;
    // LL's connection capability cache can be stale after a local disconnect.
    // The client requests a fresh confirmation with a per-join request id and
    // binds only the source that returns the matching (request, serial) tuple.
    static constexpr bool Optional = true;
    static constexpr unsigned char ProtocolGeneration = hello_protocol::Generation;
    static constexpr unsigned char OpGreeting = hello_protocol::Greeting;
    static constexpr unsigned char OpAck = hello_protocol::Ack;
    static constexpr unsigned char OpConfirm = hello_protocol::Confirm;
    // OpGreeting carries the connection challenge. OpConfirm carries the final
    // server session bound to the current join request id.
    std::array<unsigned char, hello_protocol::WireSize> bytes{'B', 'T', ProtocolGeneration, 0};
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
    uint32_t requestId() const {
        uint32_t result = 0;
        for (unsigned i = 0; i < 4; ++i)
            result |= uint32_t(bytes[8 + i]) << (8 * i);
        return result;
    }
    void setRequestId(uint32_t value) {
        for (unsigned i = 0; i < 4; ++i)
            bytes[8 + i] = static_cast<unsigned char>(value >> (8 * i));
    }
    void setOp(unsigned char op) { bytes[3] = op; }
    void write(BinaryStream& out) const override {
        out.write(reinterpret_cast<char const*>(bytes.data()), bytes.size());
    }
    Bedrock::Result<void> read(ReadOnlyBinaryStream& in) override { return in.read(bytes.data(), bytes.size()); }
    bool valid(unsigned char op) const { return hello_protocol::valid(bytes, op); }
};
#endif
inline std::uint32_t boundSessionId(std::uint32_t challenge, std::uint32_t request) noexcept {
    std::uint32_t x = challenge ^ (request + 0x9e3779b9u + (challenge << 6) + (challenge >> 2));
    x ^= x >> 16;
    x *= 0x7feb352du;
    x ^= x >> 15;
    x *= 0x846ca68bu;
    x ^= x >> 16;
    return x ? x : 1u;
}

template <class Used>
inline std::uint32_t allocateSessionId(std::uint32_t challenge, std::uint32_t request, Used&& used) noexcept {
    auto candidate = boundSessionId(challenge, request);
    for (std::size_t probe = 0; probe <= 65536; ++probe) {
        if (!candidate) candidate = 1u;
        if (!used(candidate)) return candidate;
        candidate = candidate == 0xffffffffu ? 1u : candidate + 1u;
    }
    return 0;
}
} // namespace bt
