// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "config/Rules.h"
#include "state/Flash.h"
#include <nlohmann/json.hpp>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <initializer_list>
#include <string>
#include <string_view>

namespace bt::flash {
using Json = nlohmann::json;

struct Options {
    Config config{};
    bool visual = true;
    bool hearing = true;
    bool concuss = true;
    float playerControlScale = 1.f;
    float allyControlScale = 1.f;
    float tinnitusGain = .38f;
    bool customTinnitus = false;
    std::array<char, tinnitusEventBytes> tinnitusEvent{};
};

inline void setVisualTotal(Config& cfg, float seconds) {
    float total = std::clamp(std::isfinite(seconds) ? seconds : 0.f, 0.f, 60.f);
    cfg.visualHold = rule::legacyBlindHold(total);
    cfg.visualRecover = rule::legacyBlindFade(total);
}
inline void setHearingTotal(Config& cfg, float seconds) {
    float total = std::clamp(std::isfinite(seconds) ? seconds : 0.f, 0.f, 60.f);
    cfg.hearingHold = rule::legacyDeafHold(total);
    cfg.hearingRecover = rule::legacyDeafRecover(total);
}
inline void setConcussTotal(Config& cfg, float seconds) {
    float total = std::clamp(std::isfinite(seconds) ? seconds : 0.f, 0.f, 60.f);
    float sum = cfg.concussHold + cfg.concussRecover;
    if (sum <= 0.f) {
        cfg.concussHold = total / 3.f;
        cfg.concussRecover = total - cfg.concussHold;
    } else {
        cfg.concussHold = total * cfg.concussHold / sum;
        cfg.concussRecover = total - cfg.concussHold;
    }
}
inline void setLegacyBackPercent(Config& cfg, float percent) {
    cfg.backScale = clamp01(std::clamp(std::isfinite(percent) ? percent : 12.f, 0.f, 100.f) * .01f);
}

namespace detail {
using namespace bt::rule;
inline float safeNumber(float value, float fallback) { return std::isfinite(value) ? value : fallback; }
inline float clampValue(float value, float lo, float hi) { return std::clamp(safeNumber(value, lo), lo, hi); }
// Effects numeric percentage fields use the same 0..100 semantic as the
// rules contract. A value of 1 therefore means 1%, not 100%.
inline float percentage(float value, float fallback) { return clamp01(safeNumber(value, fallback) * .01f); }
struct Part {
    bool enabled = false;
    bool defaults = true;
    Json const* cfg = nullptr;
};
inline Part component(Json const& effects, std::string_view key, bool fallback) {
    if (!effects.is_object() || effects.empty()) return {fallback, true, nullptr};
    auto it = effects.find(std::string(key));
    if (it == effects.end() || it->is_null() || (it->is_boolean() && !it->get<bool>()))
        return {false, false, nullptr};
    if (it->is_boolean()) return {true, false, nullptr};
    return {true, false, &*it};
}
inline float number(Json const* cfg, std::initializer_list<char const*> keys, float fallback) {
    if (!cfg) return fallback;
    if (cfg->is_number()) return safeNumber(cfg->get<float>(), fallback);
    if (!cfg->is_object()) return fallback;
    for (auto key : keys) {
        auto it = cfg->find(key);
        if (it == cfg->end()) continue;
        if (it->is_number()) return safeNumber(it->get<float>(), fallback);
        if (it->is_boolean()) return it->get<bool>() ? 1.f : 0.f;
    }
    return fallback;
}
inline bool flag(Json const* cfg, std::initializer_list<char const*> keys, bool fallback) {
    if (!cfg) return fallback;
    if (cfg->is_boolean()) return cfg->get<bool>();
    if (!cfg->is_object()) return fallback;
    for (auto key : keys) {
        auto it = cfg->find(key);
        if (it == cfg->end()) continue;
        if (it->is_boolean()) return it->get<bool>();
        if (it->is_number()) return safeNumber(it->get<float>(), 0.f) != 0.f;
    }
    return fallback;
}
inline std::string text(Json const* cfg, std::initializer_list<char const*> keys) {
    if (!cfg) return {};
    if (cfg->is_string()) return cfg->get<std::string>();
    if (!cfg->is_object()) return {};
    for (auto key : keys) {
        auto it = cfg->find(key);
        if (it != cfg->end() && it->is_string()) return it->get<std::string>();
    }
    return {};
}
inline bool containsAny(Json const* cfg, std::initializer_list<char const*> keys) {
    if (!cfg || !cfg->is_object()) return false;
    for (auto key : keys)
        if (cfg->contains(key)) return true;
    return false;
}

inline Options optionsFromRules(Rules const& r, Kind kind = Flash) {
    Options opt;
    auto& c = opt.config;
    c.fullRadius = std::min(clampValue(r[flashFullRadius], 0.f, 40.f), clampValue(r[flashRadius], 1.f, 40.f));
    c.maxRadius = clampValue(r[flashRadius], 1.f, 40.f);
    c.visualRadius = c.maxRadius;
    c.hearingRadius = c.maxRadius;
    c.concussRadius = std::min(clampValue(r[flashConcussRadius], 0.f, 40.f), c.maxRadius);
    c.backScale = clamp01(r[back] * .01f);
    c.smokeFlashScale = clamp01(r[smokeFlashScale] * .01f);
    c.distance = r[distance] != 0.f;
    c.facing = r[facing] != 0.f;
    c.walls = r[walls] != 0.f;
    c.visualHold = clampValue(r[blindHold], 0.f, 10.f);
    c.visualRecover = clampValue(r[blindFade], 0.f, 10.f);
    c.visualCap = clampValue(r[blindCap], 0.f, 15.f);
    c.hearingHold = clampValue(r[deafHold], 0.f, 10.f);
    c.hearingRecover = clampValue(r[deafRecover], 0.f, 10.f);
    c.hearingCap = clampValue(r[deafCap], 0.f, 15.f);
    c.concussHold = clampValue(r[concussHold], 0.f, 10.f);
    c.concussRecover = clampValue(r[concussRecover], 0.f, 10.f);
    c.concussCap = 0.f;
    c.glassVisual = clamp01(r[glassVision] * .01f);
    c.glassHearing = clamp01(r[glassHearing] * .01f);
    c.glassConcuss = clamp01(r[glassConcuss] * .01f);
    c.maxSlowdown = clamp01(r[concussSlow] * .01f);
    opt.playerControlScale = clamp01(r[playerControlScale] * .01f);
    opt.allyControlScale = clamp01(r[allyControlScale] * .01f);
    bool defaults = kind == Flash;
    opt.visual = opt.hearing = opt.concuss = defaults;
    return opt;
}

inline void setCustomEvent(Options& opt, std::string const& event) {
    opt.tinnitusEvent.fill(0);
    opt.customTinnitus = false;
    std::size_t copied = 0;
    for (unsigned char c : event) {
        if (c < 0x21 || c > 0x7e) continue;
        if (copied + 1 >= opt.tinnitusEvent.size()) break;
        opt.tinnitusEvent[copied++] = static_cast<char>(c);
    }
    opt.customTinnitus = copied != 0;
}

inline void applyFlashPart(Options& opt, Part const& part) {
    opt.visual = part.enabled;
    if (!part.enabled) return;
    auto const* cfg = part.cfg;
    if (!cfg) return;
    if (cfg->is_number()) {
        opt.config.visualRadius = clampValue(cfg->get<float>(), 0.f, 64.f);
        return;
    }
    if (!cfg->is_object()) return;
    if (flag(cfg, {"enabled", "visual"}, true) == false) {
        opt.visual = false;
        return;
    }
    if (containsAny(cfg, {"radius", "visualRadius"}))
        opt.config.visualRadius =
            clampValue(number(cfg, {"radius", "visualRadius"}, opt.config.visualRadius), 0.f, 64.f);
    if (containsAny(cfg, {"duration", "blind"})) {
        float total = number(cfg, {"duration", "blind"}, opt.config.visualHold + opt.config.visualRecover);
        setVisualTotal(opt.config, total);
        if (total <= 0.f) opt.visual = false;
    }
    if (containsAny(cfg, {"hold", "blindHold", "blind_hold"}))
        opt.config.visualHold =
            clampValue(number(cfg, {"hold", "blindHold", "blind_hold"}, opt.config.visualHold), 0.f, 10.f);
    if (containsAny(cfg, {"fade", "blindFade", "blind_fade"}))
        opt.config.visualRecover =
            clampValue(number(cfg, {"fade", "blindFade", "blind_fade"}, opt.config.visualRecover), 0.f, 10.f);
    if (containsAny(cfg, {"cap", "blindCap", "blind_cap"}))
        opt.config.visualCap =
            clampValue(number(cfg, {"cap", "blindCap", "blind_cap"}, opt.config.visualCap), 0.f, 15.f);
    if (containsAny(cfg, {"walls"})) opt.config.walls = flag(cfg, {"walls"}, opt.config.walls);
    if (containsAny(cfg, {"facing"})) opt.config.facing = flag(cfg, {"facing"}, opt.config.facing);
    if (containsAny(cfg, {"distance"})) opt.config.distance = flag(cfg, {"distance"}, opt.config.distance);
    if (containsAny(cfg, {"back"}))
        setLegacyBackPercent(opt.config, number(cfg, {"back"}, opt.config.backScale * 100.f));
    if (containsAny(cfg, {"fullRadius", "full_radius"}))
        opt.config.fullRadius =
            clampValue(number(cfg, {"fullRadius", "full_radius"}, opt.config.fullRadius), 0.f, 64.f);
    if (containsAny(cfg, {"concussRadius", "concuss_radius"}))
        opt.config.concussRadius =
            clampValue(number(cfg, {"concussRadius", "concuss_radius"}, opt.config.concussRadius), 0.f, 64.f);
    if (containsAny(cfg, {"concussHold", "concuss_hold"}))
        opt.config.concussHold =
            clampValue(number(cfg, {"concussHold", "concuss_hold"}, opt.config.concussHold), 0.f, 10.f);
    if (containsAny(cfg, {"concussRecover", "concuss_recover"}))
        opt.config.concussRecover =
            clampValue(number(cfg, {"concussRecover", "concuss_recover"}, opt.config.concussRecover), 0.f, 10.f);
    if (containsAny(cfg, {"smokeScale", "smoke_scale", "smokeFlashScale", "smoke_flash_scale"}))
        opt.config.smokeFlashScale = percentage(
            number(cfg, {"smokeScale", "smoke_scale", "smokeFlashScale", "smoke_flash_scale"}, 35.f), .35f);
    if (containsAny(cfg, {"glassVision", "glass_vision"}))
        opt.config.glassVisual = percentage(number(cfg, {"glassVision", "glass_vision"}, 85.f), .85f);
    if (containsAny(cfg, {"glassHearing", "glass_hearing"}))
        opt.config.glassHearing = percentage(number(cfg, {"glassHearing", "glass_hearing"}, 95.f), .95f);
    if (containsAny(cfg, {"glassConcuss", "glass_concuss"}))
        opt.config.glassConcuss = percentage(number(cfg, {"glassConcuss", "glass_concuss"}, 90.f), .90f);
    if (containsAny(cfg, {"maxSlowdown", "max_slowdown", "concussSlow", "concuss_slow"}))
        opt.config.maxSlowdown =
            percentage(number(cfg, {"maxSlowdown", "max_slowdown", "concussSlow", "concuss_slow"}, 40.f), .4f);
    if (containsAny(cfg, {"playerScale", "player_scale"}))
        opt.playerControlScale = percentage(number(cfg, {"playerScale", "player_scale"}, 100.f), 1.f);
    if (containsAny(cfg, {"allyScale", "ally_scale"}))
        opt.allyControlScale = percentage(number(cfg, {"allyScale", "ally_scale"}, 100.f), 1.f);
}

inline void applyTinnitusPart(Options& opt, Part const& part) {
    opt.hearing = part.enabled;
    if (!part.enabled) return;
    auto const* cfg = part.cfg;
    if (!cfg) return;
    if (cfg->is_string()) {
        setCustomEvent(opt, cfg->get<std::string>());
        return;
    }
    if (cfg->is_number()) {
        opt.config.hearingRadius = clampValue(cfg->get<float>(), 0.f, 64.f);
        return;
    }
    if (!cfg->is_object()) return;
    if (flag(cfg, {"enabled", "hearing"}, true) == false) {
        opt.hearing = false;
        return;
    }
    if (containsAny(cfg, {"radius", "hearingRadius"}))
        opt.config.hearingRadius =
            clampValue(number(cfg, {"radius", "hearingRadius"}, opt.config.hearingRadius), 0.f, 64.f);
    if (containsAny(cfg, {"duration", "seconds", "ringing"})) {
        float total =
            number(cfg, {"duration", "seconds", "ringing"}, opt.config.hearingHold + opt.config.hearingRecover);
        setHearingTotal(opt.config, total);
        if (total <= 0.f) opt.hearing = false;
    }
    if (containsAny(cfg, {"hold", "deafHold", "deaf_hold"}))
        opt.config.hearingHold =
            clampValue(number(cfg, {"hold", "deafHold", "deaf_hold"}, opt.config.hearingHold), 0.f, 10.f);
    if (containsAny(cfg, {"recover", "deafRecover", "deaf_recover"}))
        opt.config.hearingRecover = clampValue(
            number(cfg, {"recover", "deafRecover", "deaf_recover"}, opt.config.hearingRecover), 0.f, 10.f);
    if (containsAny(cfg, {"cap", "deafCap", "deaf_cap"}))
        opt.config.hearingCap =
            clampValue(number(cfg, {"cap", "deafCap", "deaf_cap"}, opt.config.hearingCap), 0.f, 15.f);
    if (containsAny(cfg, {"gain", "volume"}))
        opt.tinnitusGain = clampValue(number(cfg, {"gain", "volume"}, opt.tinnitusGain), 0.f, 4.f);
    auto event = text(cfg, {"event", "sound", "id", "name"});
    if (!event.empty()) setCustomEvent(opt, event);
    if (containsAny(cfg, {"walls"})) opt.config.walls = flag(cfg, {"walls"}, opt.config.walls);
    if (containsAny(cfg, {"glassHearing", "glass_hearing"}))
        opt.config.glassHearing = percentage(number(cfg, {"glassHearing", "glass_hearing"}, 95.f), .95f);
    if (containsAny(cfg, {"playerScale", "player_scale"}))
        opt.playerControlScale = percentage(number(cfg, {"playerScale", "player_scale"}, 100.f), 1.f);
    if (containsAny(cfg, {"allyScale", "ally_scale"}))
        opt.allyControlScale = percentage(number(cfg, {"allyScale", "ally_scale"}, 100.f), 1.f);
}

inline void applyConcussPart(Options& opt, Part const& part) {
    opt.concuss = part.enabled;
    if (!part.enabled || !part.cfg) return;
    auto const* cfg = part.cfg;
    if (cfg->is_number()) {
        opt.config.concussRadius = clampValue(cfg->get<float>(), 0.f, 64.f);
        return;
    }
    if (!cfg->is_object()) return;
    if (flag(cfg, {"enabled"}, true) == false) {
        opt.concuss = false;
        return;
    }
    if (containsAny(cfg, {"radius", "concussRadius", "concuss_radius"}))
        opt.config.concussRadius = clampValue(
            number(cfg, {"radius", "concussRadius", "concuss_radius"}, opt.config.concussRadius), 0.f, 64.f);
    if (containsAny(cfg, {"hold", "concussHold", "concuss_hold"}))
        opt.config.concussHold =
            clampValue(number(cfg, {"hold", "concussHold", "concuss_hold"}, opt.config.concussHold), 0.f, 10.f);
    if (containsAny(cfg, {"recover", "concussRecover", "concuss_recover"}))
        opt.config.concussRecover = clampValue(
            number(cfg, {"recover", "concussRecover", "concuss_recover"}, opt.config.concussRecover), 0.f, 10.f);
    if (containsAny(cfg, {"slow", "concussSlow", "concuss_slow"}))
        opt.config.maxSlowdown = percentage(number(cfg, {"slow", "concussSlow", "concuss_slow"}, 40.f), .4f);
    if (containsAny(cfg, {"cap", "concussCap", "concuss_cap"}))
        opt.config.concussCap =
            clampValue(number(cfg, {"cap", "concussCap", "concuss_cap"}, opt.config.concussCap), 0.f, 15.f);
}

inline Options normalizeJson(Rules const& r, Kind kind, Json const& effects) {
    Options opt = optionsFromRules(r, kind);
    if (!effects.is_object() || effects.empty()) return opt;
    auto flashPart = component(effects, "flash", false);
    auto tinnitusPart = component(effects, "tinnitus", false);
    auto concussPart = effects.contains("concuss") ? component(effects, "concuss", kind == Flash)
                                                   : Part{kind == Flash, true, nullptr};
    applyFlashPart(opt, flashPart);
    applyTinnitusPart(opt, tinnitusPart);
    applyConcussPart(opt, concussPart);
    auto const radius = std::max(0.f, opt.config.maxRadius);
    opt.config.fullRadius = std::min(opt.config.fullRadius, radius);
    opt.config.concussRadius = std::min(opt.config.concussRadius, radius);
    if ((!opt.visual || opt.config.visualRadius <= 0.f) && (!opt.hearing || opt.config.hearingRadius <= 0.f) &&
        (!opt.concuss || opt.config.concussRadius <= 0.f))
        opt.visual = opt.hearing = opt.concuss = false;
    return opt;
}
} // namespace detail

inline float bossControlScale(Rules const& r) {
    return bt::flash::clamp01(detail::safeNumber(r[rule::bossStunScale], 0.f) * .01f);
}
inline Options optionsFromRules(Rules const& r, Kind kind = Flash) { return detail::optionsFromRules(r, kind); }
inline Options normalizeJson(Rules const& r, Kind kind, Json const& effects) {
    return detail::normalizeJson(r, kind, effects);
}
} // namespace bt::flash
