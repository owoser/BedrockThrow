// SPDX-License-Identifier: GPL-3.0-only
#define BT_UNIT_TEST
#include "pack/Registry.h"
#include "pack/Host.h"
#include <array>
#include <cassert>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <limits>
#include <string>
#include <string_view>
#include <type_traits>

// Unit linking only exercises pure loading and serialization. Runtime activation
// is replaced here so the test never reads a machine-local pack directory.
namespace bt::host {
bool prepare() { return false; }
std::filesystem::path compiled() { return {}; }
} // namespace bt::host

// Keep this unit executable independent of the game runtime while still
// exercising the production Registry.cpp implementation.
#include "pack/Registry.cpp"

int main() {
    namespace fs = std::filesystem;
    using namespace bt;
    using namespace bt::rule;
    static_assert(!std::is_trivially_copyable_v<Settings::Data>);
    static_assert(sizeof(Settings::Data) < 1024);
    static_assert(bt::rule::count == 141);
    static_assert(sizeof(Rules) == 564);
    static_assert(std::is_trivially_copyable_v<Change::Data>);
    static_assert(alignof(Change::Data) == 4);
    static_assert(offsetof(Change::Data, session) == 0);
    static_assert(offsetof(Change::Data, revision) == 4);
    static_assert(offsetof(Change::Data, op) == 8);
    static_assert(offsetof(Change::Data, rules) == 12);
    static_assert(offsetof(Change::Data, itemId) == 576);
    static_assert(sizeof(decltype(Change::Data::itemId)) == 128);
    static_assert(sizeof(Change::Data) == 704);
    static_assert(pack::MaxItems == 64);

    // Change packets copy Data as a fixed 704-byte ABI block. Round-trip that
    // block through raw wire bytes and verify every carried field survives.
    Change change;
    change.data.session = 0x12345678u;
    change.data.revision = 9;
    change.data.op = EditOp::Import;
    change.data.rules[smokeRadius] = 7.5f;
    change.data.rules[pvpHideName] = 1;
    change.data.rules[smokeHideOutlines] = 0;
    std::snprintf(change.data.itemId, sizeof(change.data.itemId), "%s", "test:blue_smoke");
    std::array<unsigned char, sizeof(Change::Data)> wireBytes{};
    std::memcpy(wireBytes.data(), &change.data, wireBytes.size());
    Change decodedChange;
    std::memcpy(&decodedChange.data, wireBytes.data(), wireBytes.size());
    assert(decodedChange.data.session == change.data.session);
    assert(decodedChange.data.revision == change.data.revision);
    assert(decodedChange.data.op == EditOp::Import);
    assert(decodedChange.data.rules.value == change.data.rules.value);
    assert(std::string_view(decodedChange.data.itemId) == "test:blue_smoke");
    assert(pack::authority() != nullptr && pack::view() != nullptr);

    auto dir = fs::current_path() / "build" / "v30" / "registry" / "unit";
    std::error_code ec;
    fs::remove_all(dir, ec);
    fs::create_directories(dir, ec);
    assert(!ec);
    auto file = dir / "registry.json";
    auto write = [](fs::path const& path, std::string const& text) {
        std::ofstream out(path, std::ios::binary | std::ios::trunc);
        out << text;
        assert(out.good());
    };

    std::string good = R"JSON({
      "format_version": 1,
      "packs": [{
        "id": "default", "name": "官方默认包", "version": "1.0.0",
        "authors": ["BedrockThrow"], "description": "base"
      }],
      "warnings": ["sample warning"],
      "items": [
        {
          "id": "bedrock_throw:m18_smoke", "flight": "bedrock_throw:m18_flight",
          "name": "烟雾弹", "pack": "default", "kind": "smoke", "trigger": "timer",
          "rules": {"smokeRadius": 6, "smokeLife": 18},
          "physics": {"gravity": 0.05}, "effects": {"smoke": {"radius": 6}},
          "menu": {"visible": true, "order": 0, "fields": [
            {"key": "smokeRadius", "label": "半径", "control": "slider", "min": 1, "max": 12, "step": 0.5}
          ]},
          "sounds": {"equip": "bedrock_throw.equip"}
        },
        {
          "id": "test:blue_smoke", "flight": "test:blue_smoke_flight",
          "name": "蓝色烟雾弹", "pack": "test", "kind": "smoke", "trigger": "timer",
          "smoke_particle": "test:blue_smoke",
          "rules": {"smokeRadius": 7, "smokeLife": 22, "bounce": 0.2175, "tint": 2, "creativeSmoke": 0},
          "physics": {"gravity": 0.04, "drag": 0.02},
          "effects": {"smoke": {"radius": 7, "duration": 22}},
          "menu": {"visible": true, "order": 10, "fields": [
            {"key": "smokeRadius", "label": "半径", "control": "slider", "min": 1, "max": 12, "step": 0.5},
            {"key": "smokeLife", "label": "时长", "control": "number", "min": 1, "max": 60, "step": 0.5},
            {"key": "burnRadius", "label": "复合模块半径", "control": "slider", "min": 1, "max": 8, "step": 0.5}
          ]},
          "sounds": {"equip": "test.blue.equip", "throw": "test.blue.throw"}
        }
      ]
    })JSON";
    write(file, good);
    pack::Catalog catalog;
    std::string error;
    assert(pack::loadFile(file, catalog, &error));
    assert(catalog.packs.size() == 1 && catalog.packs[0].name == "官方默认包");
    assert(catalog.warnings.size() == 1 && catalog.warnings[0] == "sample warning");
    assert(catalog.items.size() == 2);
    auto* custom = pack::find(catalog, "test:blue_smoke");
    assert(custom && custom->flight == "test:blue_smoke_flight" && custom->pack == "test");
    assert(custom->kind == Smoke && custom->name == "蓝色烟雾弹");
    assert(custom->trigger == "timer" && custom->smokeParticle == "test:blue_smoke");
    assert(custom->rules[smokeRadius] == 7 && custom->defaults[smokeLife] == 22);
    assert(custom->fields.size() == 3 && custom->fields[0].key == "smokeRadius");
    assert(custom->fields[2].key == "burnRadius");
    assert(custom->sounds.at("throw") == "test.blue.throw");
    assert(custom->physics["drag"] == 0.02 && custom->effects["smoke"]["radius"] == 7);
    assert(pack::find(catalog, "test:missing") == nullptr);

    // Failed loads never replace the caller's previous catalog.
    auto duplicate = good;
    auto marker = std::string("\"id\": \"test:blue_smoke\"");
    auto markerAt = duplicate.find(marker);
    assert(markerAt != std::string::npos);
    duplicate.replace(markerAt, marker.size(), "\"id\": \"bedrock_throw:m18_smoke\"");
    write(file, duplicate);
    pack::Catalog rejected = catalog;
    assert(!pack::loadFile(file, rejected, &error));
    assert(rejected.items.size() == catalog.items.size() && rejected.items[1].id == "test:blue_smoke");
    write(file, R"JSON({"format_version":1,"items":[{"id":"x:a","kind":"smoke","rules":{"enabled":0}}]})JSON");
    assert(!pack::loadFile(file, rejected, &error));
    assert(!pack::loadFile(dir / "missing.json", rejected, &error));

    // Re-encode an edited per-item rule snapshot and verify the bounded payload.
    catalog.items[1].rules[smokeRadius] = 8;
    catalog.items[1].rules[smokeLife] = 20;
    Settings::Data packet;
    packet.session = 7;
    packet.revision = 7;
    packet.rules = Rules{};
    packet.rules[enabled] = 0;
    packet.rules[cooldown] = 1.25f;
    packet.rules[numbers] = 1;
    packet.rules[testShield] = 1;
    assert(pack::encode(catalog, packet.catalog, &error));
    assert(!packet.catalog.empty() && packet.catalog.size() < 32u * 1024u &&
           packet.catalog.size() < Settings::MaxCatalogBytes);
    packet.registryRevision = 3;
    assert(pack::receive(packet) == pack::ReceiveStatus::Published);
    auto first = pack::view();
    assert(first && !first->items.empty());
    auto* synced = pack::find(*first, "test:blue_smoke");
    assert(synced && synced->rules[smokeRadius] == 8 && synced->rules[smokeLife] == 20);
    assert(synced->rules[bounce] == .2175f && synced->defaults[bounce] == .2175f);
    assert(synced->defaults[smokeRadius] == 7 && synced->defaults[smokeLife] == 22);
    assert(synced->rules[enabled] == 0 && synced->rules[cooldown] == 1.25f);
    assert(synced->rules[numbers] == 1 && synced->rules[testShield] == 1);

    // Same-revision menu replies remain valid and update the visible rules.
    auto reply = packet;
    reply.rules[cooldown] = 2.0f;
    assert(pack::receive(reply) == pack::ReceiveStatus::Published);
    auto replied = pack::view();
    auto* repliedCustom = pack::find(*replied, "test:blue_smoke");
    assert(replied != first && repliedCustom && repliedCustom->rules[cooldown] == 2.0f);

    // Older revisions and corrupt payloads leave the current view untouched.
    auto stale = packet;
    stale.registryRevision = 2;
    assert(pack::receive(stale) == pack::ReceiveStatus::Stale);
    assert(pack::view() == replied);
    auto corrupt = packet;
    corrupt.registryRevision = 5;
    corrupt.catalog[0] = 'X';
    assert(pack::receive(corrupt) == pack::ReceiveStatus::Invalid);
    assert(pack::view() == replied);
    auto invalidRules = packet;
    invalidRules.registryRevision = 5;
    invalidRules.rules[smokeRadius] = std::numeric_limits<float>::quiet_NaN();
    assert(pack::receive(invalidRules) == pack::ReceiveStatus::Invalid);
    assert(pack::view() == replied);

    // A new session isolates the old view even when its registry revision is lower.
    auto nextSession = packet;
    nextSession.session = 8;
    nextSession.registryRevision = 1;
    assert(pack::receive(nextSession) == pack::ReceiveStatus::Published);
    auto isolated = pack::view();
    assert(isolated != replied && !isolated->items.empty());
    auto* isolatedCustom = pack::find(*isolated, "test:blue_smoke");
    assert(isolatedCustom && isolatedCustom->rules[cooldown] == 1.25f);
    std::vector<char> oversized(Settings::MaxCatalogBytes + 1, 'x');
    pack::Catalog decoded;
    assert(!pack::decode(oversized, decoded, &error));

    pack::Catalog roundTrip;
    assert(pack::decode(packet.catalog, roundTrip, &error));
    assert(roundTrip.packs.size() == 1 && roundTrip.items.size() == 2);
    assert(roundTrip.items[1].effects == catalog.items[1].effects);
    assert(roundTrip.items[1].physics == catalog.items[1].physics);
    assert(roundTrip.items[1].sounds == catalog.items[1].sounds);

    pack::publish(catalog);
    auto authority = pack::authority();
    assert(authority && pack::find(*authority, "test:blue_smoke"));
    pack::clearView();
    assert(pack::view() != nullptr && pack::view()->items.empty());

    fs::remove_all(dir, ec);
    std::puts("PASS: registry loading, validation, same-revision replies, session isolation and stale rejection");
}
