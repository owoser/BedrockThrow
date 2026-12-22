// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "protocol/Hello.h"
#include "state/Audio.h"
namespace bt {
struct SoundEvent final : ll::network::PacketBase<SoundEvent> {
    static constexpr std::string_view CustomPacketId = "bedrock_throw:sound/" BT_VERSION;
    static constexpr uint PacketVersion = 1;
    static constexpr auto Side = ll::network::PacketSide::Client;
    static constexpr bool Optional = true;
    struct Data {
        uint32_t session;
        int32_t dimension;
        audio::Cue cue;
        float x, y, z, gain, pitch;
        bool valid() const {
            return session && cue < audio::Cue::Count && std::isfinite(x + y + z) && gain > 0 && gain <= 1 &&
                   pitch >= .5f && pitch <= 2;
        }
    } data{};
    static_assert(sizeof(Data) == 32);
    void write(BinaryStream& out) const override { out.write(reinterpret_cast<char const*>(&data), sizeof(data)); }
    Bedrock::Result<void> read(ReadOnlyBinaryStream& in) override { return in.read(&data, sizeof(data)); }
};
} // namespace bt
