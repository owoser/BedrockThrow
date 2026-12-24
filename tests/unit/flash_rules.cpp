// SPDX-License-Identifier: GPL-3.0-only
#include "state/FlashRules.h"
#include <cassert>
#include <cmath>
#include <cstdio>
#include <string_view>

static bool near(float a, float b, float eps = 0.001f) { return std::abs(a - b) <= eps; }

int main() {
    using namespace bt;
    using namespace bt::flash;
    Rules r;
    for (float full : {0.f, 1.f, 2.f}) {
        Rules edge;
        edge[rule::flashRadius] = 16.f;
        edge[rule::flashFullRadius] = full;
        auto mappedEdge = optionsFromRules(edge, Flash);
        assert(mappedEdge.config.fullRadius == full);
    }
    r[rule::flashRadius] = 2.f;
    r[rule::flashFullRadius] = 1.f;
    r[rule::flashConcussRadius] = 0.f;
    auto packOverride = optionsFromRules(r, Flash);
    assert(packOverride.config.maxRadius == 2.f && packOverride.config.fullRadius == 1.f);
    assert(packOverride.config.concussRadius == 0.f);
    r = Rules{};
    auto def = optionsFromRules(r, Flash);
    assert(def.visual && def.hearing && def.concuss);
    assert(def.config.fullRadius == 4.f && def.config.maxRadius == 16.f);
    assert(near(def.config.backScale, .12f) && def.config.concussRadius == 6.5f);
    assert(near(def.config.visualHold, 1.8f) && near(def.config.visualRecover, 2.f));
    assert(near(def.config.visualCap, 4.5f) && near(def.config.hearingCap, 6.5f));
    assert(near(def.config.glassVisual, .85f) && near(def.config.glassHearing, .95f));
    assert(near(def.config.glassConcuss, .9f) && near(def.config.maxSlowdown, .4f));

    r[rule::flashRadius] = 20.f;
    r[rule::flashFullRadius] = 5.f;
    r[rule::flashConcussRadius] = 8.f;
    r[rule::back] = 30.f;
    r[rule::blindHold] = 1.2f;
    r[rule::blindFade] = 1.8f;
    r[rule::blindCap] = 5.f;
    r[rule::deafHold] = 2.2f;
    r[rule::deafRecover] = 3.3f;
    r[rule::deafCap] = 7.f;
    r[rule::concussHold] = .5f;
    r[rule::concussRecover] = 1.5f;
    r[rule::concussSlow] = 60.f;
    r[rule::glassVision] = 50.f;
    r[rule::glassHearing] = 70.f;
    r[rule::glassConcuss] = 80.f;
    r[rule::smokeFlashScale] = 20.f;
    r[rule::playerControlScale] = 50.f;
    r[rule::allyControlScale] = 25.f;
    r[rule::distance] = 0.f;
    r[rule::facing] = 0.f;
    r[rule::walls] = 0.f;
    auto configured = optionsFromRules(r, Flash);
    assert(configured.config.maxRadius == 20.f && configured.config.fullRadius == 5.f);
    assert(configured.config.visualRadius == 20.f && configured.config.hearingRadius == 20.f);
    assert(configured.config.concussRadius == 8.f && near(configured.config.backScale, .3f));
    assert(near(configured.config.visualCap, 5.f) && near(configured.config.hearingCap, 7.f));
    assert(near(configured.config.glassVisual, .5f) && near(configured.config.glassHearing, .7f));
    assert(near(configured.config.glassConcuss, .8f) && near(configured.config.smokeFlashScale, .2f));
    assert(near(configured.config.maxSlowdown, .6f) && near(configured.playerControlScale, .5f));
    assert(near(configured.allyControlScale, .25f));
    assert(!configured.config.distance && !configured.config.facing && !configured.config.walls);
    auto nonFlash = optionsFromRules(r, Frag);
    assert(!nonFlash.visual && !nonFlash.hearing && !nonFlash.concuss);

    nlohmann::json effects = {
        {"flash",
         {{"radius", 10.f},
          {"duration", 3.f},
          {"walls", false},
          {"back", 20},
          {"smoke_flash_scale", .25},
          {"glass_vision", .5}}},
        {"tinnitus", {{"radius", 12.f}, {"duration", 4.5f}, {"gain", .7f}, {"event", "my:ring"}}},
        {"concuss", {{"radius", 7.f}, {"hold", .4f}, {"recover", 1.6f}, {"slow", 60.f}, {"cap", 4.f}}}};
    auto mapped = normalizeJson(r, Flash, effects);
    assert(mapped.visual && mapped.hearing && mapped.concuss);
    assert(mapped.config.visualRadius == 10.f && mapped.config.hearingRadius == 12.f);
    assert(near(mapped.config.visualHold + mapped.config.visualRecover, 3.f));
    assert(near(mapped.config.hearingHold + mapped.config.hearingRecover, 4.5f));
    assert(!mapped.config.walls && near(mapped.config.backScale, .2f));
    assert(near(mapped.config.smokeFlashScale, .25f) && near(mapped.config.glassVisual, .5f));
    assert(near(mapped.tinnitusGain, .7f) && mapped.customTinnitus);
    assert(std::string_view(mapped.tinnitusEvent.data()) == "my:ring");
    assert(mapped.config.concussRadius == 7.f && near(mapped.config.concussHold, .4f));
    assert(near(mapped.config.concussRecover, 1.6f) && near(mapped.config.maxSlowdown, .6f));
    assert(near(mapped.config.concussCap, 4.f));
    auto fractionalSlow = normalizeJson(r, Flash, {{"concuss", {{"slow", .35f}}}});
    assert(near(fractionalSlow.config.maxSlowdown, .35f));

    auto stringEvent = normalizeJson(r, Flash, {{"flash", true}, {"tinnitus", "custom.ring"}});
    assert(stringEvent.visual && stringEvent.hearing && stringEvent.concuss);
    assert(stringEvent.customTinnitus && std::string_view(stringEvent.tinnitusEvent.data()) == "custom.ring");

    auto onlyTinnitus = normalizeJson(r, Flash, {{"tinnitus", true}});
    assert(!onlyTinnitus.visual && onlyTinnitus.hearing && onlyTinnitus.concuss);
    auto disabled = normalizeJson(r, Flash, {{"flash", false}, {"tinnitus", false}, {"concuss", false}});
    assert(!disabled.visual && !disabled.hearing && !disabled.concuss);

    Config c;
    setVisualTotal(c, 4.f);
    assert(near(c.visualHold + c.visualRecover, 4.f));
    setHearingTotal(c, 6.f);
    assert(near(c.hearingHold + c.hearingRecover, 6.f));
    setLegacyBackPercent(c, 25.f);
    assert(near(c.backScale, .25f));

    std::puts("PASS: rules, percent mapping, flash/tinnitus/concuss components, legacy totals and events");
    return 0;
}
