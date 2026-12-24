// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "protocol/Hello.h"
#include "protocol/SmokeWire.h"
#include <array>
#include <system_error>

namespace bt::smoke {
inline Bedrock::Result<void> packetError(std::errc code) {
    return nonstd::make_unexpected(Bedrock::ErrorInfo<std::error_code>{std::make_error_code(code)});
}

struct SmokeSnapshot final : ll::network::PacketBase<SmokeSnapshot> {
    static constexpr std::string_view CustomPacketId = "bedrock_throw:smoke_snapshot/" BT_VERSION;
    static constexpr uint PacketVersion = 1;
    static constexpr auto Side = ll::network::PacketSide::Client;
    static constexpr bool Optional = true;
    SnapshotHeader header{};
    std::array<Cell, SnapshotChunkCells> cells{};

    static_assert(std::is_trivially_copyable_v<SnapshotHeader>);
    void write(BinaryStream& out) const override {
        out.write(reinterpret_cast<char const*>(&header), sizeof(header));
        if (!header.cellCount || header.cellCount > cells.size()) return;
        std::array<WireCell, SnapshotChunkCells> wire{};
        for (std::uint16_t i = 0; i < header.cellCount; ++i) wire[i] = packCell(cells[i]);
        out.write(reinterpret_cast<char const*>(wire.data()), header.cellCount * sizeof(WireCell));
    }
    Bedrock::Result<void> read(ReadOnlyBinaryStream& in) override {
        if (auto status = in.read(&header, sizeof(header)); !status) return status;
        if (!header.valid()) return packetError(std::errc::bad_message);
        if (header.cellCount > cells.size()) return packetError(std::errc::message_size);
        std::array<WireCell, SnapshotChunkCells> wire{};
        if (auto status = in.read(wire.data(), header.cellCount * sizeof(WireCell)); !status) return status;
        for (std::uint16_t i = 0; i < header.cellCount; ++i) cells[i] = unpackCell(wire[i]);
        return {};
    }
    bool valid() const {
        if (!header.valid()) return false;
        Config const cfg = header.config();
        for (std::uint16_t i = 0; i < header.cellCount; ++i)
            if (cells[i].deleted() || !validCellRecord(cells[i], cfg)) return false;
        return true;
    }
};

struct SmokeDelta final : ll::network::PacketBase<SmokeDelta> {
    static constexpr std::string_view CustomPacketId = "bedrock_throw:smoke_delta/" BT_VERSION;
    static constexpr uint PacketVersion = 1;
    static constexpr auto Side = ll::network::PacketSide::Client;
    static constexpr bool Optional = true;
    DeltaHeader header{};
    std::array<Cell, DeltaPatchCells> cells{};

    void write(BinaryStream& out) const override {
        out.write(reinterpret_cast<char const*>(&header), sizeof(header));
        if (!header.cellCount || header.cellCount > cells.size()) return;
        std::array<WireCell, DeltaPatchCells> wire{};
        for (std::uint16_t i = 0; i < header.cellCount; ++i) wire[i] = packCell(cells[i]);
        out.write(reinterpret_cast<char const*>(wire.data()), header.cellCount * sizeof(WireCell));
    }
    Bedrock::Result<void> read(ReadOnlyBinaryStream& in) override {
        if (auto status = in.read(&header, sizeof(header)); !status) return status;
        if (!header.valid()) return packetError(std::errc::bad_message);
        if (header.cellCount > cells.size()) return packetError(std::errc::message_size);
        std::array<WireCell, DeltaPatchCells> wire{};
        if (auto status = in.read(wire.data(), header.cellCount * sizeof(WireCell)); !status) return status;
        for (std::uint16_t i = 0; i < header.cellCount; ++i) cells[i] = unpackCell(wire[i]);
        return {};
    }
    bool valid() const {
        if (!header.valid()) return false;
        Config cfg;
        cfg.cellSize = .125f;
        cfg.maxCells = header.maxCells;
        cfg.spreadTicks = 1200;
        cfg.durationTicks = 1200;
        cfg.fadeTicks = 0;
        for (std::uint16_t i = 0; i < header.cellCount; ++i)
            if (!validCellRecord(cells[i], cfg)) return false;
        return true;
    }
};

struct SmokeEvent final : ll::network::PacketBase<SmokeEvent> {
    static constexpr std::string_view CustomPacketId = "bedrock_throw:smoke_event/" BT_VERSION;
    static constexpr uint PacketVersion = 1;
    static constexpr auto Side = ll::network::PacketSide::Client;
    static constexpr bool Optional = true;
    EventHeader header{};

    void write(BinaryStream& out) const override {
        out.write(reinterpret_cast<char const*>(&header), sizeof(header));
    }
    Bedrock::Result<void> read(ReadOnlyBinaryStream& in) override {
        if (auto status = in.read(&header, sizeof(header)); !status) return status;
        if (!header.valid()) return packetError(std::errc::bad_message);
        return {};
    }
    bool valid() const { return header.valid(); }
};

struct SmokeRemove final : ll::network::PacketBase<SmokeRemove> {
    static constexpr std::string_view CustomPacketId = "bedrock_throw:smoke_remove/" BT_VERSION;
    static constexpr uint PacketVersion = 1;
    static constexpr auto Side = ll::network::PacketSide::Client;
    static constexpr bool Optional = true;
    RemoveHeader header{};

    void write(BinaryStream& out) const override {
        out.write(reinterpret_cast<char const*>(&header), sizeof(header));
    }
    Bedrock::Result<void> read(ReadOnlyBinaryStream& in) override {
        if (auto status = in.read(&header, sizeof(header)); !status) return status;
        if (!header.valid()) return packetError(std::errc::bad_message);
        return {};
    }
    bool valid() const { return header.valid(); }
};

struct SmokeRequest final : ll::network::PacketBase<SmokeRequest> {
    static constexpr std::string_view CustomPacketId = "bedrock_throw:smoke_request/" BT_VERSION;
    static constexpr uint PacketVersion = 1;
    static constexpr auto Side = ll::network::PacketSide::Server;
    static constexpr bool Optional = true;
    RequestHeader header{};

    void write(BinaryStream& out) const override {
        out.write(reinterpret_cast<char const*>(&header), sizeof(header));
    }
    Bedrock::Result<void> read(ReadOnlyBinaryStream& in) override {
        if (auto status = in.read(&header, sizeof(header)); !status) return status;
        if (!header.valid()) return packetError(std::errc::bad_message);
        return {};
    }
    bool valid() const { return header.valid(); }
};
} // namespace bt::smoke