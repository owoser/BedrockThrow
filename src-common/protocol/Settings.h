// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#ifndef BT_UNIT_TEST
#include "protocol/Hello.h"
#endif
#include "config/Rules.h"
#include <array>
#include <cstdint>
#include <limits>
#include <system_error>
#include <vector>
namespace bt {
enum class EditOp : uint32_t { Refresh, Apply, Import, Export, Template };
enum class Reply : uint32_t { State, Applied, Conflict, Denied, Invalid, Failed, Exported, TemplateSaved };
enum Permission : uint32_t { CanWrite = 1, Local = 2, Creative = 4 };
#ifdef BT_UNIT_TEST
struct Change {
    struct Data {
        uint32_t session = 0, revision = 0;
        EditOp op = EditOp::Refresh;
        Rules rules;
        char itemId[128]{};
    };
    Data data{};
};
#else
struct Change final : ll::network::PacketBase<Change> {
    static constexpr std::string_view CustomPacketId = "bedrock_throw:change/" BT_VERSION;
    static constexpr uint PacketVersion = 1;
    static constexpr auto Side = ll::network::PacketSide::Server;
    static constexpr bool Optional = true;
    struct Data {
        uint32_t session = 0, revision = 0;
        EditOp op = EditOp::Refresh;
        Rules rules;
        char itemId[128]{};
    };
    Data data{};
    void write(BinaryStream& out) const override {
        static_assert(std::is_trivially_copyable_v<Data>);
        out.write(reinterpret_cast<char const*>(&data), sizeof(data));
    }
    Bedrock::Result<void> read(ReadOnlyBinaryStream& in) override { return in.read(&data, sizeof(data)); }
};
#endif

#ifdef BT_UNIT_TEST
struct Settings {
    static constexpr uint32_t MaxCatalogBytes = 256u * 1024u;
    struct Data {
        uint32_t session = 0, revision = 0, permissions = 0;
        Reply result = Reply::State;
        Rules rules;
        uint32_t registryRevision = 0;
        std::vector<char> catalog;
    };
    Data data{};
};
#else
struct Settings final : ll::network::PacketBase<Settings> {
    static constexpr std::string_view CustomPacketId = "bedrock_throw:settings/" BT_VERSION;
    static constexpr uint PacketVersion = 1;
    static constexpr auto Side = ll::network::PacketSide::Client;
    static constexpr bool Optional = true;
    // Bounded limit for the serialized catalog. Storage and packet bodies are
    // dynamic: only the actual snapshot size is allocated and sent.
    static constexpr uint32_t MaxCatalogBytes = 256u * 1024u;
    struct Data {
        uint32_t session = 0, revision = 0, permissions = 0;
        Reply result = Reply::State;
        Rules rules;
        uint32_t registryRevision = 0;
        std::vector<char> catalog;
    };
    Data data{};
    void write(BinaryStream& out) const override {
        out.write(reinterpret_cast<char const*>(&data.session), sizeof(data.session));
        out.write(reinterpret_cast<char const*>(&data.revision), sizeof(data.revision));
        out.write(reinterpret_cast<char const*>(&data.permissions), sizeof(data.permissions));
        auto result = static_cast<uint32_t>(data.result);
        out.write(reinterpret_cast<char const*>(&result), sizeof(result));
        out.write(reinterpret_cast<char const*>(data.rules.value.data()), sizeof(data.rules.value));
        out.write(reinterpret_cast<char const*>(&data.registryRevision), sizeof(data.registryRevision));
        uint32_t size = data.catalog.size() <= MaxCatalogBytes ? static_cast<uint32_t>(data.catalog.size()) : 0;
        out.write(reinterpret_cast<char const*>(&size), sizeof(size));
        if (size) out.write(data.catalog.data(), size);
    }
    Bedrock::Result<void> read(ReadOnlyBinaryStream& in) override {
        auto readField = [&](auto& field) { return in.read(&field, sizeof(field)); };
        if (auto status = readField(data.session); !status) return status;
        if (auto status = readField(data.revision); !status) return status;
        if (auto status = readField(data.permissions); !status) return status;
        uint32_t rawResult = 0;
        if (auto status = readField(rawResult); !status) return status;
        if (rawResult > static_cast<uint32_t>(Reply::TemplateSaved))
            return nonstd::make_unexpected(Bedrock::ErrorInfo<std::error_code>{
                std::make_error_code(std::errc::bad_message)});
        data.result = static_cast<Reply>(rawResult);
        if (auto status = in.read(data.rules.value.data(), sizeof(data.rules.value)); !status) return status;
        if (auto status = readField(data.registryRevision); !status) return status;
        uint32_t size = 0;
        if (auto status = readField(size); !status) return status;
        if (size > MaxCatalogBytes)
            return nonstd::make_unexpected(Bedrock::ErrorInfo<std::error_code>{
                std::make_error_code(std::errc::message_size)});
        data.catalog.assign(size, 0);
        if (size) {
            if (auto status = in.read(data.catalog.data(), size); !status) return status;
        }
        if (data.rules.error())
            return nonstd::make_unexpected(Bedrock::ErrorInfo<std::error_code>{
                std::make_error_code(std::errc::bad_message)});
        return {};
    }
};
#endif

} // namespace bt
