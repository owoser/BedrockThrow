// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "protocol/Hello.h"
#include "state/Fire.h"

namespace bt {
// Every upsert is self-contained, so entering range and rejoining require no replay.
struct FireArea final : ll::network::PacketBase<FireArea> {
    static constexpr std::string_view CustomPacketId = "bedrock_throw:fire/" BT_VERSION;
    static constexpr uint PacketVersion = 1;
    static constexpr auto Side = ll::network::PacketSide::Client;
    static constexpr bool Optional = true;
    enum Op : uint16_t { Create, Update, Snapshot, Remove };
    struct Header {
        uint32_t session, id;
        int32_t dimension, x, y, z;
        uint16_t age, life, count;
        Op op;
        uint16_t ceilingTicks, ceilingLight;
    } header{};
    static_assert(sizeof(Header) == 36);
    std::array<firezone::Cell, firezone::capacity> cells{};
    void write(BinaryStream& out) const override {
        out.write(reinterpret_cast<char const*>(&header), sizeof(header));
        if (header.count && header.count <= cells.size())
            out.write(reinterpret_cast<char const*>(cells.data()), header.count * sizeof(cells[0]));
    }
    Bedrock::Result<void> read(ReadOnlyBinaryStream& in) override {
        auto status = in.read(&header, sizeof(header));
        if (!status || !header.count || header.count > cells.size()) return status;
        return in.read(cells.data(), header.count * sizeof(cells[0]));
    }
    bool valid() const {
        auto const& h = header;
        return h.id && h.session && h.op <= Remove && h.count <= cells.size() && h.x >= -30000000 &&
               h.x <= 30000000 && h.z >= -30000000 && h.z <= 30000000 && h.y >= -2048 && h.y <= 2048 &&
               h.life <= 900 && h.ceilingTicks <= 900 && h.ceilingLight <= 1 &&
               (h.op == Remove
                    ? !h.count
                    : h.age < h.life && h.count &&
                          std::all_of(cells.begin(), cells.begin() + h.count, [](auto c) { return c.valid(); }));
    }
};
} // namespace bt
