// SPDX-License-Identifier: GPL-3.0-only
#include "Panel.h"
#include "pack/Registry.h"
#include "pack/Host.h"
#include "protocol/Settings.h"
#include "mc/world/actor/player/Player.h"
#include "ll/api/mod/NativeMod.h"
#include "mc/world/level/Level.h"
#include <nlohmann/json.hpp>
#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <limits>
#include <map>
#include <string>
#include <unordered_set>
#include <vector>
#ifdef _WIN32
#include <Windows.h>
#endif

namespace bt::panel {
using namespace rule;

namespace fs = std::filesystem;
namespace {
constexpr size_t MaxSaveBytes = 512u * 1024u;
constexpr size_t MaxItemId = 127;

struct ItemState {
    Kind kind = Unknown;
    Rules rules;
};
struct State {
    Rules global;
    std::map<std::string, ItemState> items;
    int schema = 7;
};

State live;
std::unordered_set<uint32_t> protectedSessions;
Level* active = nullptr;
uint32_t revision = 0;
bool remoteEdit = true;
fs::path path;
std::vector<char> cachedCatalog;
uint32_t cachedRevision = 0;
bool cacheValid = false;

auto root() { return ll::mod::NativeMod::current()->getConfigDir(); }
auto& log() { return ll::mod::NativeMod::current()->getLogger(); }

bool isGlobal(Field const& field) { return field.page == General || field.page == Debug; }
char const* kindName(Kind kind) {
    switch (kind) {
    case Frag: return "frag";
    case Smoke: return "smoke";
    case Flash: return "flash";
    case Bottle: return "bottle";
    default: return "";
    }
}
bool parseKind(std::string_view name, Kind& kind) {
    if (name == "frag") kind = Frag;
    else if (name == "smoke") kind = Smoke;
    else if (name == "flash") kind = Flash;
    else if (name == "bottle") kind = Bottle;
    else return false;
    return true;
}
bool same(float a, float b) { return std::abs(a - b) <= .0001f; }
bool sameItemRules(Rules const& a, Rules const& b) {
    for (auto const& field : fields)
        if (!isGlobal(field) && !same(a[field.key], b[field.key])) return false;
    return true;
}
bool validItemId(std::string_view id) {
    return !id.empty() && id.size() <= MaxItemId && id.find('\0') == std::string_view::npos;
}

bool number(nlohmann::json const& value, float& output) {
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
void roundRule(nlohmann::json& object, Field const& field, float value) {
    // Physics sliders step by hundredths, but pack coefficients may be more precise.
    double scale = field.page == Physics ? 10000000.0 : 100.0;
    double compact = std::round(double(value) * scale) / scale;
    object[field.name] = field.page == Physics && float(compact) != value ? double(value) : compact;
}

bool readLegacyGlobal(nlohmann::json const& obj, Rules& result) {
    int schema = obj["schema"];
    if (schema < 1 || schema > 4) return false;
    Rules r;
    for (auto const& field : fields) {
        if (field.key == testShield || field.key >= bounce) continue;
        if (schema != 4 && field.key >= splashUp && field.key <= bottlePush && !obj.contains(field.name)) continue;
        if (schema == 1 && !obj.contains(field.name) && introducedInV2(field.key)) continue;
        auto it = obj.find(field.name);
        if (it == obj.end() || (!it->is_number() && !it->is_boolean())) return false;
        if (!number(*it, r[field.key])) return false;
    }
    if (r.error()) return false;
    // Schemas 1/2 stored the old default as 1. Keep custom strengths.
    if (schema < 3 && r[push] == 1) r[push] = 0;
    r[testShield] = 0;
    result = r;
    return true;
}

bool readGlobalPage(nlohmann::json const& object, Rules& result) {
    if (!object.is_object()) return false;
    Rules r;
    for (auto const& field : fields) {
        if (field.key == testShield || !isGlobal(field)) continue;
        auto it = object.find(field.name);
        if (it == object.end()) continue;
        if (!number(*it, r[field.key])) return false;
    }
    if (r.error()) return false;
    r[testShield] = 0;
    result = r;
    return true;
}

bool readItemRules(nlohmann::json const& object, Kind kind, Rules& result) {
    if (!object.is_object()) return false;
    (void)kind;
    Rules r;
    for (auto const& field : fields) {
        if (isGlobal(field)) continue;
        auto it = object.find(field.name);
        if (it == object.end()) continue;
        if (!number(*it, r[field.key])) return false;
    }
    if (r.error()) return false;
    result = r;
    return true;
}

bool readState(fs::path const& src, State& output) {
    std::ifstream file(src, std::ios::binary | std::ios::ate);
    if (!file) return false;
    auto length = file.tellg();
    if (length <= 0 || length > std::streamoff(MaxSaveBytes)) return false;
    file.seekg(0);
    auto obj = nlohmann::json::parse(file, nullptr, false);
    if (obj.is_discarded() || !obj.is_object() || !obj.contains("schema") || !obj["schema"].is_number_integer())
        return false;
    auto schemaValue = obj["schema"].get<int64_t>();
    if (schemaValue < 1 || schemaValue > 7) return false;
    int schema = static_cast<int>(schemaValue);
    State result;
    result.schema = schema;
    if (schema < 5) {
        if (!readLegacyGlobal(obj, result.global)) return false;
    } else {
        auto global = obj.find("rules");
        if (global == obj.end() || !readGlobalPage(*global, result.global)) return false;
        if (auto items = obj.find("items"); items != obj.end()) {
            if (!items->is_object() || items->size() > 128) return false;
            for (auto const& [id, value] : items->items()) {
                if (!validItemId(id) || !value.is_object()) return false;
                std::string kindText;
                if (auto kind = value.find("kind"); kind != value.end() && kind->is_string())
                    kindText = kind->get<std::string>();
                Kind kind = Unknown;
                if (!parseKind(kindText, kind)) return false;
                auto body = value.find("rules");
                nlohmann::json const* rulesObject = body != value.end() ? &*body : &value;
                Rules rules;
                if (!readItemRules(*rulesObject, kind, rules)) return false;
                result.items.emplace(id, ItemState{kind, rules});
            }
        }
    }
    output = std::move(result);
    return true;
}

bool saveState(fs::path const& dst, State const& state) {
    if (dst.empty() || state.global.error()) return false;
    nlohmann::json obj = {{"schema", 7}, {"rules", nlohmann::json::object()}, {"items", nlohmann::json::object()}};
    for (auto const& field : fields) {
        if (!isGlobal(field) || field.key == testShield) continue;
        roundRule(obj["rules"], field, state.global[field.key]);
    }
    for (auto const& [id, item] : state.items) {
        if (!validItemId(id) || item.kind < Frag || item.kind > Bottle || item.rules.error()) return false;
        nlohmann::json entry = {{"kind", kindName(item.kind)}, {"rules", nlohmann::json::object()}};
        for (auto const& field : fields) {
            if (isGlobal(field)) continue;
            roundRule(entry["rules"], field, item.rules[field.key]);
        }
        obj["items"][id] = std::move(entry);
    }
    auto temp = dst;
    temp += ".tmp";
    std::error_code ec;
    fs::create_directories(dst.parent_path(), ec);
    if (ec) return false;
    {
        std::ofstream out(temp, std::ios::binary | std::ios::trunc);
        if (!out) return false;
        out << obj.dump(2) << '\n';
        out.flush();
        if (!out) return false;
    }
#ifdef _WIN32
    if (!MoveFileExW(temp.c_str(), dst.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) return false;
#else
    fs::rename(temp, dst, ec);
    if (ec) {
        fs::remove(dst, ec);
        ec.clear();
        fs::rename(temp, dst, ec);
        if (ec) return false;
    }
#endif
    return true;
}

bool backupConfig(fs::path const& file) {
    if (file.empty()) return false;
    std::error_code ec;
    auto backup = file;
    backup += ".bak";
    if (!fs::exists(file, ec)) return !ec;
    auto temp = backup;
    temp += ".tmp";
    fs::copy_file(file, temp, fs::copy_options::overwrite_existing, ec);
    if (ec) return false;
#ifdef _WIN32
    if (!MoveFileExW(temp.c_str(), backup.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        fs::remove(temp, ec);
        return false;
    }
#else
    fs::rename(temp, backup, ec);
    if (ec) {
        fs::remove(backup, ec);
        ec.clear();
        fs::rename(temp, backup, ec);
        if (ec) return false;
    }
#endif
    return true;
}

bool validateReloadCatalog(pack::Catalog const& catalog, std::string* reason = nullptr) {
    auto fail = [&](char const* why) {
        if (reason) *reason = why;
        return false;
    };
    if (catalog.items.empty() || catalog.items.size() > pack::MaxItems) return fail("invalid item set");
    std::unordered_set<std::string> packIds;
    for (auto const& info : catalog.packs) {
        if (info.id.empty() || !packIds.insert(info.id).second) return fail("duplicate pack id");
    }
    if (!packIds.contains("default")) return fail("default pack missing");

    std::unordered_set<std::string> seenIds, seenFlights;
    for (auto const& item : catalog.items) {
        if (!validItemId(item.id) || !seenIds.insert(item.id).second) return fail("invalid or duplicate item id");
        if (item.flight.empty() || !seenFlights.insert(item.flight).second) return fail("invalid or duplicate flight id");
        if (item.pack.empty() || !packIds.contains(item.pack)) return fail("unknown item pack");
        auto colon = item.id.find(':');
        if (colon == std::string::npos || colon == 0 || colon + 1 >= item.id.size())
            return fail("item id lacks namespace");
        auto expectedNamespace = item.pack == "default" ? std::string("bedrock_throw") : item.pack;
        if (item.id.substr(0, colon) != expectedNamespace) return fail("item namespace mismatch");
        auto flightColon = item.flight.find(':');
        if (flightColon == std::string::npos || item.flight.substr(0, flightColon) != expectedNamespace)
            return fail("flight namespace mismatch");
        if (item.kind < Frag || item.kind > Bottle) return fail("invalid kind");
        Rules baseline;
        for (auto const& field : fields) {
            if (!isGlobal(field)) continue;
            if (!same(item.rules[field.key], baseline[field.key]) ||
                !same(item.defaults[field.key], baseline[field.key]))
                return fail("pack attempted to edit global or debug rules");
        }
        for (auto const& menu : item.fields) {
            auto found = std::find_if(fields.begin(), fields.end(),
                                      [&](auto const& field) { return menu.key == field.name; });
            if (found == fields.end() || isGlobal(*found)) return fail("invalid menu field permission");
        }
    }
    for (Kind kind : {Frag, Smoke, Flash, Bottle}) {
        auto* item = pack::find(catalog, bt::ids[size_t(kind)]);
        if (!item || item->kind != kind) return fail("official item set or kind mismatch");
    }
    return true;
}

bool migrateAndPrune(State& state, pack::Catalog const& catalog) {
    if (catalog.items.empty()) return false;
    int sourceSchema = state.schema;
    if (sourceSchema < 1 || sourceSchema > 7) return false;
    bool changed = sourceSchema != 7;
    if (sourceSchema < 5) {
        std::map<std::string, ItemState> migrated;
        Rules base;
        for (auto const& item : catalog.items) {
            Rules rules = item.defaults;
            for (auto const& field : fields) {
                if (isGlobal(field) || field.key >= bounce) continue;
                // Only legacy user changes become per-item overrides; new pack
                // defaults remain authoritative for untouched fields.
                if (!same(state.global[field.key], base[field.key])) rules[field.key] = state.global[field.key];
            }
            if (!sameItemRules(rules, item.defaults)) migrated[item.id] = {item.kind, rules};
        }
        for (auto const& field : fields)
            if (!isGlobal(field)) state.global[field.key] = base[field.key];
        state.items = std::move(migrated);
        state.global[testShield] = 0;
        changed = true;
    }
    for (auto it = state.items.begin(); it != state.items.end();) {
        auto* item = pack::find(catalog, it->first);
        if (!item || item->kind != it->second.kind) {
            it = state.items.erase(it);
            changed = true;
            continue;
        }
        Rules normalized = item->defaults;
        for (auto const& field : fields) {
            if (isGlobal(field)) continue;
            if (sourceSchema < 6 && field.key >= bounce) continue;
            if (sourceSchema < 7 && introducedInV4(field.key)) continue;
            normalized[field.key] = it->second.rules[field.key];
        }
        if (sourceSchema < 7) {
            normalized.deriveLegacyCurves();
            normalized[flashFullRadius] = std::min(normalized[flashFullRadius], normalized[flashRadius]);
            normalized[flashConcussRadius] = std::min(normalized[flashConcussRadius], normalized[flashRadius]);
        }
        if (normalized.error() || sameItemRules(normalized, item->defaults)) {
            it = state.items.erase(it);
            changed = true;
            continue;
        }
        if (normalized.value != it->second.rules.value) {
            it->second.rules = normalized;
            changed = true;
        }
        ++it;
    }
    state.schema = 7;
    return changed;
}

void publishEffective();

bool reconcileLive(bool persist) {
    auto catalog = pack::authority();
    if (catalog->items.empty()) return false;
    State next = live;
    bool dirty = migrateAndPrune(next, *catalog);
    if (dirty && persist) {
        if (!backupConfig(path) || !saveState(path, next)) {
            log().error("Cannot back up or migrate rules file; preserving previous contents");
            publishEffective();
            return false;
        }
    }
    if (dirty) {
        live = std::move(next);
        cacheValid = false;
    }
    if (dirty || cachedCatalog.empty()) publishEffective();
    return true;
}

void publishEffective() {
    auto base = pack::authority();
    pack::Catalog next = *base;
    for (auto& item : next.items) {
        Rules rules = item.defaults;
        for (auto const& field : fields) {
            if (isGlobal(field)) {
                rules[field.key] = live.global[field.key];
            } else if (live.schema < 5) {
                rules[field.key] = live.global[field.key];
            } else if (auto it = live.items.find(item.id);
                       it != live.items.end() && it->second.kind == item.kind) {
                rules[field.key] = it->second.rules[field.key];
            }
        }
        rules[testShield] = 0;
        item.rules = rules;
    }
    pack::publish(std::move(next));
    cacheValid = false;
}

Rules effective(std::string_view id) {
    if (auto catalog = pack::authority()) {
        if (auto* item = pack::find(*catalog, id)) {
            Rules rules = item->defaults;
            for (auto const& field : fields) {
                if (isGlobal(field)) {
                    rules[field.key] = live.global[field.key];
                } else if (live.schema < 5) {
                    rules[field.key] = live.global[field.key];
                } else if (auto it = live.items.find(std::string(id));
                           it != live.items.end() && it->second.kind == item->kind) {
                    rules[field.key] = it->second.rules[field.key];
                }
            }
            rules[testShield] = 0;
            return rules;
        }
    }
    return live.global;
}

void rebuildCatalogCache() {
    if (cacheValid && cachedRevision == revision) return;
    pack::Catalog snapshot;
    if (auto base = pack::authority()) snapshot = *base;
    for (auto& item : snapshot.items) item.rules = effective(item.id);
    cachedCatalog.clear();
    std::string error;
    if (!pack::encode(snapshot, cachedCatalog, &error)) {
        cachedCatalog.clear();
        log().error("Cannot encode pack registry snapshot: {}", error);
    }
    cachedRevision = revision;
    cacheValid = true;
}

bool readChangeItemId(Change::Data const& data, std::string& itemId) {
    size_t length = 0;
    while (length < sizeof(data.itemId) && data.itemId[length]) ++length;
    if (length == sizeof(data.itemId)) return false;
    itemId.assign(data.itemId, length);
    return itemId.empty() || validItemId(itemId);
}

bool debugChanged(Player& p, Rules const& requested, Rules const& baseline) {
    if (p.isCreative()) return false;
    for (auto const& field : fields)
        if (field.page == Debug && !same(requested[field.key], baseline[field.key])) return true;
    return false;
}

} // namespace

Rules const& current() { return live.global; }
Rules rulesFor(std::string_view itemId) { return effective(itemId); }

bool editor(Player& p) {
#ifdef BT_CLIENT
    return p.mIsHostingPlayer;
#else
    return remoteEdit && p.isOperator();
#endif
}
bool protectedTester(Player& p) {
    return p.isCreative() && editor(p) && protectedSessions.contains(sessionOf(p));
}
void forget(uint32_t session) { protectedSessions.erase(session); }

bool reload() {
    if (!bt::host::sameResources()) {
        log().error("Pack reload refused: deployed behavior and resource packs differ");
        return false;
    }
    auto preview = bt::host::root() / "cache" / "preview" / "registry.json";
    pack::Catalog candidate;
    std::string error;
    if (!pack::loadFile(preview, candidate, &error) || !validateReloadCatalog(candidate, &error)) {
        log().error("Pack reload refused: {}", error);
        return false;
    }
    State next = live;
    bool dirty = migrateAndPrune(next, candidate);
    if (dirty) {
        if (!backupConfig(path) || !saveState(path, next)) {
            log().error("Pack reload refused: cannot back up or migrate rules");
            return false;
        }
    }
    pack::publish(candidate);
    if (dirty) live = std::move(next);
    ++revision;
    publishEffective();
    cachedCatalog.clear();
    cacheValid = false;
    cachedRevision = 0;
    return true;
}

void clear() {
    protectedSessions.clear();
    active = nullptr;
    path.clear();
    live = {};
    ++revision;
    cachedCatalog.clear();
    cacheValid = false;
    cachedRevision = 0;
}

void enter(Level& level) {
    if (active == &level) return;
    clear();
    active = &level;
#ifdef BT_CLIENT
    auto id = level.getLevelId();
    if (id.empty()) {
        log().error("World has no identifier, saving disabled");
        return;
    }
    std::string key;
    for (unsigned char c : id) key += fmt::format("{:02x}", c);
    path = root() / "worlds" / (key + ".json");
#else
    path = root() / "server.json";
    std::error_code ec;
    remoteEdit = !fs::exists(root() / "disable-remote-edit", ec) && !ec;
#endif
    std::error_code err;
    if (fs::exists(path, err) || err) {
        State loaded;
        if (!readState(path, loaded)) {
            log().error("Invalid rules file, refusing to overwrite it");
            path.clear();
            live = {};
            live.global[enabled] = 0;
            publishEffective();
            return;
        }
        live = std::move(loaded);
        if (reconcileLive(true)) {
            // Migration may have reset obsolete global page fields.
        }
    } else {
#ifdef BT_CLIENT
        if (State defaults; readState(root() / "default.json", defaults)) {
            live = std::move(defaults);
            reconcileLive(false);
        }
#endif
        if (saveState(path, live)) {
            reconcileLive(false);
        } else {
            log().warn("Cannot initialize rules");
        }
        publishEffective();
    }
    cacheValid = false;
}

void sync(Player& p, uint32_t session, Reply reply) {
    reconcileLive(true);
    rebuildCatalogCache();
    uint32_t permissions = editor(p) ? CanWrite : 0;
#ifdef BT_CLIENT
    permissions |= Local;
#endif
    if (p.isCreative() && editor(p)) permissions |= Creative;
    Settings pkt;
    pkt.data.session = session;
    pkt.data.revision = revision;
    pkt.data.permissions = permissions;
    pkt.data.result = reply;
    pkt.data.rules = live.global;
    pkt.data.registryRevision = revision;
    pkt.data.catalog = cachedCatalog;
    pkt.data.rules[testShield] = (permissions & Creative) && protectedSessions.contains(session);
    pkt.sendTo(p);
}

void update(Player& p, Change::Data const& req) {
    if (!active || &p.getLevel() != active || sessionOf(p) != req.session) return;
    reconcileLive(true);
    auto answer = [&](Reply result) { sync(p, req.session, result); };
    if (req.op == EditOp::Refresh) return answer(Reply::State);
    if (!editor(p)) return answer(Reply::Denied);
    if (req.revision != revision) return answer(Reply::Conflict);

    auto preset = root() / "preset.json";
    if (req.op == EditOp::Export) {
        State exported = live;
        if (auto catalog = pack::authority(); !catalog->items.empty()) migrateAndPrune(exported, *catalog);
        if (exported.schema < 5) return answer(Reply::Failed);
        return answer(saveState(preset, exported) ? Reply::Exported : Reply::Failed);
    }
#ifdef BT_CLIENT
    if (req.op == EditOp::Template) {
        State exported = live;
        if (auto catalog = pack::authority(); !catalog->items.empty()) migrateAndPrune(exported, *catalog);
        if (exported.schema < 5) return answer(Reply::Failed);
        return answer(saveState(root() / "default.json", exported) ? Reply::TemplateSaved : Reply::Failed);
    }
#endif

    std::string itemId;
    if (!readChangeItemId(req, itemId)) return answer(Reply::Invalid);
    if (req.op != EditOp::Apply && req.op != EditOp::Import) return answer(Reply::Denied);

    State next;
    bool shield = protectedSessions.contains(req.session);
    if (req.op == EditOp::Import) {
        if (!readState(preset, next)) return answer(Reply::Invalid);
        auto catalog = pack::authority();
        if (catalog->items.empty()) {
            if (!next.items.empty() || next.schema < 5) return answer(Reply::Failed);
        } else {
            migrateAndPrune(next, *catalog);
        }
        if (debugChanged(p, next.global, live.global)) return answer(Reply::Denied);
    } else {
        next = live;
        if (next.schema < 5) {
            auto catalog = pack::authority();
            if (!catalog->items.empty()) migrateAndPrune(next, *catalog);
            if (next.schema < 5) return answer(Reply::Failed);
        }
        if (req.rules.error()) return answer(Reply::Invalid);
        if (itemId.empty()) {
            if (debugChanged(p, req.rules, live.global)) return answer(Reply::Denied);
            for (auto const& field : fields)
                if (isGlobal(field) && field.key != testShield) next.global[field.key] = req.rules[field.key];
            next.global[testShield] = 0;
            shield = bool(req.rules[testShield]);
        } else {
            auto catalog = pack::authority();
            auto* item = pack::find(*catalog, itemId);
            if (!item || item->kind < Frag || item->kind > Bottle) return answer(Reply::Invalid);
            Rules baseline = effective(itemId);
            if (debugChanged(p, req.rules, baseline)) return answer(Reply::Denied);
            ItemState candidate{item->kind, item->defaults};
            if (auto it = live.items.find(itemId); it != live.items.end() && it->second.kind == item->kind)
                candidate.rules = it->second.rules;
            for (auto const& field : fields)
                if (!isGlobal(field)) candidate.rules[field.key] = req.rules[field.key];
            candidate.rules[testShield] = 0;
            if (candidate.rules.error()) return answer(Reply::Invalid);
            if (sameItemRules(candidate.rules, item->defaults))
                next.items.erase(itemId);
            else
                next.items[itemId] = std::move(candidate);
        }
    }
    if (next.global.error()) return answer(Reply::Invalid);
    for (auto const& [id, item] : next.items) {
        (void)id;
        if (item.rules.error()) return answer(Reply::Invalid);
    }

    bool changed = next.global.value != live.global.value || next.items.size() != live.items.size();
    if (!changed) {
        for (auto const& [id, item] : next.items) {
            auto it = live.items.find(id);
            if (it == live.items.end() || it->second.kind != item.kind || it->second.rules.value != item.rules.value) {
                changed = true;
                break;
            }
        }
    }
    if (changed && !saveState(path, next)) return answer(Reply::Failed);
    if (changed) {
        live = std::move(next);
        ++revision;
        publishEffective();
    }
    if (shield)
        protectedSessions.insert(req.session);
    else
        protectedSessions.erase(req.session);
    if (!changed) return answer(Reply::Applied);
    if (active)
        active->forEachPlayer([&](Player& player) {
            if (auto s = sessionOf(player)) sync(player, s, s == req.session ? Reply::Applied : Reply::State);
            return true;
        });
}

} // namespace bt::panel
