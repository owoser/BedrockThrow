// SPDX-License-Identifier: GPL-3.0-only
#include "Panel.h"
#include "pack/Registry.h"
#include "state/Migration.h"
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
using migration::ItemState;
using migration::State;
using migration::isGlobal;
using migration::same;
using migration::sameItemRules;
using migration::validItemId;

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

bool persistConfig(fs::path const& file, State const& state) {
    std::string error;
    if (migration::persistMigration(file, state, &error)) return true;
    log().error("Rules migration persistence failed: {}", error);
    return false;
}
bool readState(fs::path const& src, State& output) {
    std::string error;
    if (migration::readStateFile(src, output, &error)) return true;
    log().error("Rules read rejected: {}", error);
    return false;
}
bool saveState(fs::path const& dst, State const& state) {
    std::string error;
    if (migration::saveStateFile(dst, state, &error)) return true;
    log().error("Rules save failed: {}", error);
    return false;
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
    bool changed = false;
    std::string error;
    if (!migration::migrateState(state, catalog, changed, &error)) {
        log().error("Rules migration rejected: {}", error);
        return false;
    }
    return changed;
}
void publishEffective();

bool reconcileLive(bool persist) {
    auto catalog = pack::authority();
    if (catalog->items.empty()) return false;
    State next = live;
    bool dirty = migrateAndPrune(next, *catalog);
    if (dirty && persist) {
        if (!persistConfig(path, next)) {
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
        if (!persistConfig(path, next)) {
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
            next.global.disableLegacySmokeEntityVisibility();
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
