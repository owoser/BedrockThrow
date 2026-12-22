// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "protocol/Hello.h"
namespace bt {
// Presentation only, sent by the authority to nearby compatible observers.
struct BottlePose final : ll::network::PacketBase<BottlePose> {
    static constexpr std::string_view CustomPacketId = "bedrock_throw:bottle/" BT_VERSION;
    static constexpr uint PacketVersion = 1;
    static constexpr auto Side = ll::network::PacketSide::Client;
    static constexpr bool Optional = true;
    enum Phase : uint32_t { Preparing, Throw, Cancel };
    struct Data {
        int64_t owner;
        uint32_t session, age, held, kind, armed;
        Phase phase;
    } data{};
    static_assert(sizeof(Data) == 32);
    void write(BinaryStream& out) const override { out.write(reinterpret_cast<char const*>(&data), sizeof(data)); }
    Bedrock::Result<void> read(ReadOnlyBinaryStream& in) override { return in.read(&data, sizeof(data)); }
};
} // namespace bt
