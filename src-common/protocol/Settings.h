// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "protocol/Hello.h"
#include "config/Rules.h"
namespace bt {
enum class EditOp : uint32_t { Refresh, Apply, Import, Export, Template };
enum class Reply : uint32_t { State, Applied, Conflict, Denied, Invalid, Failed, Exported, TemplateSaved };
enum Permission : uint32_t { CanWrite = 1, Local = 2, Creative = 4 };
struct Change final : ll::network::PacketBase<Change> {
    static constexpr std::string_view CustomPacketId = "bedrock_throw:change/" BT_VERSION;
    static constexpr uint PacketVersion = 1;
    static constexpr auto Side = ll::network::PacketSide::Server;
    static constexpr bool Optional = true;
    struct Data {
        uint32_t session = 0, revision = 0;
        EditOp op = EditOp::Refresh;
        Rules rules;
    };
    Data data;
    void write(BinaryStream& out) const override {
        static_assert(std::is_trivially_copyable_v<Data>);
        out.write(reinterpret_cast<char const*>(&data), sizeof(data));
    }
    Bedrock::Result<void> read(ReadOnlyBinaryStream& in) override { return in.read(&data, sizeof(data)); }
};
struct Settings final : ll::network::PacketBase<Settings> {
    static constexpr std::string_view CustomPacketId = "bedrock_throw:settings/" BT_VERSION;
    static constexpr uint PacketVersion = 1;
    static constexpr auto Side = ll::network::PacketSide::Client;
    static constexpr bool Optional = true;
    struct Data {
        uint32_t session = 0, revision = 0, permissions = 0;
        Reply result = Reply::State;
        Rules rules;
    };
    Data data;
    void write(BinaryStream& out) const override {
        static_assert(std::is_trivially_copyable_v<Data>);
        out.write(reinterpret_cast<char const*>(&data), sizeof(data));
    }
    Bedrock::Result<void> read(ReadOnlyBinaryStream& in) override { return in.read(&data, sizeof(data)); }
};
} // namespace bt
