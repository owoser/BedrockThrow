// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#ifndef BT_UNIT_TEST
#include "protocol/Hello.h"
#else
#include <string_view>
namespace ll::network {
enum class PacketSide { Client, Server };
template <class T> struct PacketBase {};
} // namespace ll::network
struct BinaryStream {};
struct ReadOnlyBinaryStream {};
namespace Bedrock {
template <class T> struct Result {};
} // namespace Bedrock
#endif
#include "state/Flash.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <string_view>
#include <type_traits>

namespace bt::flash {
constexpr std::uint32_t ClearSnapshot = 1u;
constexpr std::uint32_t CustomTinnitusEvent = 1u;
constexpr std::uint16_t MaxPhaseMs = 60'000u;

struct FlashSnapshot final : ll::network::PacketBase<FlashSnapshot> {
    static constexpr std::string_view CustomPacketId = "bedrock_throw:flash_snapshot/" BT_VERSION;
    static constexpr unsigned PacketVersion = 1;
    static constexpr auto Side = ll::network::PacketSide::Client;
    static constexpr bool Optional = true;

    struct Channel {
        float intensity = 0.f;
        std::uint16_t holdMs = 0;
        std::uint16_t recoverMs = 0;
    };
    static_assert(sizeof(Channel) == 8);

    struct Data {
        std::uint64_t serverTick = 0;
        std::uint32_t session = 0;
        std::uint32_t revision = 0;
        std::int32_t dimension = 0;
        std::uint32_t flags = 0;
        float tinnitusGain = 0.f;
        std::array<Channel, ChannelCount> channels{};
        std::uint32_t tinnitusFlags = 0;
        std::array<char, tinnitusEventBytes> tinnitusEvent{};

        void setTinnitus(std::string_view event, float gain) {
            tinnitusGain = std::clamp(std::isfinite(gain) ? gain : 0.f, 0.f, 4.f);
            tinnitusEvent.fill(0);
            tinnitusFlags = 0;
            if (event.empty()) return;
            std::size_t n = std::min(event.size(), tinnitusEvent.size() - 1);
            std::size_t copied = 0;
            for (std::size_t i = 0; i < n; ++i) {
                auto c = static_cast<unsigned char>(event[i]);
                if (c < 0x21 || c > 0x7e) continue;
                tinnitusEvent[copied++] = static_cast<char>(c);
            }
            if (copied) tinnitusFlags = CustomTinnitusEvent;
        }

        std::string_view tinnitus() const {
            auto end = std::find(tinnitusEvent.begin(), tinnitusEvent.end(), '\0');
            return {tinnitusEvent.data(), static_cast<std::size_t>(end - tinnitusEvent.begin())};
        }

        bool valid() const {
            if (!session || !revision || (flags & ~ClearSnapshot) || (tinnitusFlags & ~CustomTinnitusEvent))
                return false;
            if (!std::isfinite(tinnitusGain) || tinnitusGain < 0.f || tinnitusGain > 4.f) return false;
            bool any = false;
            for (auto const& c : channels) {
                if (!std::isfinite(c.intensity) || c.intensity < 0.f || c.intensity > 1.f ||
                    c.holdMs > MaxPhaseMs || c.recoverMs > MaxPhaseMs)
                    return false;
                if (c.intensity > 0.f || c.holdMs || c.recoverMs) any = true;
            }
            auto end = std::find(tinnitusEvent.begin(), tinnitusEvent.end(), '\0');
            if (end == tinnitusEvent.end()) return false;
            if (!std::all_of(end, tinnitusEvent.end(), [](char c) { return c == '\0'; })) return false;
            bool hasEvent = end != tinnitusEvent.begin();
            if (hasEvent != bool(tinnitusFlags & CustomTinnitusEvent)) return false;
            for (auto it = tinnitusEvent.begin(); it != end; ++it) {
                auto c = static_cast<unsigned char>(*it);
                if (c < 0x21 || c > 0x7e) return false;
            }
            if (flags & ClearSnapshot)
                return !any && tinnitusGain == 0.f && tinnitusFlags == 0 && tinnitusEvent.front() == '\0';
            return any;
        }
    } data{};
    static_assert(offsetof(Data, serverTick) == 0);
    static_assert(offsetof(Data, session) == 8);
    static_assert(offsetof(Data, revision) == 12);
    static_assert(offsetof(Data, dimension) == 16);
    static_assert(offsetof(Data, flags) == 20);
    static_assert(offsetof(Data, tinnitusGain) == 24);
    static_assert(offsetof(Data, channels) == 28);
    static_assert(offsetof(Data, tinnitusFlags) == 52);
    static_assert(offsetof(Data, tinnitusEvent) == 56);
    static_assert(sizeof(Data) == 120);
    static_assert(std::is_standard_layout_v<Data> && std::is_trivially_copyable_v<Data>);

#ifndef BT_UNIT_TEST
    void write(BinaryStream& out) const override {
        Data clean = data.valid() ? data : Data{};
        out.write(reinterpret_cast<char const*>(&clean), sizeof(clean));
    }
    Bedrock::Result<void> read(ReadOnlyBinaryStream& in) override {
        data = Data{};
        return in.read(&data, sizeof(data));
    }
#endif
};

struct FlashQuery final : ll::network::PacketBase<FlashQuery> {
    static constexpr std::string_view CustomPacketId = "bedrock_throw:flash_query/" BT_VERSION;
    static constexpr unsigned PacketVersion = 1;
    static constexpr auto Side = ll::network::PacketSide::Server;
    static constexpr bool Optional = true;

    struct Data {
        std::uint32_t session = 0;
        std::uint32_t revision = 0;
        bool valid() const { return session != 0; }
    } data{};
    static_assert(sizeof(Data) == 8 && std::is_trivially_copyable_v<Data>);

#ifndef BT_UNIT_TEST
    void write(BinaryStream& out) const override { out.write(reinterpret_cast<char const*>(&data), sizeof(data)); }
    Bedrock::Result<void> read(ReadOnlyBinaryStream& in) override { return in.read(&data, sizeof(data)); }
#endif
};
} // namespace bt::flash
