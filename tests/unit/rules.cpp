// SPDX-License-Identifier: GPL-3.0-only
#include "config/Rules.h"
#include "state/Action.h"
#include <cassert>
#include <cstdio>
#include <limits>

int main() {
    using namespace bt;
    using namespace bt::rule;
    static_assert(count == 141 && bounce == 75 && ceilingLight == 88 && smokeVoxelSize == 89);
    static_assert(!introducedInV4(ceilingLight) && introducedInV4(smokeVoxelSize));
    static_assert(!introducedInV4(smokeHidePlayers) && !introducedInV4(smokeHideMobs) &&
                  !introducedInV4(smokeHideOutlines));
    static_assert(sizeof(Rules) == count * sizeof(float));
    static_assert(64ull * 2ull * sizeof(Rules) < 256ull * 1024ull);
    assert(Rules{}[back] == 12.f);
    assert(!Rules{}.error());
    assert(std::abs(Rules{}[smokeVoxelSize] - .5f) < .001f);
    assert(Rules{}[smokeRadius] == 6.f && Rules{}[smokeHeight] == 5.f && Rules{}[smokeVoxels] == 4096.f && Rules{}[smokeActive] == 32.f);
    assert(Rules{}[smokeHidePlayers] == 1.f && Rules{}[smokeHideMobs] == 1.f && Rules{}[smokeHideOutlines] == 1.f);
    assert(std::string_view(rule::fields[size_t(smokeActive)].title) == "每作用域活跃烟团上限");
    assert(rule::fields[size_t(smokeHidePlayers)].page == General && rule::fields[size_t(smokeHidePlayers)].toggle());
    Rules explicitHeight;
    explicitHeight[smokeHeight] = 3.5f;
    assert(explicitHeight[smokeHeight] == 3.5f && !explicitHeight.error());
    assert(Rules{}[blindHold] == 1.8f && Rules{}[blindFade] == 2.f);
    assert(Rules{}[deafHold] == 2.f && Rules{}[deafRecover] == 3.5f);
    assert(std::abs(legacyBlindHold(4) - 1.8f) < .001f && std::abs(legacyBlindFade(4) - 2.2f) < .001f);
    assert(std::abs(legacyDeafHold(6) - 2.2f) < .001f && std::abs(legacyDeafRecover(6) - 3.8f) < .001f);
    for (float total : {1.f, 3.f, 5.f, 7.f}) {
        int const tenths = legacyTenths(total);
        int const hold = legacyBlindHoldTenths(tenths);
        int const fade = tenths - hold;
        assert(std::abs(legacyBlindHold(total) - float(hold) / 10.f) < .001f);
        assert(std::abs(legacyBlindFade(total) - float(fade) / 10.f) < .001f);
    }
    assert(legacyTenths(1.f) == 10 && legacyBlindHoldTenths(10) == 5);
    assert(legacyTenths(3.f) == 30 && legacyBlindHoldTenths(30) == 14);
    assert(legacyTenths(5.f) == 50 && legacyBlindHoldTenths(50) == 23);
    assert(legacyTenths(7.f) == 70 && legacyBlindHoldTenths(70) == 32);
    assert(legacyDeafHoldTenths(60) == 22);
    Rules legacy;
    legacy[blind] = 4;
    legacy[ringing] = 6;
    legacy.deriveLegacyCurves();
    assert(legacy[blind] == 4 && legacy[blindHold] == 1.8f && legacy[blindFade] == 2.2f);
    assert(legacy[ringing] == 6 && legacy[deafHold] == 2.2f && legacy[deafRecover] == 3.8f);
    Rules precision;
    precision[bounce] = .2175f;
    assert(!precision.error());
    precision[waterDrag] = 1.01f;
    assert(precision.error());
    static_assert(ids.size() == Unknown && actors.size() == ids.size());
    for (int i = 0; i < Unknown; ++i) {
        assert(identify(ids[i]) == i);
        assert(!preset(i).error());
    }
    assert(identify("minecraft:stick") == Unknown);
    constexpr std::array ownerKeys{selfFrag, selfSmoke, selfFlash, selfBottle};
    constexpr std::array creativeKeys{creativeFrag, creativeSmoke, creativeFlash, creativeBottle};
    for (int i = 0; i < 4; ++i) {
        auto defaults = preset(i);
        assert(!defaults[creative] && !defaults[testShield]);
        for (auto kind : {Frag, Smoke, Flash, Bottle}) {
            for (bool isOwner : {false, true})
                for (bool creativeMode : {false, true}) {
                    assert(defaults.affects(kind, isOwner, creativeMode, false));
                    assert(!defaults.affects(kind, isOwner, creativeMode, true));
                    for (auto key : {players, self, affectCreative, ownerKeys[kind], creativeKeys[kind]}) {
                        auto changed = defaults;
                        changed[key] = 0;
                        bool suppressed = key == players || (isOwner && (key == self || key == ownerKeys[kind])) ||
                                          (creativeMode && (key == affectCreative || key == creativeKeys[kind]));
                        assert(changed.affects(kind, isOwner, creativeMode, false) == !suppressed);
                        if (key == ownerKeys[kind] || key == creativeKeys[kind])
                            assert(changed.affects(Kind((int(kind) + 1) % 4), isOwner, creativeMode, false));
                    }
                }
        }
    }
    assert(!introducedInV2(selfFlash) && !introducedInV2(self) && introducedInV2(creativeFlash));
    assert(!Rules{}.affects(Unknown, true, true, false));
    std::puts("PASS: global and per-item eligibility, spectator, creative and owner defaults");
    for (int i = 0; i < 4; ++i)
        assert(preset(i)[push] == 0);
    Rules r;
    assert(r.value == preset(0).value && !r[blocks] && !r[fire]);
    for (auto f : fields) {
        assert(fields[f.key].key == f.key);
        if (f.page != Physics) {
            auto aligned = [&](float value) {
                return std::abs(value / f.step - std::round(value / f.step)) <= .001f;
            };
            assert(aligned(f.initial) && aligned(f.lo) && aligned(f.hi));
        }
        for (float bad : {f.lo - f.step, f.hi + f.step, f.lo + .5f * f.step,
                          std::numeric_limits<float>::quiet_NaN(), std::numeric_limits<float>::infinity()}) {
            auto invalid = r;
            invalid[f.key] = bad;
            if (f.page == Physics && bad >= f.lo && bad <= f.hi) assert(!invalid.error());
            else assert(invalid.error());
        }
    }
    auto invalid = r;
    invalid[minDamage] = 31;
    assert(invalid.error());
    invalid = r;
    invalid[killRadius] = 9;
    assert(invalid.error());
    invalid[kill] = 0;
    assert(!invalid.error());
    invalid[smokeLife] = 4;
    assert(invalid.error());
    invalid = r;
    invalid[back] = 12;
    assert(!invalid.error());
    invalid[back] = 13;
    assert(!invalid.error());
    invalid[back] = 12.5f;
    assert(invalid.error());
    invalid = r;
    invalid[flashFullRadius] = 17;
    assert(invalid.error());
    invalid = r;
    invalid[flashConcussRadius] = 17;
    assert(invalid.error());
    // Panel::readLegacyGlobal and readItemRules share this production load gate
    // for preset import and world config restore.
    for (int schema = 1; schema <= 6; ++schema) {
        Rules importedPreset;
        importedPreset[flashRadius] = 2;
        assert(importedPreset.error());
        assert(validateLoadedRules(importedPreset, schema));
        assert(importedPreset[flashFullRadius] == 2 && importedPreset[flashConcussRadius] == 2);
    }
    Rules strictImport;
    strictImport[flashRadius] = 2;
    assert(!validateLoadedRules(strictImport, 7));
    Rules strictExplicit;
    strictExplicit[flashRadius] = 2;
    strictExplicit[flashFullRadius] = 4;
    strictExplicit[flashConcussRadius] = 6.5f;
    assert(!validateLoadedRules(strictExplicit, 7));
    assert(strictExplicit.error());
    assert(r.damage(0) == 30 && r.damage(4) == 16 && r.damage(8) == 2 && r.damage(9) == 0);
    r[curve] = 1;
    assert(r.damage(4) == 9);
    r[curve] = 2;
    assert(r.damage(4) == 30);
    assert(std::abs(r.flashPower(8, 1) - .5f) < .001f && std::abs(r.flashPower(8, -1) - .06f) < .001f &&
           !r.flashPower(17, 1));
    r[back] = 25;
    assert(std::abs(r.flashPower(8, -1) - .125f) < .001f);
    assert(!r.smokeScale(-1) && r.smokeScale(1) == .5f && r.smokeScale(15) == 1);
    assert(r.smokeScale(18.5f) == .5f && !r.smokeScale(20));
    assert(r.canCook(Frag) && r.canCook(Smoke) && r.canCook(Flash) && !r.canCook(Bottle));
    r[smokeFuse] = 1.25f;
    const auto held = r;
    r[smokeFuse] = 3;
    Action a{0, 0};
    assert(a.arm(13, 650, 650, held.fuseFor(Smoke)) && a.deadline == 38);
    assert(r.fuseFor(Smoke) == 60 && r.fuseFor(Frag) == 70 && r.fuseFor(Flash) == 30);
    std::puts("PASS: rule fields, presets, validation, damage, smoke, flash and fuse snapshots");
}
