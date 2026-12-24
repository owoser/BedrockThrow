// SPDX-License-Identifier: GPL-3.0-only
#include "pack/Registry.h"
#include "pack/Host.h"
#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <limits>
#include <mutex>
#include <system_error>
#include <unordered_set>

namespace bt::pack {
namespace {
constexpr size_t MaxPacks = 64;
constexpr size_t MaxWarnings = 128;
constexpr size_t MaxFields = 256;
constexpr size_t MaxSounds = 128;
constexpr uintmax_t MaxRegistryFile = 2u * 1024u * 1024u;
constexpr size_t MaxShort = 127;
constexpr size_t MaxText = 1024;
constexpr size_t MaxDescription = 4096;

std::mutex catalogMutex;
std::shared_ptr<Catalog const> authorityState;
std::shared_ptr<Catalog const> viewState;
uint32_t viewRevision = 0;
uint32_t viewSession = 0;

std::shared_ptr<Catalog const> emptyCatalog() {
    static auto empty = std::make_shared<Catalog>();
    return empty;
}

bool finiteNumber(nlohmann::json const& value, float& output) {
    double number = 0;
    if (value.is_boolean())
        number = value.get<bool>() ? 1.0 : 0.0;
    else if (value.is_number())
        number = value.get<double>();
    else
        return false;
    if (!std::isfinite(number) || number < -std::numeric_limits<float>::max() ||
        number > (std::numeric_limits<float>::max)())
        return false;
    output = static_cast<float>(number);
    return std::isfinite(output);
}

bool integerNumber(nlohmann::json const& value, int& output) {
    if (value.is_number_unsigned()) {
        auto number = value.get<uint64_t>();
        if (number > uint64_t((std::numeric_limits<int>::max)())) return false;
        output = static_cast<int>(number);
        return true;
    }
    if (value.is_number_integer()) {
        auto number = value.get<int64_t>();
        if (number < (std::numeric_limits<int>::min)() || number > (std::numeric_limits<int>::max)()) return false;
        output = static_cast<int>(number);
        return true;
    }
    if (value.is_number_float()) {
        double number = value.get<double>();
        if (!std::isfinite(number) || std::floor(number) != number ||
            number < (std::numeric_limits<int>::min)() || number > (std::numeric_limits<int>::max)())
            return false;
        output = static_cast<int>(number);
        return true;
    }
    return false;
}

bool readString(nlohmann::json const& object, char const* key, std::string& output, size_t limit, bool required,
                std::string* error = nullptr) {
    auto it = object.find(key);
    if (it == object.end()) {
        if (!required) return true;
        if (error) *error = std::string("missing ") + key;
        return false;
    }
    if (!it->is_string()) {
        if (error) *error = std::string("invalid ") + key;
        return false;
    }
    output = it->get<std::string>();
    if (output.size() > limit || output.find('\0') != std::string::npos) {
        if (error) *error = std::string("invalid ") + key;
        return false;
    }
    return true;
}

rule::Field const* fieldByName(std::string_view name) {
    for (auto const& f : rule::fields)
        if (name == f.name) return &f;
    return nullptr;
}

bool parseRules(nlohmann::json const& object, Rules& output, std::string* error = nullptr) {
    if (!object.is_object()) {
        if (error) *error = "rules is not an object";
        return false;
    }
    Rules result;
    for (auto const& [name, value] : object.items()) {
        auto field = fieldByName(name);
        if (!field) {
            if (error) *error = "unknown rule " + name;
            return false;
        }
        float number = 0;
        if (!finiteNumber(value, number)) {
            if (error) *error = "invalid rule " + name;
            return false;
        }
        // Packs may leave these at the runtime default, but cannot replace
        // global/debug policy or the per-session test shield through an item.
        if ((field->page == rule::General || field->page == rule::Debug) &&
            std::abs(number - field->initial) > .001f) {
            if (error) *error = "pack attempted to edit global/debug rule " + name;
            return false;
        }
        result[field->key] = number;
    }
    if (auto reason = result.error()) {
        if (error) *error = reason;
        return false;
    }
    output = result;
    return true;
}

bool parseKind(std::string_view name, Kind& output) {
    if (name == "frag") output = Frag;
    else if (name == "smoke") output = Smoke;
    else if (name == "flash") output = Flash;
    else if (name == "bottle") output = Bottle;
    else return false;
    return true;
}

bool isItemPage(rule::Page page) {
    return (page >= rule::M67 && page <= rule::Molotov) || page == rule::Physics ||
           page == rule::Perception;
}

bool parseMenuField(nlohmann::json const& object, MenuField& output, std::string* error) {
    if (!object.is_object()) {
        if (error) *error = "menu field is not an object";
        return false;
    }
    std::string key;
    if (!readString(object, "key", key, 64, true, error)) return false;
    auto field = fieldByName(key);
    if (!field) {
        if (error) *error = "unknown field key " + key;
        return false;
    }
    if (!isItemPage(field->page)) {
        if (error) *error = "menu field cannot edit global or debug policy";
        return false;
    }
    output.key = key;
    if (!readString(object, "label", output.label, 128, false, error)) return false;
    if (output.label.empty()) output.label = field->title;
    if (!readString(object, "control", output.control, 32, false, error)) return false;
    if (output.control.empty()) output.control = field->toggle() ? "toggle" : "slider";
    output.min = field->lo;
    output.max = field->hi;
    output.step = field->step;
    for (auto const& [name, target] : {std::pair{"min", &output.min}, std::pair{"max", &output.max},
                                       std::pair{"step", &output.step}}) {
        if (auto it = object.find(name); it != object.end()) {
            if (!finiteNumber(*it, *target)) {
                if (error) *error = std::string("invalid menu field ") + name;
                return false;
            }
        }
    }
    if (output.step <= 0 || output.min > output.max || !std::isfinite(output.step)) {
        if (error) *error = "invalid menu field range";
        return false;
    }
    return true;
}

bool parseItem(nlohmann::json const& object, Catalog& catalog, std::string* error) {
    if (!object.is_object()) {
        if (error) *error = "item is not an object";
        return false;
    }
    Item item;
    if (!readString(object, "id", item.id, MaxShort, true, error) || item.id.empty()) {
        if (error && error->empty()) *error = "empty item id";
        return false;
    }
    std::string kind;
    if (!readString(object, "kind", kind, 16, true, error) || !parseKind(kind, item.kind)) {
        if (error && error->empty()) *error = "invalid item kind";
        return false;
    }
    if (!readString(object, "flight", item.flight, MaxShort, false, error)) return false;
    if (item.flight.empty()) {
        if (item.kind <= Bottle && item.id == std::string(ids[size_t(item.kind)]))
            item.flight = actors[size_t(item.kind)];
        else if (auto colon = item.id.find(':'); colon != std::string::npos)
            item.flight = item.id.substr(0, colon + 1) + item.id.substr(colon + 1) + "_flight";
        else
            item.flight = item.id + "_flight";
        if (item.flight.size() > MaxShort) {
            if (error) *error = "flight id too long";
            return false;
        }
    }
    if (!readString(object, "name", item.name, 128, false, error)) return false;
    if (item.name.empty()) item.name = item.id;
    if (!readString(object, "pack", item.pack, MaxShort, false, error)) return false;
    if (item.pack.empty()) {
        auto colon = item.id.find(':');
        item.pack = colon == std::string::npos ? std::string("default") : item.id.substr(0, colon);
    }
    if (!readString(object, "trigger", item.trigger, 32, false, error)) return false;
    if (item.trigger.empty()) item.trigger = item.kind == Bottle ? "impact" : "timer";
    if (!readString(object, "smoke_particle", item.smokeParticle, MaxShort, false, error)) return false;

    if (!object.contains("defaults") && !object.contains("rules")) {
        if (error) *error = "missing item rules";
        return false;
    }
    nlohmann::json defaults = object.contains("defaults") ? object["defaults"] : object["rules"];
    if (!parseRules(defaults, item.defaults, error)) return false;
    if (object.contains("rules")) {
        if (!parseRules(object["rules"], item.rules, error)) return false;
    } else {
        item.rules = item.defaults;
    }

    if (auto it = object.find("physics"); it != object.end()) {
        if (!it->is_object()) {
            if (error) *error = "physics is not an object";
            return false;
        }
        item.physics = *it;
    } else {
        item.physics = nlohmann::json::object();
    }
    if (auto it = object.find("effects"); it != object.end()) {
        if (!it->is_object()) {
            if (error) *error = "effects is not an object";
            return false;
        }
        item.effects = *it;
    } else {
        item.effects = nlohmann::json::object();
    }

    if (auto it = object.find("menu"); it != object.end()) {
        if (!it->is_object()) {
            if (error) *error = "menu is not an object";
            return false;
        }
        if (auto visible = it->find("visible"); visible != it->end()) {
            if (!visible->is_boolean()) {
                if (error) *error = "invalid menu.visible";
                return false;
            }
            item.visible = visible->get<bool>();
        }
        if (auto order = it->find("order"); order != it->end()) {
            if (!integerNumber(*order, item.order)) {
                if (error) *error = "invalid menu.order";
                return false;
            }
        }
        if (auto fields = it->find("fields"); fields != it->end()) {
            if (!fields->is_array() || fields->size() > MaxFields) {
                if (error) *error = "invalid menu.fields";
                return false;
            }
            std::unordered_set<std::string> seen;
            for (auto const& value : *fields) {
                MenuField field;
                if (!parseMenuField(value, field, error)) return false;
                if (!seen.insert(field.key).second) {
                    if (error) *error = "duplicate menu field " + field.key;
                    return false;
                }
                item.fields.push_back(std::move(field));
            }
        }
    }

    nlohmann::json const* sounds = nullptr;
    if (auto it = object.find("sounds"); it != object.end()) sounds = &*it;
    else if (auto display = object.find("display"); display != object.end() && display->is_object()) {
        if (auto nested = display->find("sounds"); nested != display->end()) sounds = &*nested;
    }
    if (sounds) {
        if (!sounds->is_object() || sounds->size() > MaxSounds) {
            if (error) *error = "invalid sounds map";
            return false;
        }
        for (auto const& [key, value] : sounds->items()) {
            if (key.empty() || key.size() > 64 || !value.is_string()) {
                if (error) *error = "invalid sound entry";
                return false;
            }
            auto path = value.get<std::string>();
            if (path.size() > 256 || path.find('\0') != std::string::npos) {
                if (error) *error = "sound path too long";
                return false;
            }
            item.sounds.emplace(key, std::move(path));
        }
    }
    if (catalog.items.size() >= 64) {
        if (error) *error = "too many items";
        return false;
    }
    for (auto const& existing : catalog.items) {
        if (existing.id == item.id) {
            if (error) *error = "duplicate item id " + item.id;
            return false;
        }
    }
    catalog.items.push_back(std::move(item));
    return true;
}

bool loadJsonFile(std::filesystem::path const& file, nlohmann::json& output, std::string* error) {
    std::error_code ec;
    auto size = std::filesystem::file_size(file, ec);
    if (ec || size > MaxRegistryFile) {
        if (error) *error = ec ? "cannot read registry file" : "registry file too large";
        return false;
    }
    std::ifstream input(file, std::ios::binary);
    if (!input) {
        if (error) *error = "cannot open registry file";
        return false;
    }
    std::string text(size, '\0');
    if (size && !input.read(text.data(), std::streamsize(size))) {
        if (error) *error = "cannot read registry file";
        return false;
    }
    output = nlohmann::json::parse(text, nullptr, false);
    if (output.is_discarded() || !output.is_object()) {
        if (error) *error = "invalid registry JSON";
        return false;
    }
    return true;
}

struct Writer {
    std::vector<char>& bytes;
    size_t limit = 0;
    bool ok = true;

