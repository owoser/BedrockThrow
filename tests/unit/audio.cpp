// SPDX-License-Identifier: GPL-3.0-only
#include "state/Audio.h"
#include "state/Presentation.h"
#include "state/Action.h"
#include "state/Bottle.h"
#include <cassert>
#include <cstdio>
#include <limits>

int main() {
    using namespace bt;
    using namespace bt::audio;
    auto mix = defaults;
    static_assert(defaults == Mix{100, 20, 20, 20, 20, 100, 65, 60, 20, 1, 1});
    static_assert(bank[unsigned(Cue::Ignite)].category == Mechanism);
    for (unsigned i = 0; i < unsigned(Cue::Count); ++i) {
        auto c = static_cast<Cue>(i);
        assert(gain(mix, c) > 0 && gain(mix, c) <= 1);
        auto silent = mix;
        silent[bank[i].category] = 0;
        assert(gain(silent, c) == 0);
    }
    assert(gain(mix, Cue::Count) == 0);
    mix[Master] = 46;
    assert(std::abs(gain(mix, Cue::Pull) - .092f) < .0001f);
    mix[FlyBy] = 0;
    assert(gain(mix, Cue::Pass) == 0 && gain(mix, Cue::Swing) > 0);
    mix[Master] = 0;
    assert(gain(mix, Cue::Blast) == 0);
    assert(surface("minecraft:iron_block") == Cue::Metal);
    assert(surface("minecraft:birch_log") == Cue::Wood);
    assert(surface("minecraft:oak_leaves") == Cue::Soft);
    assert(surface("minecraft:grass_block") == Cue::Soft);
    assert(surface("minecraft:sandstone") == Cue::Stone);
    assert(surface("example:unknown") == Cue::Stone);

    static_assert(recoveryDelay(0) == 520 && recoveryDelay(10) == 520 && recoveryDelay(16) == 800);
    static_assert(returnDuration(.2f, false) == 450 && returnDuration(.35f, false) == 600);
    static_assert(returnDuration(.3f, true) == 450 && returnDuration(.365f, true) == 700);
    static_assert(bottleLight(.249f, 0) == 0 && bottleLight(.25f, 0) == 10 && bottleLight(.365f, 0) == 15);
    static_assert(bottleLight(.364f, 0) == 10 && bottleLight(.65f, .58f) == 15);
    static_assert(bottleLight(.65f, -.1f) == 0 && bottleLight(.65f, .59f) == 0 && bottleLight(1.f, 0) == 0);
    assert(poseTime(2519, 1000, 0, 2000) > 1.51f && poseTime(2520, 1000, 0, 2000) == 0.f);
    constexpr auto returnMs = returnDuration(.65f, false);
    float last = .65f;
    bool crossed = false;
    for (unsigned ms = 0; ms <= returnMs; ++ms) {
        auto t = float(ms) / returnMs;
        auto pose = retract(.65f, t, false);
        assert(pose >= 0 && pose <= last && pose < .7f);
        crossed |= pose >= .3f && pose <= .42f;
        last = pose;
        assert(retract(.52f, t, true) >= .52f);
        assert(retract(.1f, t, true) <= .1f);
    }
    assert(last == 0 && crossed);
    assert(retract(.52f, 1, true) == .65f);
    assert(bottleReady(120) == 650 && bottleReady(1000) == 850);
    assert(poseTime(1700, 1000, 0, 0) == .65f);
    assert(poseTime(1800, 1000, 1700, 0) >= .7f);
    assert(poseTime(2130, 1000, 1700, 2000) > 1.12f);
    ArmMotion motion;
    motion.step(0, 0, 0, 179, false, false);
    motion.step(0, 0, 0, -179, false, false);
    assert(std::abs(motion.sway) < .1f);
    motion.step(.3f, -.55f, 0, 50, true, false);
    motion.step(0, 0, 0, 50, false, true);
    assert(motion.lift < 0);
    motion.step(std::numeric_limits<float>::quiet_NaN(), 0, 0, 0, false, false);
    assert(!motion.ready && motion.lift == 0);
    std::puts("PASS: mix, materials, arm motion, pin return and wick retraction");
}
