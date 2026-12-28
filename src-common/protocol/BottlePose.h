// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "protocol/Hello.h"
#include <algorithm>
#include <array>
#include <cstring>
#include <string_view>

namespace bt {
// Presentation only, sent by the authority to nearby compatible observers.
struct BottlePose final : ll::network::PacketBase<BottlePose> {
    static constexpr std::string_view CustomPacketId = "bedrock_throw:bottle/" BT_VERSION;
    static constexpr uint PacketVersion = 1;
    static constexpr auto Side = ll::network::PacketSide::Client;
    static constexpr bool Optional = true;
    static constexpr size_t MaxItemId = 127;
    enum Phase : uint32_t { Preparing, Throw, Cancel };
    struct Data {
        int64_t owner = 0;
        uint32_t session = 0, age = 0, held = 0, armed = 0;
        Phase phase = Preparing;
        std::array<char, MaxItemId + 1> item{};
        uint32_t action = 0, serial = 0;
        int32_t dimension = 0;
        uint16_t remainingTicks = 0;
        uint8_t slot = 0, lastItem = 0;

        void setItem(std::string_view id) {
            item.fill(0);
            if (id.empty() || id.size() > MaxItemId) return;
            std::copy(id.begin(), id.end(), item.begin());
        }
        std::string_view itemId() const {
            auto end = std::find(item.begin(), item.end(), '\0');
            return std::string_view(item.data(), size_t(end - item.begin()));
        }
        bool valid() const {
            auto id = itemId();
            auto clean = [](unsigned char c) { return c >= 0x21 && c <= 0x7e; };
            return session && owner && action && serial && dimension >= 0 && slot < 9 && lastItem <= 1 &&
                   (!lastItem || (armed && (phase != Preparing || remainingTicks))) && !id.empty() && age <= 30000 && held <= 65535 && armed <= 30000 &&
                   phase <= Cancel && std::find_if(item.begin(), item.begin() + std::min(id.size(), item.size()), [&](char c) {
                       return !clean(static_cast<unsigned char>(c));
                   }) == item.begin() + std::min(id.size(), item.size()) &&
                   std::find(item.begin(), item.end(), '\0') != item.end();
        }
    } data{};
    static_assert(sizeof(Data) == 176);
    static_assert(std::is_trivially_copyable_v<Data>);
    void write(BinaryStream& out) const override { out.write(reinterpret_cast<char const*>(&data), sizeof(data)); }
    Bedrock::Result<void> read(ReadOnlyBinaryStream& in) override { return in.read(&data, sizeof(data)); }
};
} // namespace bt