    void raw(void const* source, size_t count) {
        if (!ok || bytes.size() > limit || count > limit - bytes.size()) {
            ok = false;
            return;
        }
        auto begin = static_cast<char const*>(source);
        bytes.insert(bytes.end(), begin, begin + count);
    }
    void u8(uint8_t value) { raw(&value, sizeof(value)); }
    void u32(uint32_t value) {
        std::array<unsigned char, 4> bytes{};
        for (unsigned i = 0; i < 4; ++i) bytes[i] = static_cast<unsigned char>(value >> (8 * i));
        raw(bytes.data(), bytes.size());
    }
    void i32(int32_t value) { u32(std::bit_cast<uint32_t>(value)); }
    void f32(float value) {
        static_assert(sizeof(float) == 4 && std::numeric_limits<float>::is_iec559);
        u32(std::bit_cast<uint32_t>(value));
    }
    void text(std::string_view value) {
        if (value.size() > std::numeric_limits<uint32_t>::max()) {
            ok = false;
            return;
        }
        u32(static_cast<uint32_t>(value.size()));
        raw(value.data(), value.size());
    }
    void json(nlohmann::json const& value) { text(value.dump(-1, ' ', false, nlohmann::json::error_handler_t::replace)); }
};

struct Reader {
    char const* data = nullptr;
    size_t size = 0, position = 0;
    bool ok = true;

