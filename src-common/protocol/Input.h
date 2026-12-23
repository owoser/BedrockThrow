// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "protocol/Hello.h"
#include <chrono>

namespace bt {
inline std::uint64_t millis() {
    using namespace std::chrono;
    return duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count();
}
enum class Op : unsigned char { Begin = 1, Arm, Release, Cancel };
struct Input {
    uint32_t session = 0;
    uint32_t action = 0;
    unsigned held = 0;
    unsigned char slot = 0;
    Op op = Op::Begin;
};
// Begin.held selects the HUD transport. Other operations still carry elapsed ms.
constexpr unsigned hideHud = 1, transparentHud = 2;
struct ChargeHud final : ll::network::PacketBase<ChargeHud> {
    static constexpr std::string_view CustomPacketId = "bedrock_throw:charge/" BT_VERSION;
    static constexpr uint PacketVersion = 1;
    static constexpr auto Side = ll::network::PacketSide::Client;
    static constexpr bool Optional = true;
    struct Data {
        uint32_t session, action;
        uint16_t filled, fuseTicksLeft;
    } data{};
    static_assert(sizeof(Data) == 12 && std::is_trivially_copyable_v<Data>);
    void write(BinaryStream& out) const override { out.write(reinterpret_cast<char const*>(&data), sizeof(data)); }
    Bedrock::Result<void> read(ReadOnlyBinaryStream& in) override { return in.read(&data, sizeof(data)); }
};

struct Request final : ll::network::PacketBase<Request> {
    static constexpr std::string_view CustomPacketId = "bedrock_throw:action/" BT_VERSION;
    static constexpr uint PacketVersion = 1;
    static constexpr auto Side = ll::network::PacketSide::Server;
    static constexpr bool Optional = true;
    std::array<unsigned char, 12> data{};
    void encode(Input const& in) {
        for (unsigned i = 0; i < 4; ++i) {
            data[i] = static_cast<unsigned char>(in.session >> (8 * i));
            data[4 + i] = static_cast<unsigned char>(in.action >> (8 * i));
        }
        data[8] = static_cast<unsigned char>(in.held);
        data[9] = static_cast<unsigned char>(in.held >> 8);
        data[10] = in.slot;
        data[11] = static_cast<unsigned char>(in.op);
    }
    Input decode() const {
        Input result;
        for (unsigned i = 0; i < 4; ++i) {
            result.session |= uint32_t(data[i]) << (8 * i);
            result.action |= uint32_t(data[4 + i]) << (8 * i);
        }
        result.held = unsigned(data[8]) | (unsigned(data[9]) << 8);
        result.slot = data[10];
        result.op = static_cast<Op>(data[11]);
        return result;
    }
    void write(BinaryStream& out) const override {
        out.write(reinterpret_cast<char const*>(data.data()), data.size());
    }
    Bedrock::Result<void> read(ReadOnlyBinaryStream& in) override { return in.read(data.data(), data.size()); }
};
} // namespace bt
