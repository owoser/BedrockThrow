// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "config/Rules.h"
#include "protocol/Settings.h"
#include <nlohmann/json.hpp>
#include <cstdint>
#include <filesystem>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace bt::pack {

inline constexpr size_t MaxItems = 64;

struct MenuField {
    std::string key, label, control;
    float min = 0, max = 0, step = 0;
};

struct Item {
    std::string id, flight, name, pack, trigger, smokeParticle;
    Kind kind = Unknown;
    Rules rules, defaults;
    bool visible = true;
    int order = 0;
    std::vector<MenuField> fields;
    std::map<std::string, std::string> sounds;
    nlohmann::json physics, effects;
};

struct Info {
    std::string id, name, version, description;
    std::vector<std::string> authors;
};

struct Catalog {
    std::vector<Item> items;
    std::vector<Info> packs;
    std::vector<std::string> warnings;
};

std::shared_ptr<Catalog const> authority();
std::shared_ptr<Catalog const> view();
Item const* find(Catalog const& catalog, std::string_view id);
enum class ReceiveStatus : std::uint8_t { Published, Stale, Invalid, Incomplete };
void clearView();
ReceiveStatus receive(Settings::Data const& data);

// Runtime integration helpers. authority() and view() remain non-null even
// before the first registry has been loaded.
bool activate(); // host::prepare() + read host::compiled()/registry.json; keeps last good catalog
bool loadFile(std::filesystem::path const& file, Catalog& output, std::string* error = nullptr);
bool encode(Catalog const& catalog, std::vector<char>& output, std::string* error = nullptr);
bool decode(std::vector<char> const& input, Catalog& output, std::string* error = nullptr);
bool write(Catalog const& catalog, Settings::Data& data);
bool read(Settings::Data const& data, Catalog& output, std::string* error = nullptr);
void publish(Catalog catalog);

} // namespace bt::pack