    bool raw(void* destination, size_t count) {
        if (!ok || count > size - position) {
            ok = false;
            return false;
        }
        std::memcpy(destination, data + position, count);
        position += count;
        return true;
    }
    uint8_t u8() {
        uint8_t value = 0;
        raw(&value, sizeof(value));
        return value;
    }
    uint32_t u32() {
        std::array<unsigned char, 4> bytes{};
        if (!raw(bytes.data(), bytes.size())) return 0;
        uint32_t value = 0;
        for (unsigned i = 0; i < 4; ++i) value |= uint32_t(bytes[i]) << (8 * i);
        return value;
    }
    int32_t i32() { return std::bit_cast<int32_t>(u32()); }
    float f32() { return std::bit_cast<float>(u32()); }
    std::string text(size_t limit) {
        auto count = u32();
        if (!ok || count > limit || count > size - position) {
            ok = false;
            return {};
        }
        std::string value(data + position, count);
        position += count;
        if (value.find('\0') != std::string::npos) {
            ok = false;
            return {};
        }
        return value;
    }
    nlohmann::json json(size_t limit) {
        auto textValue = text(limit);
        if (!ok) return {};
        auto parsed = nlohmann::json::parse(textValue, nullptr, false);
        if (parsed.is_discarded() || !parsed.is_object()) {
            ok = false;
            return {};
        }
        return parsed;
    }
};

void writeRules(Writer& out, Rules const& rules) {
    for (auto const& field : rule::fields) out.f32(rules[field.key]);
}

bool readRules(Reader& in, Rules& rules) {
    for (auto const& field : rule::fields) {
        float value = in.f32();
        if (!in.ok) return false; // Rules::error below owns ranges, precision and relations.
        rules[field.key] = value;
    }
    return !rules.error();
}

bool validateCatalog(Catalog const& catalog, std::string* error) {
    if (catalog.items.size() > 64 || catalog.packs.size() > MaxPacks || catalog.warnings.size() > MaxWarnings) {
        if (error) *error = "catalog exceeds limits";
        return false;
    }
    std::unordered_set<std::string> ids;
    for (auto const& item : catalog.items) {
        if (item.id.empty() || item.id.size() > MaxShort || item.id.find('\0') != std::string::npos ||
            !ids.insert(item.id).second || item.kind < Frag || item.kind > Bottle) {
            if (error) *error = "invalid or duplicate item";
            return false;
        }
        if (item.flight.size() > MaxShort || item.name.size() > 128 || item.pack.size() > MaxShort ||
            item.trigger.size() > 32 || item.smokeParticle.size() > MaxShort || item.fields.size() > MaxFields ||
            item.sounds.size() > MaxSounds) {
            if (error) *error = "item field exceeds limit";
            return false;
        }
        if (item.rules.error() || item.defaults.error()) {
            if (error) *error = "invalid item rules";
            return false;
        }
        for (auto const& field : item.fields) {
            auto known = fieldByName(field.key);
            if (!known || !isItemPage(known->page) || field.step <= 0 || field.min > field.max ||
                !std::isfinite(field.min) || !std::isfinite(field.max) || !std::isfinite(field.step)) {
                if (error) *error = "invalid menu field";
                return false;
            }
        }
    }
    return true;
}

} // namespace

std::shared_ptr<Catalog const> authority() {
    std::lock_guard lock(catalogMutex);
    return authorityState ? authorityState : emptyCatalog();
}

std::shared_ptr<Catalog const> view() {
    std::lock_guard lock(catalogMutex);
    return viewState ? viewState : emptyCatalog();
}

Item const* find(Catalog const& catalog, std::string_view id) {
    for (auto const& item : catalog.items)
        if (item.id == id) return &item;
    return nullptr;
}

void clearView() {
    std::lock_guard lock(catalogMutex);
    viewState.reset();
    viewRevision = 0;
    viewSession = 0;
}

void publish(Catalog catalog) {
    std::string error;
    if (!validateCatalog(catalog, &error)) return;
    auto next = std::make_shared<Catalog const>(std::move(catalog));
    std::lock_guard lock(catalogMutex);
    authorityState = std::move(next);
}

bool loadFile(std::filesystem::path const& file, Catalog& output, std::string* error) {
    nlohmann::json root;
    if (!loadJsonFile(file, root, error)) return false;
    if (!root.contains("format_version") || !root["format_version"].is_number_integer() ||
        root["format_version"].get<int64_t>() != 1) {
        if (error) *error = "unsupported registry format_version";
        return false;
    }
    Catalog result;
    if (auto packs = root.find("packs"); packs != root.end()) {
        if (!packs->is_array() || packs->size() > MaxPacks) {
            if (error) *error = "invalid packs";
            return false;
        }
        std::unordered_set<std::string> ids;
        for (auto const& value : *packs) {
            if (!value.is_object()) {
                if (error) *error = "pack is not an object";
                return false;
            }
            Info info;
            if (!readString(value, "id", info.id, MaxShort, true, error) || info.id.empty() ||
                !readString(value, "name", info.name, 128, true, error) ||
                !readString(value, "version", info.version, 64, true, error) ||
                !readString(value, "description", info.description, MaxDescription, false, error)) {
                return false;
            }
            if (!ids.insert(info.id).second) {
                if (error) *error = "duplicate pack id " + info.id;
                return false;
            }
            if (auto authors = value.find("authors"); authors != value.end()) {
                if (!authors->is_array() || authors->size() > 32) {
                    if (error) *error = "invalid pack authors";
                    return false;
                }
                for (auto const& author : *authors) {
                    if (!author.is_string()) {
                        if (error) *error = "invalid pack author";
                        return false;
                    }
                    auto name = author.get<std::string>();
                    if (name.size() > 128 || name.find('\0') != std::string::npos) {
                        if (error) *error = "pack author too long";
                        return false;
                    }
                    info.authors.push_back(std::move(name));
                }
            }
            result.packs.push_back(std::move(info));
        }
    }
    if (auto warnings = root.find("warnings"); warnings != root.end()) {
        if (!warnings->is_array() || warnings->size() > MaxWarnings) {
            if (error) *error = "invalid warnings";
            return false;
        }
        for (auto const& warning : *warnings) {
            if (!warning.is_string()) {
                if (error) *error = "invalid warning";
                return false;
            }
            auto text = warning.get<std::string>();
            if (text.size() > 512 || text.find('\0') != std::string::npos) {
                if (error) *error = "warning too long";
                return false;
            }
            result.warnings.push_back(std::move(text));
        }
    }
    if (!root.contains("items") || !root["items"].is_array()) {
        if (error) *error = "missing items";
        return false;
    }
    if (root["items"].size() > 64) {
        if (error) *error = "too many items";
        return false;
    }
    for (auto const& value : root["items"])
        if (!parseItem(value, result, error)) return false;
    if (!validateCatalog(result, error)) return false;
    output = std::move(result);
    return true;
}

bool activate() {
    if (!bt::host::prepare()) return false;
    Catalog loaded;
    std::string error;
    auto file = bt::host::compiled() / "registry.json";
    if (!loadFile(file, loaded, &error) || loaded.items.empty()) return false;
    publish(std::move(loaded));
    return true;
}

bool encode(Catalog const& catalog, std::vector<char>& output, std::string* error) {
    output.clear();
    if (!validateCatalog(catalog, error)) return false;
    output.reserve(std::min<size_t>(8192, Settings::MaxCatalogBytes));
    Writer out{output, Settings::MaxCatalogBytes, true};
    out.raw("BTR1", 4);
    out.u32(static_cast<uint32_t>(catalog.packs.size()));
    for (auto const& info : catalog.packs) {
        out.text(info.id);
        out.text(info.name);
        out.text(info.version);
        out.text(info.description);
        out.u32(static_cast<uint32_t>(info.authors.size()));
        for (auto const& author : info.authors) out.text(author);
    }
    out.u32(static_cast<uint32_t>(catalog.warnings.size()));
    for (auto const& warning : catalog.warnings) out.text(warning);
    out.u32(static_cast<uint32_t>(catalog.items.size()));
    for (auto const& item : catalog.items) {
        out.text(item.id);
        out.text(item.flight);
        out.text(item.name);
        out.text(item.pack);
        out.text(item.trigger);
        out.text(item.smokeParticle);
        out.u8(static_cast<uint8_t>(item.kind));
        out.u8(item.visible ? 1 : 0);
        out.i32(item.order);
        writeRules(out, item.rules);
        writeRules(out, item.defaults);
        out.u32(static_cast<uint32_t>(item.fields.size()));
        for (auto const& field : item.fields) {
            out.text(field.key);
            out.text(field.label);
            out.text(field.control);
            out.f32(field.min);
            out.f32(field.max);
            out.f32(field.step);
        }
        out.u32(static_cast<uint32_t>(item.sounds.size()));
        for (auto const& [key, value] : item.sounds) {
            out.text(key);
            out.text(value);
        }
        out.json(item.physics);
        out.json(item.effects);
    }
    if (!out.ok) {
        output.clear();
        if (error) *error = "catalog snapshot exceeds bounded packet limit";
        return false;
    }
    return true;
}

bool write(Catalog const& catalog, Settings::Data& data) {
    std::string error;
    if (!encode(catalog, data.catalog, &error)) return false;
    data.registryRevision = data.revision;
    return true;
}

bool decode(std::vector<char> const& input, Catalog& output, std::string* error) {
    if (input.empty() || input.size() > Settings::MaxCatalogBytes) {
        if (error) *error = "empty or oversized catalog snapshot";
        return false;
    }
    Reader in{input.data(), input.size()};
    std::array<char, 4> magic{};
    if (!in.raw(magic.data(), magic.size()) || std::string_view(magic.data(), magic.size()) != "BTR1") {
        if (error) *error = "bad catalog magic";
        return false;
    }
    Catalog result;
    auto packs = in.u32();
    if (!in.ok || packs > MaxPacks) {
        if (error) *error = "invalid pack count";
        return false;
    }
    for (uint32_t i = 0; i < packs; ++i) {
        Info info;
        info.id = in.text(MaxShort);
        info.name = in.text(128);
        info.version = in.text(64);
        info.description = in.text(MaxDescription);
        auto authors = in.u32();
        if (!in.ok || authors > 32) {
            if (error) *error = "invalid authors";
            return false;
        }
        for (uint32_t j = 0; j < authors; ++j) info.authors.push_back(in.text(128));
        if (!in.ok || info.id.empty() || info.name.empty() || info.version.empty()) {
            if (error) *error = "invalid pack info";
            return false;
        }
        result.packs.push_back(std::move(info));
    }
    auto warnings = in.u32();
    if (!in.ok || warnings > MaxWarnings) {
        if (error) *error = "invalid warnings";
        return false;
    }
    for (uint32_t i = 0; i < warnings; ++i) result.warnings.push_back(in.text(512));
    auto items = in.u32();
    if (!in.ok || items > 64) {
        if (error) *error = "invalid item count";
        return false;
    }
    for (uint32_t i = 0; i < items; ++i) {
        Item item;
        item.id = in.text(MaxShort);
        item.flight = in.text(MaxShort);
        item.name = in.text(128);
        item.pack = in.text(MaxShort);
        item.trigger = in.text(32);
        item.smokeParticle = in.text(MaxShort);
        auto kind = in.u8();
        if (!in.ok || kind > Bottle) {
            if (error) *error = "invalid item kind";
            return false;
        }
        item.kind = static_cast<Kind>(kind);
        auto visible = in.u8();
        if (!in.ok || visible > 1) {
            if (error) *error = "invalid item visibility";
            return false;
        }
        item.visible = visible != 0;
        item.order = in.i32();
        if (!readRules(in, item.rules) || !readRules(in, item.defaults)) {
            if (error) *error = "invalid synced rules";
            return false;
        }
        auto fields = in.u32();
        if (!in.ok || fields > MaxFields) {
            if (error) *error = "invalid field count";
            return false;
        }
        for (uint32_t j = 0; j < fields; ++j) {
            MenuField field;
            field.key = in.text(64);
            field.label = in.text(128);
            field.control = in.text(32);
            field.min = in.f32();
            field.max = in.f32();
            field.step = in.f32();
            if (!in.ok) {
                if (error) *error = "invalid synced field";
                return false;
            }
            item.fields.push_back(std::move(field));
        }
        auto sounds = in.u32();
        if (!in.ok || sounds > MaxSounds) {
            if (error) *error = "invalid sound count";
            return false;
        }
        for (uint32_t j = 0; j < sounds; ++j) {
            auto key = in.text(64);
            auto value = in.text(256);
            if (!in.ok || key.empty()) {
                if (error) *error = "invalid synced sound";
                return false;
            }
            item.sounds.emplace(std::move(key), std::move(value));
        }
        item.physics = in.json(64u * 1024u);
        item.effects = in.json(96u * 1024u);
        if (!in.ok) {
            if (error) *error = "invalid synced JSON";
            return false;
        }
        result.items.push_back(std::move(item));
    }
    if (!in.ok || in.position != in.size) {
        if (error) *error = "trailing catalog bytes";
        return false;
    }
    if (!validateCatalog(result, error)) return false;
    output = std::move(result);
    return true;
}

bool read(Settings::Data const& data, Catalog& output, std::string* error) {
    return decode(data.catalog, output, error);
}

ReceiveStatus receive(Settings::Data const& data) {
    if (data.catalog.empty() || data.rules.error()) return ReceiveStatus::Invalid;
    Catalog decoded;
    std::string error;
    if (!read(data, decoded, &error)) return ReceiveStatus::Invalid;
    if (decoded.items.empty()) return ReceiveStatus::Incomplete;
    for (auto& item : decoded.items) {
        for (auto const& field : rule::fields) {
            if (field.page == rule::General || field.page == rule::Debug) item.rules[field.key] = data.rules[field.key];
        }
        if (item.rules.error()) return ReceiveStatus::Invalid;
    }
    auto next = std::make_shared<Catalog const>(std::move(decoded));
    std::lock_guard lock(catalogMutex);
    if (viewState && viewSession == data.session && data.registryRevision < viewRevision) {
        return ReceiveStatus::Stale;
    }
    viewSession = data.session;
    viewRevision = data.registryRevision;
    viewState = std::move(next);
    return ReceiveStatus::Published;
}

} // namespace bt::pack
