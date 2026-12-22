// SPDX-License-Identifier: GPL-3.0-only
#include "Panel.h"
#include "protocol/Settings.h"
#include "mc/world/actor/player/Player.h"
#include "ll/api/mod/NativeMod.h"
#include "mc/world/level/Level.h"
#include <nlohmann/json.hpp>
#include <filesystem>
#include <fstream>
#include <cmath>
#include <unordered_set>

namespace bt::panel {
using namespace rule;

namespace fs = std::filesystem;
namespace {
Rules live;
std::unordered_set<uint32_t> protectedSessions;
Level* active = nullptr;
uint32_t revision = 0;
bool remoteEdit = true;
fs::path path;
auto root() { return ll::mod::NativeMod::current()->getConfigDir(); }
bool save(fs::path const& dst, Rules const& r) {
    if (dst.empty() || r.error()) return false;
    nlohmann::json obj = {{"schema", 4}};
    for (auto f : fields)
        if (f.key != testShield) obj[f.name] = std::round(double(r[f.key]) * 100) / 100;
    auto temp = dst;
    temp += ".tmp";
    std::error_code ec;
    fs::create_directories(dst.parent_path(), ec);
    if (ec) return false;
    std::ofstream out(temp, std::ios::binary | std::ios::trunc);
    out << obj.dump(2) << '\n';
    out.close();
    if (!out) return false;
    fs::rename(temp, dst, ec);
    return !ec;
}
bool read(fs::path const& src, Rules& result) {
    std::ifstream file(src, std::ios::binary | std::ios::ate);
    if (!file || file.tellg() > 65536) return false;
    file.seekg(0);
    auto obj = nlohmann::json::parse(file, nullptr, false);
    if (!obj.is_object() || (obj["schema"] != 1 && obj["schema"] != 2 && obj["schema"] != 3 && obj["schema"] != 4))
        return false;
    Rules r;
    for (auto f : fields) {
        if (f.key == testShield) continue;
        if (obj["schema"] != 4 && f.key >= splashUp && f.key <= bottlePush && !obj.contains(f.name)) continue;
        if (obj["schema"] == 1 && !obj.contains(f.name) && introducedInV2(f.key)) continue;
        auto& v = obj[f.name];
        if (!v.is_number() && !v.is_boolean()) return false;
        r[f.key] = v.is_boolean() ? float(v.get<bool>()) : v.get<float>();
    }
    if (r.error()) return false;
    // Schemas 1/2 stored the old default as 1. Keep custom strengths.
    if (obj["schema"] < 3 && r[push] == 1) r[push] = 0;
    result = r;
    return true;
}
} // namespace
Rules const& current() { return live; }
bool editor(Player& p) {
#ifdef BT_CLIENT
    return p.mIsHostingPlayer;
#else
    return remoteEdit && p.isOperator();
#endif
}
bool protectedTester(Player& p) { return p.isCreative() && editor(p) && protectedSessions.contains(sessionOf(p)); }
void forget(uint32_t session) { protectedSessions.erase(session); }
void clear() {
    protectedSessions.clear();
    active = nullptr;
    path.clear();
    live = {};
    ++revision;
}
void enter(Level& level) {
    if (active == &level) return;
    clear();
    active = &level;
#ifdef BT_CLIENT
    auto id = level.getLevelId();
    if (id.empty()) {
        ll::mod::NativeMod::current()->getLogger().error("World has no identifier, saving disabled");
        return;
    }
    std::string key;
    for (unsigned char c : id)
        key += fmt::format("{:02x}", c);
    path = root() / "worlds" / (key + ".json");
#else
    path = root() / "server.json";
    std::error_code ec;
    remoteEdit = !fs::exists(root() / "disable-remote-edit", ec) && !ec;
#endif
    std::error_code err;
    if (fs::exists(path, err) || err) {
        if (!read(path, live)) {
            ll::mod::NativeMod::current()->getLogger().error("Invalid rules file, refusing to overwrite it");
            path.clear();
            live[enabled] = 0;
        }
    } else {
#ifdef BT_CLIENT
        read(root() / "default.json", live);
#endif
        if (!save(path, live)) ll::mod::NativeMod::current()->getLogger().warn("Cannot initialize rules");
    }
}
void sync(Player& p, uint32_t session, Reply reply) {
    uint32_t permissions = editor(p) ? CanWrite : 0;
#ifdef BT_CLIENT
    permissions |= Local;
#endif
    if (p.isCreative() && editor(p)) permissions |= Creative;
    Settings pkt;
    pkt.data = {session, revision, permissions, reply, live};
    pkt.data.rules[testShield] = (permissions & Creative) && protectedSessions.contains(session);
    pkt.sendTo(p);
}
void update(Player& p, Change::Data const& req) {
    if (!active || &p.getLevel() != active || sessionOf(p) != req.session) return;
    auto answer = [&](Reply result) { sync(p, req.session, result); };
    if (req.op == EditOp::Refresh) return answer(Reply::State);
    if (!editor(p)) return answer(Reply::Denied);
    if (req.revision != revision) return answer(Reply::Conflict);
    auto file = root() / "preset.json";
    if (req.op == EditOp::Export) return answer(save(file, live) ? Reply::Exported : Reply::Failed);
#ifdef BT_CLIENT
    if (req.op == EditOp::Template)
        return answer(save(root() / "default.json", live) ? Reply::TemplateSaved : Reply::Failed);
#endif
    auto next = req.rules;
    if (req.op == EditOp::Import) {
        if (!read(file, next)) return answer(Reply::Invalid);
    } else if (req.op != EditOp::Apply)
        return answer(Reply::Denied);
    if (next.error()) return answer(Reply::Invalid);
    if (!p.isCreative())
        for (auto f : fields)
            if (f.page == Debug && next[f.key] != live[f.key]) return answer(Reply::Denied);
    // Test protection is personal. Never write it to the world or broadcast it to peers.
    bool shield = req.op == EditOp::Import ? protectedSessions.contains(req.session) : bool(next[testShield]);
    next[testShield] = 0;
    bool changed = next.value != live.value;
    if (changed && !save(path, next)) return answer(Reply::Failed);
    if (shield)
        protectedSessions.insert(req.session);
    else
        protectedSessions.erase(req.session);
    if (!changed) return answer(Reply::Applied);
    live = next;
    ++revision;
    active->forEachPlayer([&](Player& player) {
        if (auto s = sessionOf(player)) sync(player, s, s == req.session ? Reply::Applied : Reply::State);
        return true;
    });
}
} // namespace bt::panel
