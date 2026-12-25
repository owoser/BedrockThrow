// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "pack/Registry.h"
#include <algorithm>
#include <cmath>
#include <memory>

namespace bt::smokeview {
struct NameplateRule {
    bool hide = true;
    float thickness = 1.f;
};

// Perception is an M18 item rule, not part of panel's global live.global
// snapshot. Always read the effective M18 rule from the catalog delivered by
// the authoritative Settings packet; changing worlds or applying edits simply
// replaces that catalog and this function picks up the new values.
inline NameplateRule nameplateRule(pack::Catalog const& catalog) {
    pack::Item const* m18 = nullptr;
    for (auto const& item : catalog.items) {
        if (item.id == "bedrock_throw:m18_smoke") {
            m18 = &item;
            break;
        }
    }
    if (!m18) return {};
    NameplateRule result;
    result.hide = m18->rules[rule::pvpHideName] >= .5f;
    float thickness = m18->rules[rule::perceptionThickness];
    result.thickness = std::isfinite(thickness) ? std::clamp(thickness, .25f, 8.f) : 1.f;
    return result;
}

inline NameplateRule nameplateRule(std::shared_ptr<pack::Catalog const> const& catalog) {
    return catalog ? nameplateRule(*catalog) : NameplateRule{};
}

// Global visibility switches shared by the smoke occlusion policy. They are
// General-page rules, so every catalog item carries the current global value;
// the existing M18 nameplate fields above remain independent.
struct VisibilityRule {
    bool hidePlayers = true;
    bool hideMobs = true;
    bool hideOutlines = true;
};

inline VisibilityRule visibilityRule(rule::Rules const& rules) {
    VisibilityRule result;
    result.hidePlayers = rules[rule::smokeHidePlayers] >= .5f;
    result.hideMobs = rules[rule::smokeHideMobs] >= .5f;
    result.hideOutlines = rules[rule::smokeHideOutlines] >= .5f;
    return result;
}

inline VisibilityRule visibilityRule(pack::Catalog const& catalog) {
    if (catalog.items.empty()) return {};
    return visibilityRule(catalog.items.front().rules);
}

inline VisibilityRule visibilityRule(std::shared_ptr<pack::Catalog const> const& catalog) {
    return catalog ? visibilityRule(*catalog) : VisibilityRule{};
}
} // namespace bt::smokeview
