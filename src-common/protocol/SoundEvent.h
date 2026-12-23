// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "protocol/Hello.h"
#include "state/Audio.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <string_view>

namespace bt {
struct SoundEvent final : ll::network::PacketBase<SoundEvent> {
    static constexpr std::string_view CustomPacketId = "bedrock_throw:sound/" BT_VERSION;
    static constexpr uint PacketVersion = 1;
    static constexpr auto Side = ll::network::PacketSide::Client;
    static constexpr bool Optional = true;
    static constexpr size_t MaxSoundId = 256;
    struct Data {
        uint32_t session = 0;
        int32_t dimension = 0;
        audio::Cue cue = audio::Cue::DrawFrag;
        float x = 0, y = 0, z = 0, gain = 0, pitch = 1;
        std::array<char, MaxSoundId + 1> sound{};

        void setSound(std::string_view id) {
            sound.fill(0);
            if (id.empty() || id.size() > MaxSoundId) return;
            std::copy(id.begin(), id.end(), sound.begin());
        }
        std::string_view soundId() const {
            auto end = std::find(sound.begin(), sound.end(), '\0');
            return std::string_view(sound.data(), size_t(end - sound.begin()));
        }
        bool validSound() const {
            auto id = soundId();
            auto end = std::find(sound.begin(), sound.end(), '\0');
            if (end == sound.end()) return false;
            return std::all_of(id.begin(), id.end(), [](unsigned char c) { return c >= 0x21 && c <= 0x7e; });
        }
        bool valid() const {
            return session && cue < audio::Cue::Count && std::isfinite(x) && std::isfinite(y) && std::isfinite(z) &&
                   std::isfinite(gain) && gain > 0 && gain <= 4 && std::isfinite(pitch) && pitch >= .1f &&
                   pitch <= 4 && validSound();
        }
    } data{};
    static_assert(sizeof(Data) == 292);
    static_assert(std::is_trivially_copyable_v<Data>);
    void write(BinaryStream& out) const override { out.write(reinterpret_cast<char const*>(&data), sizeof(data)); }
    Bedrock::Result<void> read(ReadOnlyBinaryStream& in) override { return in.read(&data, sizeof(data)); }
};
} // namespace bt