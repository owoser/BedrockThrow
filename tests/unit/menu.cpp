// SPDX-License-Identifier: GPL-3.0-only
// Production-header offline tests for the Alt+B menu model. No runtime or
// private include stub is used: -DBT_UNIT_TEST selects Settings.h's plain C++
// layout so the real pack/Registry.h and production MenuModel.cpp compile
// without LeviLamina linkage.
#ifndef BT_UNIT_TEST
#define BT_UNIT_TEST
#endif

#include "pack/Registry.h"
#include "MenuModel.h"
#include "../../src-client/core/LocalPrefs.h"
#include "../../src-client/core/SmokePolicy.h"
#include <algorithm>
#include <cassert>
#include <cmath>
#include <cstdio>
#include <map>
#include <utility>

namespace {
using namespace bt;

pack::Item item(std::string id, std::string name, std::string pack, Kind kind, int order = 10) {
    pack::Item result;
    result.id = std::move(id);
    result.name = std::move(name);
    result.pack = std::move(pack);
    result.kind = kind;
    result.order = order;
    return result;
}

size_t moduleFieldCount(rule::Page page) {
    size_t count = 0;
    for (auto const& field : rule::fields)
        if (field.page == page) ++count;
    return count;
}
} // namespace

int main() {
    using namespace bt::ui;
    namespace rule = bt::rule;

    rule::Key key = rule::enabled;
    assert(keyFromName("smokeRadius", key) && key == rule::smokeRadius);
    assert(keyFromName("rules.curve", key) && key == rule::curve);
    assert(keyFromName("pvpHideName", key) && key == rule::pvpHideName);
    assert(keyFromName("smokeVoxels", key) && key == rule::smokeVoxels);
    assert(keyFromName("dispelRadius", key) && key == rule::dispelRadius);
    assert(keyFromName("smokeHidePlayers", key) && key == rule::smokeHidePlayers);
    assert(keyFromName("smokeHideMobs", key) && key == rule::smokeHideMobs);
    assert(keyFromName("smokeHideOutlines", key) && key == rule::smokeHideOutlines);
    assert(!rule::visibleInGeneralMenu(rule::smokeHidePlayers));
    assert(!rule::visibleInGeneralMenu(rule::smokeHideMobs));
    assert(rule::visibleInGeneralMenu(rule::smokeHideOutlines));
    assert(keyFromName("tab title", key) == false);
    assert(!keyFromName("not_a_field", key));

    // Per-kind fields are generated from the real Registry Item and Rules.h
    // schema, with author metadata first and the complete module appended.
    auto frag = item("bedrock_throw:m67_frag", "M67 破片手榴弹", "default", Frag);
    frag.fields.push_back({"maxDamage", "主伤害", "input", 10, 50, 2});
    frag.fields.push_back({"smokeRadius", "错误模块", "slider", 1, 12, .5});
    frag.defaults[rule::maxDamage] = 28;
    auto fragFields = editorFields(frag);
    assert(!fragFields.empty());
    assert(fragFields[0].key == rule::maxDamage && fragFields[0].label == "主伤害");
    assert(fragFields[0].lo == 10 && fragFields[0].hi == 50 && fragFields[0].step == 2);
    assert(fragFields[0].kind == Control::Number);
    bool fragmentsHaveSmoke = false;
    bool fragmentsHaveGeneral = false;
    for (auto const& field : fragFields) {
        fragmentsHaveSmoke |= field.key == rule::smokeRadius;
        fragmentsHaveGeneral |= rule::fields[size_t(field.key)].page == rule::General;
    }
    assert(!fragmentsHaveSmoke && !fragmentsHaveGeneral);
    assert(fragFields.size() == moduleFieldCount(rule::M67) + moduleFieldCount(rule::Perception) +
                                 moduleFieldCount(rule::Physics));
    assert(fragFields[0].group == rule::M67);
    bool fragPerception = false;
    for (auto const& field : fragFields) fragPerception |= field.key == rule::pvpHideName;
    assert(fragPerception);
    frag.trigger = "impact";
    auto fragImpact = editorFields(frag);
    assert(fragImpact.size() == moduleFieldCount(rule::M67) + moduleFieldCount(rule::Perception));
    bool fragPhysics = false;
    for (auto const& field : fragImpact) fragPhysics |= field.group == rule::Physics;
    assert(!fragPhysics && rule::fields[size_t(rule::dispelRadius)].initial == 3.5f);

    auto smoke = item("test:blue_smoke", "蓝色烟雾弹", "test", Smoke, 5);
    smoke.fields.push_back({"smokeRadius", "半径", "slider", 1, 12, .5});
    smoke.defaults[rule::smokeRadius] = 6;
    auto smokeFields = editorFields(smoke);
    assert(smokeFields[0].key == rule::smokeRadius && smokeFields[0].label == "半径");
    assert(smokeFields[0].lo == 1 && smokeFields[0].hi == 12 && smokeFields[0].step == .5);
    assert(smokeFields[0].kind == Control::Slider);
    assert(smokeFields.size() == moduleFieldCount(rule::M18) + moduleFieldCount(rule::Perception) +
                                  moduleFieldCount(rule::Physics) - 2);
    bool hasSmokeLife = false, hasSmokePerception = false, hasSmokeVoxels = false, hasSmokeVoxelSize = false;
    bool hasSmokeActive = false, hasPvpHide = false;
    int lastM18 = -1, firstPerception = -1, lastPerception = -1, firstPhysics = -1;
    for (int i = 0; i < int(smokeFields.size()); ++i) {
        auto const& field = smokeFields[size_t(i)];
        assert(field.key != rule::selfSmoke && field.key != rule::creativeSmoke);
        auto page = rule::fields[size_t(field.key)].page;
        assert(page == rule::M18 || page == rule::Perception || page == rule::Physics);
        assert(field.group == page);
        if (page == rule::M18) lastM18 = i;
        if (page == rule::Perception) {
            if (firstPerception < 0) firstPerception = i;
            lastPerception = i;
        }
        if (page == rule::Physics && firstPhysics < 0) firstPhysics = i;
        if (field.key == rule::smokeFollow) assert(field.choice());
        if (field.key == rule::smokeVoxelSize) {
            hasSmokeVoxelSize = true;
            assert(field.choice() && field.lo == .25f && field.hi == 1.f && field.step == .25f);
        }
        hasSmokeLife |= field.key == rule::smokeLife;
        hasSmokeVoxels |= field.key == rule::smokeVoxels;
        hasSmokeActive |= field.key == rule::smokeActive;
        if (field.key == rule::pvpHideName) {
            hasPvpHide = true;
            assert(field.toggle() && field.initial == 1.f);
        }
        hasSmokePerception |= page == rule::Perception;
    }
    assert(hasSmokeLife && hasSmokeVoxels && hasSmokeVoxelSize && hasSmokeActive && hasSmokePerception && hasPvpHide);
    assert(lastM18 >= 0 && firstPerception > lastM18 && lastPerception > firstPerception && firstPhysics > lastPerception);
    assert(rule::fields[size_t(rule::smokeVoxelSize)].initial == .5f);
    assert(rule::fields[size_t(rule::smokeVoxels)].initial == 4096.f);
    assert(rule::fields[size_t(rule::smokeActive)].initial == 32.f);
    assert(std::string_view(rule::fields[size_t(rule::smokeActive)].title) == "每作用域活跃烟团上限");
    for (auto key : {rule::smokeHidePlayers, rule::smokeHideMobs, rule::smokeHideOutlines}) {
        auto const& spec = rule::fields[size_t(key)];
        float expected = key == rule::smokeHideOutlines ? 1.f : 0.f;
        assert(spec.page == rule::General && spec.initial == expected && spec.toggle() && spec.title[0]);
    }
    assert(rule::fields[size_t(rule::smokeHeight)].initial == 5.f);
    assert(defaultValue(smoke, smokeFields[0]) == 6);

    // A generated smoke particle owns the real color. The tint rule remains
    // visible for compatibility, but the UI model locks it and reports the
    // declared custom color instead of a selectable white preset.
    smoke.smokeParticle = "test:blue_smoke_smoke";
    smoke.effects = nlohmann::json{{"smoke", nlohmann::json{{"color", " #438AFF "}}}};
    auto colorStatus = smokeColorStatus(smoke);
    assert(colorStatus.particle && colorStatus.custom && colorStatus.value == "#438AFF");
    assert(lockedField(smoke, rule::tint));
    assert(!lockedField(smoke, rule::smokeRadius));
    assert(std::any_of(smokeFields.begin(), smokeFields.end(),
                       [](auto const& field) { return field.key == rule::tint; }));
    auto fixedParticle = smoke;
    fixedParticle.effects = nlohmann::json::object();
    colorStatus = smokeColorStatus(fixedParticle);
    assert(colorStatus.particle && !colorStatus.custom && colorStatus.value.empty());
    assert(lockedField(fixedParticle, rule::tint));
    auto flash = item("bedrock_throw:m84_flash", "M84 闪光震撼弹", "default", Flash);
    auto flashFields = editorFields(flash);
    assert(flashFields.size() == moduleFieldCount(rule::M84) + moduleFieldCount(rule::Perception) +
                                 moduleFieldCount(rule::Physics));
    bool flashFull = false, blindHold = false, flashBack = false;
    for (auto const& f : flashFields) {
        flashFull |= f.key == rule::flashFullRadius;
        blindHold |= f.key == rule::blindHold;
        if (f.key == rule::back) {
            flashBack = true;
            assert(f.step == 1.f && f.initial == 12.f);
        }
        assert(f.key != rule::selfSmoke && f.key != rule::creativeSmoke);
    }
    assert(flashFull && blindHold && flashBack);

    unsigned localPrefs = (unsigned('B') + 256u + 512u) | visual::defaults;
    assert(local::valid(localPrefs) && local::quality(localPrefs) == 2);
    assert(!local::particlesOnly(localPrefs) && !local::darkFlash(localPrefs) &&
           !local::noShake(localPrefs) && !local::noRing(localPrefs));
    unsigned access = localPrefs | local::smokeParticlesOnly | local::flashDark | local::flashNoShake | local::flashNoRing;
    assert(local::valid(access) && local::particlesOnly(access) && local::darkFlash(access) &&
           local::noShake(access) && local::noRing(access));
    assert(local::valid(access & ~(3u << 21)) && local::quality(access & ~(3u << 21)) == 0);
    assert(!local::valid(access | (1u << 27)));
    assert(local::valid((access & ~255u) | 0x41u));

    pack::Catalog policyCatalog;
    auto policy = smokeview::nameplateRule(policyCatalog);
    assert(policy.hide && policy.thickness == 1.f);
    auto m18 = item("bedrock_throw:m18_smoke", "M18 烟雾弹", "default", Smoke);
    m18.rules[rule::pvpHideName] = 0;
    m18.rules[rule::perceptionThickness] = 2.75f;
    policyCatalog.items.push_back(m18);
    policy = smokeview::nameplateRule(policyCatalog);
    assert(!policy.hide && std::abs(policy.thickness - 2.75f) < .001f);
    policyCatalog.items[0].rules[rule::pvpHideName] = 1;
    policyCatalog.items[0].rules[rule::perceptionThickness] = 4.25f;
    policy = smokeview::nameplateRule(policyCatalog);
    assert(policy.hide && std::abs(policy.thickness - 4.25f) < .001f);
    assert(smokeview::nameplateRule(std::shared_ptr<pack::Catalog const>{}).hide);
    policyCatalog.items[0].rules[rule::perceptionThickness] = 99.f;
    assert(smokeview::nameplateRule(policyCatalog).thickness == 8.f);

    auto noParticle = smoke;
    noParticle.smokeParticle.clear();
    colorStatus = smokeColorStatus(noParticle);
    assert(!colorStatus.particle && !colorStatus.custom);
    assert(!lockedField(noParticle, rule::tint));

    // Read-only authority pages disable rule reset/save while local preference
    // and tool pages stay usable; conflicts keep reload but block save.
    auto readonlyRule = actionAvailability(true, false, false, false);
    assert(!readonlyRule.reset && !readonlyRule.save);
    auto writableRule = actionAvailability(true, false, true, false);
    assert(writableRule.reset && writableRule.save);
    auto localOnly = actionAvailability(false, true, false, false);
    assert(localOnly.reset && localOnly.save);
    auto toolPage = actionAvailability(false, false, false, false);
    assert(toolPage.reset && !toolPage.save);
    auto conflicted = actionAvailability(true, false, true, true);
    assert(conflicted.reset && !conflicted.save);

    // Control aliases, toggle stepping and numeric parsing all stay in the
    // production model rather than being duplicated by Overlay.cpp.
    auto toggle = smokeFields[0];
    toggle.label = "允许";
    toggle.control = "switch";
    toggle.lo = 0;
    toggle.hi = 1;
    toggle.step = 1;
    smoke.fields.insert(smoke.fields.begin(), {"smokeCook", "允许", "switch", 0, 1, 1});
    auto switchFields = editorFields(smoke);
    auto switched = std::find_if(switchFields.begin(), switchFields.end(),
                                 [](auto const& field) { return field.key == rule::smokeCook; });
    assert(switched != switchFields.end() && switched->toggle());
    toggle.kind = Control::Toggle;
    assert(stepValue(toggle, 0, 1) == 1 && stepValue(toggle, 1, 1) == 0);

    auto choice = smokeFields[0];
    choice.kind = Control::Choice;
    choice.lo = 0;
    choice.hi = 3;
    choice.step = 1;
    assert(stepValue(choice, 3, 1) == 0);
    assert(stepValue(choice, 0, -1) == 3);

    float parsed = 0;
    assert(parseNumber(smokeFields[0], "6.5", parsed) && std::abs(parsed - 6.5f) < .001f);
    assert(parseNumber(smokeFields[0], "+6.5", parsed) && std::abs(parsed - 6.5f) < .001f);
    assert(!parseNumber(smokeFields[0], "6.3", parsed));
    assert(!parseNumber(smokeFields[0], "13", parsed));
    assert(!parseNumber(smokeFields[0], "nan", parsed));
    assert(!parseNumber(smokeFields[0], "", parsed));
    assert(formatNumber(3.5f).find("3.5") != std::string::npos);

    // Navigation is grouped by pack (default first), ordered inside a group,
    // filters hidden items, and appends legacy SDK entries separately.
    pack::Catalog catalog;
    catalog.packs.push_back({"test", "测试包", "1.2.0", "测试", {"A"}});
    catalog.packs.push_back({"default", "官方默认包", "1.0.0", "内置", {"BedrockThrow"}});
    auto defItem = item("bedrock_throw:m67_frag", "M67 破片手榴弹", "default", Frag);
    auto hidden = item("test:hidden", "隐藏烟", "test", Smoke, 1);
    hidden.visible = false;
    auto second = item("test:blue_smoke_2", "蓝色烟雾弹二号", "test", Smoke, 20);
    catalog.items = {smoke, hidden, second, defItem};
    std::vector<ExtraEntry> extras{{"minecraft:snowball", "Snowball"}};
    auto nav = buildNavigation(catalog, extras, "");
    assert(nav[0].kind == NavKind::Header && nav[0].id == "default" && nav[0].count == 1);
    assert(nav[1].kind == NavKind::Item && nav[1].id == defItem.id);
    assert(nav[2].kind == NavKind::Header && nav[2].id == "test" && nav[2].count == 2);
    assert(nav[3].kind == NavKind::Item && nav[3].id == smoke.id);
    assert(nav[4].kind == NavKind::Item && nav[4].id == second.id);
    assert(nav.back().kind == NavKind::Extra && nav.back().id == "minecraft:snowball");
    auto chinese = buildNavigation(catalog, extras, "蓝色");
    assert(chinese.size() == 3 && chinese[0].kind == NavKind::Header && chinese[0].id == "test" &&
           chinese[1].id == smoke.id && chinese[2].id == second.id);
    auto packSearch = buildNavigation(catalog, extras, "TEST 蓝色");
    assert(packSearch.size() == 3);
    auto sdk = buildNavigation(catalog, extras, "snow");
    assert(sdk.size() == 2 && sdk[0].kind == NavKind::Header && sdk[1].kind == NavKind::Extra);
    assert(buildNavigation(catalog, extras, "no-match-anywhere").empty());

    PackConfig config;
    assert(parsePackConfig(R"({"disabled":["test","test",""],"order":["default","test","test"]})", config));
    assert(config.valid && config.disabled.size() == 1 && config.order.size() == 2);
    auto states = packStates(catalog, config);
    assert(states.size() == 2);
    std::map<std::string, bool> enabled;
    for (auto const& state : states) enabled.emplace(state.id, state.enabled);
    assert(enabled.at("default") && !enabled.at("test"));
    auto restored = packStates({}, config);
    assert(restored.size() == 2 && restored.front().id == "test" && !restored.front().enabled);
    config.disabled.clear();
    restored = packStates({}, config);
    assert(restored.size() == 2 && restored.back().id == "test" && restored.back().enabled);
    config.disabled = {"default"};
    states = packStates(catalog, config);
    enabled.clear();
    for (auto const& state : states) enabled.emplace(state.id, state.enabled);
    assert(enabled.at("default") && enabled.at("test"));
    assert(!parsePackConfig("[1,2,3]", config));
    assert(!parsePackConfig("{bad", config));

    std::puts("PASS: MenuModel production-header navigation, grouping, search, editors, controls, smoke lock, readonly actions, parsing and pack state");
}


