// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "config/Rules.h"
#include "pack/Registry.h"
#include <cstddef>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace bt::ui {
enum class Control { Toggle, Slider, Number, Choice };
struct EditorField {
    rule::Key key = rule::enabled;
    rule::Page group = rule::General;
    std::string label;
    std::string control;
    float lo = 0, hi = 1, step = 1, initial = 0;
    Control kind = Control::Slider;
    bool toggle() const { return kind == Control::Toggle; }
    bool choice() const { return kind == Control::Choice; }
};
enum class NavKind { Header, Page, Item, Extra };
struct NavRow {
    NavKind kind = NavKind::Header;
    int itemIndex = -1;
    int extraIndex = -1;
    std::string id, label, group;
    int count = 0;
    int order = 0;
    int packRank = 0;
    int page = -1;
};
struct ExtraEntry {
    std::string id, label;
};
struct PackState {
    std::string id, name, version, description;
    std::vector<std::string> authors;
    bool enabled = true;
};
struct PackConfig {
    std::vector<std::string> disabled, order;
    bool valid = false;
};
struct SmokeColorStatus {
    bool particle = false;
    bool custom = false;
    std::string value;
};
struct ActionAvailability {
    bool reset = false;
    bool save = false;
};
std::string trim(std::string_view text);
std::string lowerAscii(std::string_view text);
bool keyFromName(std::string_view name, rule::Key& key);
std::string_view kindName(Kind kind);
std::vector<EditorField> editorFields(pack::Item const& item);
float defaultValue(pack::Item const& item, EditorField const& field);
SmokeColorStatus smokeColorStatus(pack::Item const& item);
bool lockedField(pack::Item const& item, rule::Key key);
ActionAvailability actionAvailability(bool rulePage, bool localPage, bool writable, bool conflict);
bool parseNumber(EditorField const& field, std::string_view text, float& value);
std::string formatNumber(float value);
float stepValue(EditorField const& field, float value, int direction);
bool matchesSearch(std::string_view query, std::string_view id, std::string_view label,
                   std::string_view pack, std::string_view extra = {});
std::vector<NavRow> buildNavigation(pack::Catalog const& catalog, std::vector<ExtraEntry> const& extras,
                                    std::string_view query);
std::vector<PackState> packStates(pack::Catalog const& catalog, PackConfig const& config);
bool parsePackConfig(std::string_view text, PackConfig& output);
} // namespace bt::ui
