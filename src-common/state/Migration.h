// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "config/Rules.h"
#include <nlohmann/json.hpp>
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <limits>
#include <map>
#include <string>
#include <string_view>
#include <vector>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <Windows.h>
#endif

namespace bt::migration {
namespace fs = std::filesystem;
using rule::Field;
using rule::Rules;

inline constexpr std::size_t MaxSaveBytes = 512u * 1024u;
inline constexpr std::size_t MaxItemId = 127;

struct ItemState {
    Kind kind = Unknown;
    Rules rules;
};
struct State {
    Rules global;
    std::map<std::string, ItemState> items;
    int schema = 7;
};

inline bool fail(std::string* error, std::string message) {
    if (error) *error = std::move(message);
    return false;
}
inline bool isGlobal(Field const& field) { return field.page == rule::General || field.page == rule::Debug; }
inline bool same(float a, float b) { return std::abs(a - b) <= .0001f; }
inline bool sameItemRules(Rules const& a, Rules const& b) {
    for (auto const& field : rule::fields)
        if (!isGlobal(field) && !same(a[field.key], b[field.key])) return false;
    return true;
}
inline bool validItemId(std::string_view id) {
    return !id.empty() && id.size() <= MaxItemId && id.find('\0') == std::string_view::npos;
}
inline char const* kindName(Kind kind) {
    switch (kind) {
    case Frag: return "frag";
    case Smoke: return "smoke";
    case Flash: return "flash";
    case Bottle: return "bottle";
    default: return "";
    }
}
inline bool parseKind(std::string_view name, Kind& kind) {
    if (name == "frag") kind = Frag;
    else if (name == "smoke") kind = Smoke;
    else if (name == "flash") kind = Flash;
    else if (name == "bottle") kind = Bottle;
    else return false;
    return true;
}
inline bool number(nlohmann::json const& value, float& output) {
    if (value.is_boolean()) {
        output = value.get<bool>() ? 1.f : 0.f;
        return true;
    }
    if (!value.is_number()) return false;
    auto v = value.get<double>();
    if (!std::isfinite(v) || v < -double((std::numeric_limits<float>::max)()) ||
        v > double((std::numeric_limits<float>::max)()))
        return false;
    output = static_cast<float>(v);
    return std::isfinite(output);
}
inline void roundRule(nlohmann::json& object, Field const& field, float value) {
    double scale = field.page == rule::Physics ? 10000000.0 : 100.0;
    double compact = std::round(double(value) * scale) / scale;
    object[field.name] = field.page == rule::Physics && float(compact) != value ? double(value) : compact;
}

inline bool readLegacyGlobal(nlohmann::json const& obj, Rules& result, std::string* error = nullptr) {
    auto schemaIt = obj.find("schema");
    if (schemaIt == obj.end() || !schemaIt->is_number_integer())
        return fail(error, "legacy schema missing or not integer");
    int schema = schemaIt->get<int>();
    if (schema < 1 || schema > 4) return fail(error, "legacy schema out of range");
    Rules r;
    for (auto const& field : rule::fields) {
        if (field.key == rule::testShield || field.key >= rule::bounce) continue;
        if (schema != 4 && field.key >= rule::splashUp && field.key <= rule::bottlePush && !obj.contains(field.name))
            continue;
        if (schema == 1 && !obj.contains(field.name) && rule::introducedInV2(field.key)) continue;
        auto it = obj.find(field.name);
        if (it == obj.end() || (!it->is_number() && !it->is_boolean()))
            return fail(error, std::string("legacy field missing or not numeric: ") + field.name);
        if (!number(*it, r[field.key])) return fail(error, std::string("legacy field out of float range: ") + field.name);
    }
    if (!rule::validateLoadedRules(r, schema)) return fail(error, "legacy rules validation failed");
    if (schema < 3 && r[rule::push] == 1) r[rule::push] = 0;
    r[rule::testShield] = 0;
    result = r;
    return true;
}

inline bool readGlobalPage(nlohmann::json const& object, Rules& result, std::string* error = nullptr) {
    if (!object.is_object()) return fail(error, "rules page is not an object");
    Rules r;
    for (auto const& field : rule::fields) {
        if (field.key == rule::testShield || !isGlobal(field)) continue;
        auto it = object.find(field.name);
        if (it == object.end()) continue;
        if (!number(*it, r[field.key])) return fail(error, std::string("global field invalid: ") + field.name);
    }
    if (r.error()) return fail(error, "global rules validation failed");
    r[rule::testShield] = 0;
    result = r;
    return true;
}

inline bool readItemRules(nlohmann::json const& object, Kind kind, int schema, Rules& result,
                          std::string* error = nullptr) {
    if (!object.is_object()) return fail(error, "item rules are not an object");
    (void)kind;
    Rules r;
    for (auto const& field : rule::fields) {
        if (isGlobal(field)) continue;
        if (schema < 7 && rule::introducedInV4(field.key)) continue;
        auto it = object.find(field.name);
        if (it == object.end()) continue;
        if (!number(*it, r[field.key])) return fail(error, std::string("item field invalid: ") + field.name);
    }
    if (!rule::validateLoadedRules(r, schema)) return fail(error, "item rules validation failed");
    result = r;
    return true;
}

inline bool readStateText(std::string_view text, State& output, std::string* error = nullptr) {
    if (text.empty()) return fail(error, "rules file is empty");
    if (text.size() > MaxSaveBytes) return fail(error, "rules file exceeds size limit");
    auto obj = nlohmann::json::parse(text.begin(), text.end(), nullptr, false);
    if (obj.is_discarded() || !obj.is_object() || !obj.contains("schema") || !obj["schema"].is_number_integer())
        return fail(error, "rules JSON malformed or missing integer schema");
    auto schemaValue = obj["schema"].get<std::int64_t>();
    if (schemaValue < 1 || schemaValue > 7) return fail(error, "schema out of supported range 1..7");
    int schema = static_cast<int>(schemaValue);
    State result;
    result.schema = schema;
    if (schema < 5) {
        if (!readLegacyGlobal(obj, result.global, error)) return false;
    } else {
        auto global = obj.find("rules");
        if (global == obj.end()) return fail(error, "rules page missing");
        if (!readGlobalPage(*global, result.global, error)) return false;
        if (auto items = obj.find("items"); items != obj.end()) {
            if (!items->is_object() || items->size() > 128) return fail(error, "items map invalid or too large");
            for (auto const& [id, value] : items->items()) {
                if (!validItemId(id) || !value.is_object()) return fail(error, "invalid item id or entry");
                std::string kindText;
                if (auto kind = value.find("kind"); kind != value.end() && kind->is_string())
                    kindText = kind->get<std::string>();
                Kind kind = Unknown;
                if (!parseKind(kindText, kind)) return fail(error, "invalid item kind for " + id);
                auto body = value.find("rules");
                nlohmann::json const* rulesObject = body != value.end() ? &*body : &value;
                Rules rules;
                if (!readItemRules(*rulesObject, kind, schema, rules, error)) return false;
                result.items.emplace(id, ItemState{kind, rules});
            }
        }
    }
    result.global.disableLegacySmokeEntityVisibility();
    output = std::move(result);
    return true;
}

inline bool readStateFile(fs::path const& src, State& output, std::string* error = nullptr) {
    if (src.empty()) return fail(error, "rules path is empty");
    std::ifstream file(src, std::ios::binary | std::ios::ate);
    if (!file) return fail(error, "cannot open rules file");
    auto length = file.tellg();
    if (length <= 0 || length > std::streamoff(MaxSaveBytes)) return fail(error, "rules file size invalid");
    std::string text(static_cast<std::size_t>(length), '\0');
    file.seekg(0);
    if (!file.read(text.data(), static_cast<std::streamsize>(text.size())))
        return fail(error, "cannot read rules file");
    return readStateText(text, output, error);
}

inline bool writeStateText(State const& state, std::string& output, std::string* error = nullptr) {
    if (state.global.error()) return fail(error, "global rules invalid");
    nlohmann::json obj = {{"schema", 7}, {"rules", nlohmann::json::object()}, {"items", nlohmann::json::object()}};
    for (auto const& field : rule::fields) {
        if (!isGlobal(field) || field.key == rule::testShield) continue;
        roundRule(obj["rules"], field, state.global[field.key]);
    }
    for (auto const& [id, item] : state.items) {
        if (!validItemId(id) || item.kind < Frag || item.kind > Bottle || item.rules.error())
            return fail(error, "invalid item state: " + id);
        nlohmann::json entry = {{"kind", kindName(item.kind)}, {"rules", nlohmann::json::object()}};
        for (auto const& field : rule::fields) {
            if (isGlobal(field)) continue;
            roundRule(entry["rules"], field, item.rules[field.key]);
        }
        obj["items"][id] = std::move(entry);
    }
    output = obj.dump(2) + '\n';
    return true;
}

inline bool saveStateFile(fs::path const& dst, State const& state, std::string* error = nullptr) {
    if (dst.empty()) return fail(error, "rules destination is empty");
    std::string text;
    if (!writeStateText(state, text, error)) return false;
    auto temp = dst;
    temp += ".tmp";
    std::error_code ec;
    if (!dst.parent_path().empty()) fs::create_directories(dst.parent_path(), ec);
    if (ec) return fail(error, "cannot create rules directory: " + ec.message());
    {
        std::ofstream out(temp, std::ios::binary | std::ios::trunc);
        if (!out) return fail(error, "cannot open temporary rules file");
        out << text;
        out.flush();
        if (!out) return fail(error, "cannot write temporary rules file");
    }
#ifdef _WIN32
    if (!MoveFileExW(temp.c_str(), dst.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        std::error_code ignored;
        fs::remove(temp, ignored);
        return fail(error, "cannot replace rules file");
    }
#else
    fs::rename(temp, dst, ec);
    if (ec) {
        fs::remove(temp, ec);
        return fail(error, "cannot replace rules file");
    }
#endif
    return true;
}

inline bool backupFile(fs::path const& file, std::string* error = nullptr) {
    if (file.empty()) return fail(error, "backup source path is empty");
    std::error_code ec;
    auto backup = file;
    backup += ".bak";
    if (!fs::exists(file, ec)) return !ec || fail(error, "cannot inspect backup source");
    auto temp = backup;
    temp += ".tmp";
    fs::copy_file(file, temp, fs::copy_options::overwrite_existing, ec);
    if (ec) return fail(error, "cannot copy rules backup: " + ec.message());
#ifdef _WIN32
    if (!MoveFileExW(temp.c_str(), backup.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        std::error_code ignored;
        fs::remove(temp, ignored);
        return fail(error, "cannot replace rules backup");
    }
#else
    fs::rename(temp, backup, ec);
    if (ec) {
        fs::remove(temp, ec);
        return fail(error, "cannot replace rules backup");
    }
#endif
    return true;
}

inline bool persistMigration(fs::path const& file, State const& state, std::string* error = nullptr) {
    if (!backupFile(file, error)) return false;
    return saveStateFile(file, state, error);
}

template <class Catalog>
inline bool migrateState(State& state, Catalog const& catalog, bool& changed, std::string* error = nullptr) {
    changed = false;
    if (catalog.items.empty()) return fail(error, "catalog is empty");
    int sourceSchema = state.schema;
    if (sourceSchema < 1 || sourceSchema > 7) return fail(error, "state schema out of supported range");
    State next = state;
    bool dirty = sourceSchema != 7;
    if (sourceSchema < 5) {
        std::map<std::string, ItemState> migrated;
        Rules base;
        for (auto const& item : catalog.items) {
            Rules rules = item.defaults;
            for (auto const& field : rule::fields) {
                if (isGlobal(field) || field.key >= rule::bounce) continue;
                if (!same(next.global[field.key], base[field.key])) rules[field.key] = next.global[field.key];
            }
            if (!sameItemRules(rules, item.defaults)) migrated[item.id] = {item.kind, rules};
        }
        for (auto const& field : rule::fields)
            if (!isGlobal(field)) next.global[field.key] = base[field.key];
        next.items = std::move(migrated);
        next.global[rule::testShield] = 0;
        dirty = true;
    }
    for (auto it = next.items.begin(); it != next.items.end();) {
        auto found = std::find_if(catalog.items.begin(), catalog.items.end(),
                                  [&](auto const& item) { return item.id == it->first; });
        if (found == catalog.items.end() || found->kind != it->second.kind) {
            it = next.items.erase(it);
            dirty = true;
            continue;
        }
        Rules normalized = found->defaults;
        for (auto const& field : rule::fields) {
            if (isGlobal(field)) continue;
            if (sourceSchema < 6 && field.key >= rule::bounce) continue;
            if (sourceSchema < 7 && rule::introducedInV4(field.key)) continue;
            normalized[field.key] = it->second.rules[field.key];
        }
        if (sourceSchema < 7) {
            normalized.deriveLegacyCurves();
            normalized.clampLegacyFlashRadii();
        }
        if (normalized.error() || sameItemRules(normalized, found->defaults)) {
            it = next.items.erase(it);
            dirty = true;
            continue;
        }
        if (normalized.value != it->second.rules.value) {
            it->second.rules = normalized;
            dirty = true;
        }
        ++it;
    }
    if (next.global[rule::smokeHidePlayers] != 0.f || next.global[rule::smokeHideMobs] != 0.f) dirty = true;
    next.global.disableLegacySmokeEntityVisibility();
    next.schema = 7;
    state = std::move(next);
    changed = dirty;
    return true;
}
} // namespace bt::migration
