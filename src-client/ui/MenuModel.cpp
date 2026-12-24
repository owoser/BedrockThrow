// SPDX-License-Identifier: GPL-3.0-only
#include "MenuModel.h"
#include <nlohmann/json.hpp>
#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <map>
#include <set>
#include <unordered_map>

namespace bt::ui {
namespace {
bool space(char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; }
bool finite(float x) { return std::isfinite(x); }
bool same(float a, float b) { return std::abs(a - b) <= 1e-4f * std::max(1.f, std::max(std::abs(a), std::abs(b))); }
int kindPage(Kind kind) {
    switch (kind) {
    case Frag: return rule::M67;
    case Smoke: return rule::M18;
    case Flash: return rule::M84;
    case Bottle: return rule::Molotov;
    default: return -1;
    }
}
bool legacyHidden(rule::Key key) { return key == rule::selfSmoke || key == rule::creativeSmoke; }
bool contains(std::string const& hay, std::string_view needle) { return hay.find(needle) != std::string::npos; }
EditorField makeField(pack::Item const& item, rule::Key key, pack::MenuField const* meta) {
    auto spec = rule::fields[size_t(key)];
    EditorField f;
    f.key = key;
    f.group = spec.page;
    f.label = spec.title;
    f.lo = spec.lo;
    f.hi = spec.hi;
    f.step = spec.step;
    f.initial = finite(item.defaults[key]) ? item.defaults[key] : spec.initial;
    if (meta) {
        if (!meta->label.empty()) f.label = meta->label;
        f.control = lowerAscii(meta->control);
        if (finite(meta->min) && finite(meta->max) && finite(meta->step) && meta->step > 0 && meta->max > meta->min) {
            f.lo = meta->min;
            f.hi = meta->max;
            f.step = meta->step;
        }
    }
    auto const& c = f.control;
    bool shapeToggle = same(f.lo, 0.f) && same(f.hi, 1.f) && same(f.step, 1.f);
    if (key == rule::smokeFollow) f.kind = Control::Choice;
    else if (contains(c, "toggle") || contains(c, "switch") || contains(c, "bool") || contains(c, "check") || shapeToggle)
        f.kind = Control::Toggle;
    else if (c == "number" || c == "input" || c == "text")
        f.kind = Control::Number;
    else if (c == "slider" || c == "range")
        f.kind = Control::Slider;
    else if (contains(c, "choice") || contains(c, "select") || contains(c, "enum") || contains(c, "option") ||
             contains(c, "color") || key == rule::curve || key == rule::tint)
        f.kind = Control::Choice;
    else {
        auto count = (f.hi - f.lo) / f.step;
        bool small = count >= 1 && count <= 5 && same(count, std::round(count));
        f.kind = small ? Control::Choice : Control::Slider;
    }
    return f;
}
std::string packName(pack::Catalog const& catalog, std::string_view id) {
    for (auto const& p : catalog.packs)
        if (p.id == id) return p.name.empty() ? p.id : p.name;
    return std::string(id);
}
} // namespace

std::string trim(std::string_view text) {
    size_t a = 0, b = text.size();
    while (a < b && space(text[a])) ++a;
    while (b > a && space(text[b - 1])) --b;
    return std::string(text.substr(a, b - a));
}

std::string lowerAscii(std::string_view text) {
    std::string out(text);
    for (char& c : out)
        if (c >= 'A' && c <= 'Z') c = char(c - 'A' + 'a');
    return out;
}

bool keyFromName(std::string_view name, rule::Key& key) {
    auto n = trim(name);
    auto l = lowerAscii(n);
    if (l.starts_with("rules.")) l.erase(0, 6);
    else if (l.starts_with("rule.")) l.erase(0, 5);
    for (auto const& f : rule::fields)
        if (l == lowerAscii(f.name)) {
            key = f.key;
            return true;
        }
    auto dot = l.rfind('.');
    if (dot != std::string::npos) {
        auto last = l.substr(dot + 1);
        for (auto const& f : rule::fields)
            if (last == lowerAscii(f.name)) {
                key = f.key;
                return true;
            }
    }
    return false;
}

std::string_view kindName(Kind kind) {
    switch (kind) {
    case Frag: return "破片手榴弹";
    case Smoke: return "烟雾弹";
    case Flash: return "闪光震撼弹";
    case Bottle: return "燃烧瓶";
    default: return "其他";
    }
}

std::vector<EditorField> editorFields(pack::Item const& item) {
    std::array<pack::MenuField const*, rule::count> meta{};
    for (auto const& mf : item.fields) {
        rule::Key key;
        if (keyFromName(mf.key, key) && !meta[size_t(key)]) meta[size_t(key)] = &mf;
    }
    int page = kindPage(item.kind);
    bool showPhysics = page >= 0 && item.kind != Bottle && item.trigger != "impact";
    std::array<bool, rule::count> seen{};
    std::vector<EditorField> result;
    auto add = [&](rule::Key key) {
        if (seen[size_t(key)]) return;
        auto const& spec = rule::fields[size_t(key)];
        if (spec.page == rule::General || spec.page == rule::Debug || legacyHidden(key)) return;
        if (int(spec.page) != page && spec.page != rule::Perception &&
            !(showPhysics && spec.page == rule::Physics))
            return;
        seen[size_t(key)] = true;
        result.push_back(makeField(item, key, meta[size_t(key)]));
    };
    for (auto const& mf : item.fields) {
        rule::Key key;
        if (keyFromName(mf.key, key)) add(key);
    }
    if (page >= 0) {
        for (auto const& f : rule::fields)
            if (int(f.page) == page) add(f.key);
        // Perception is the shared item rule page: modules stay together,
        // then their common AI/nameplate policy, then physics.
        for (auto const& f : rule::fields)
            if (f.page == rule::Perception) add(f.key);
    }
    if (showPhysics)
        for (auto const& f : rule::fields)
            if (f.page == rule::Physics) add(f.key);
    return result;
}

float defaultValue(pack::Item const& item, EditorField const& field) {
    auto d = item.defaults[field.key];
    if (finite(d)) return d;
    return field.initial;
}

SmokeColorStatus smokeColorStatus(pack::Item const& item) {
    SmokeColorStatus result;
    result.particle = !trim(item.smokeParticle).empty();
    if (!result.particle || !item.effects.is_object()) return result;
    auto smoke = item.effects.find("smoke");
    if (smoke == item.effects.end() || !smoke->is_object()) return result;
    auto color = smoke->find("color");
    if (color == smoke->end() || !color->is_string()) return result;
    result.value = trim(color->get<std::string>());
    result.custom = !result.value.empty();
    return result;
}

bool lockedField(pack::Item const& item, rule::Key key) {
    return key == rule::tint && smokeColorStatus(item).particle;
}

ActionAvailability actionAvailability(bool rulePage, bool localPage, bool writable, bool conflict) {
    return {conflict || !rulePage || writable, localPage || (rulePage && writable && !conflict)};
}

bool parseNumber(EditorField const& field, std::string_view text, float& value) {
    auto s = trim(text);
    if (s.empty()) return false;
    if (s[0] == '+') s.erase(0, 1);
    if (s.empty()) return false;
    float parsed = 0;
    auto r = std::from_chars(s.data(), s.data() + s.size(), parsed);
    if (r.ec != std::errc{} || r.ptr != s.data() + s.size() || !finite(parsed)) return false;
    auto nearest = std::round((parsed - field.lo) / field.step);
    auto snapped = field.lo + nearest * field.step;
    auto eps = std::max(1e-4f, field.step * 1e-3f);
    if (std::abs(parsed - snapped) > eps || snapped < field.lo - eps || snapped > field.hi + eps) return false;
    snapped = std::clamp(snapped, field.lo, field.hi);
    value = snapped;
    return true;
}

std::string formatNumber(float value) {
    char buffer[32]{};
    auto r = std::to_chars(buffer, buffer + sizeof(buffer), value, std::chars_format::general, 6);
    if (r.ec != std::errc{}) return "0";
    return std::string(buffer, r.ptr);
}

float stepValue(EditorField const& field, float value, int direction) {
    if (field.kind == Control::Toggle) return value >= .5f ? 0.f : 1.f;
    if (field.kind == Control::Choice) {
        auto count = std::max(1, int(std::round((field.hi - field.lo) / field.step)) + 1);
        auto current = int(std::round((value - field.lo) / field.step));
        auto next = (current + (direction >= 0 ? 1 : -1)) % count;
        if (next < 0) next += count;
        return field.lo + next * field.step;
    }
    auto next = std::round((value + direction * field.step) / field.step) * field.step;
    next = std::clamp(next, field.lo, field.hi);
    return std::round(next / field.step) * field.step;
}

bool matchesSearch(std::string_view query, std::string_view id, std::string_view label, std::string_view pack,
                   std::string_view extra) {
    auto q = lowerAscii(trim(query));
    if (q.empty()) return true;
    std::string hay;
    hay.reserve(id.size() + label.size() + pack.size() + extra.size() + 4);
    hay += lowerAscii(id);
    hay += ' ';
    hay += lowerAscii(label);
    hay += ' ';
    hay += lowerAscii(pack);
    hay += ' ';
    hay += lowerAscii(extra);
    size_t at = 0;
    while (at < q.size()) {
        while (at < q.size() && q[at] == ' ') ++at;
        auto end = q.find(' ', at);
        if (end == std::string::npos) end = q.size();
        if (end > at && hay.find(q.substr(at, end - at)) == std::string::npos) return false;
        at = end;
    }
    return true;
}

std::vector<NavRow> buildNavigation(pack::Catalog const& catalog, std::vector<ExtraEntry> const& extras,
                                    std::string_view query) {
    std::vector<std::string> packOrder;
    std::unordered_map<std::string, int> packRank;
    auto addPack = [&](std::string const& id) {
        if (id.empty() || packRank.contains(id)) return;
        packRank.emplace(id, int(packOrder.size()));
        packOrder.push_back(id);
    };
    bool hasDefault = false;
    for (auto const& item : catalog.items)
        if (item.pack.empty() || item.pack == "default") hasDefault = true;
    for (auto const& p : catalog.packs)
        if (p.id == "default") hasDefault = true;
    if (hasDefault) addPack("default");
    for (auto const& p : catalog.packs) addPack(p.id);
    for (auto const& item : catalog.items) addPack(item.pack.empty() ? "default" : item.pack);

    std::map<std::string, std::vector<int>> grouped;
    for (int i = 0; i < int(catalog.items.size()); ++i) {
        auto const& item = catalog.items[size_t(i)];
        if (!item.visible) continue;
        auto pack = item.pack.empty() ? std::string("default") : item.pack;
        auto pname = packName(catalog, pack);
        auto tags = pname + " " + std::string(kindName(item.kind));
        if (!matchesSearch(query, item.id, item.name, pack, tags)) continue;
        grouped[pack].push_back(i);
    }
    std::vector<NavRow> rows;
    for (auto const& pack : packOrder) {
        auto found = grouped.find(pack);
        if (found == grouped.end() || found->second.empty()) continue;
        auto& ids = found->second;
        std::stable_sort(ids.begin(), ids.end(), [&](int a, int b) {
            auto const& x = catalog.items[size_t(a)];
            auto const& y = catalog.items[size_t(b)];
            if (x.order != y.order) return x.order < y.order;
            if (x.kind != y.kind) return x.kind < y.kind;
            return a < b;
        });
        auto name = packName(catalog, pack);
        rows.push_back({NavKind::Header, -1, -1, pack, name, pack, int(ids.size()),
                        int(packRank[pack]), int(packRank[pack])});
        for (int id : ids) {
            auto const& item = catalog.items[size_t(id)];
            rows.push_back({NavKind::Item, id, -1, item.id, item.name, pack, 0, item.order,
                            int(packRank[pack])});
        }
    }
    std::vector<int> extraIds;
    for (int i = 0; i < int(extras.size()); ++i)
        if (matchesSearch(query, extras[size_t(i)].id, extras[size_t(i)].label, "sdk", "SDK 附属"))
            extraIds.push_back(i);
    if (!extraIds.empty()) {
        rows.push_back({NavKind::Header, -1, -1, "sdk", "SDK 附属", "sdk", int(extraIds.size()), 0,
                        int(packOrder.size())});
        for (int id : extraIds) {
            auto const& extra = extras[size_t(id)];
            rows.push_back({NavKind::Extra, -1, id, extra.id, extra.label, "sdk", 0, id,
                            int(packOrder.size())});
        }
    }
    return rows;
}

bool parsePackConfig(std::string_view text, PackConfig& output) {
    output = {};
    auto doc = nlohmann::json::parse(text.begin(), text.end(), nullptr, false, false);
    if (doc.is_discarded() || !doc.is_object()) return false;
    auto readList = [&](char const* name, std::vector<std::string>& out) {
        auto it = doc.find(name);
        if (it == doc.end() || !it->is_array()) return;
        std::set<std::string> seen;
        for (auto const& v : *it)
            if (v.is_string()) {
                auto s = v.get<std::string>();
                if (!s.empty() && seen.insert(s).second) out.push_back(std::move(s));
            }
    };
    readList("disabled", output.disabled);
    readList("order", output.order);
    output.valid = true;
    return true;
}

std::vector<PackState> packStates(pack::Catalog const& catalog, PackConfig const& config) {
    std::set<std::string> disabled(config.disabled.begin(), config.disabled.end());
    std::vector<PackState> result;
    std::set<std::string> seen;
    auto add = [&](std::string const& id, std::string const& name, std::string const& version,
                   std::string const& description, std::vector<std::string> authors) {
        if (id.empty() || !seen.insert(id).second) return;
        PackState p;
        p.id = id;
        p.name = name.empty() ? id : name;
        p.version = version;
        p.description = description;
        p.authors = std::move(authors);
        p.enabled = id == "default" || !disabled.contains(id);
        result.push_back(std::move(p));
    };
    for (auto const& p : catalog.packs) add(p.id, p.name, p.version, p.description, p.authors);
    for (auto const& item : catalog.items) {
        auto id = item.pack.empty() ? std::string("default") : item.pack;
        add(id, id == "default" ? "官方默认包" : id, {}, {}, {});
    }
    // A disabled pack is intentionally absent from the compiled catalog.
    // Keep its switch accessible across restarts, including ZIP sources.
    for (auto const& id : config.disabled) add(id, id, {}, "本机配置记录 · 未加载", {});
    for (auto const& id : config.order) add(id, id, {}, "本机配置记录 · 未加载", {});
    return result;
}
} // namespace bt::ui

