// SPDX-License-Identifier: GPL-3.0-only
#include "FlashAudio.h"
#include "FlashView.h"
#include "state/Flash.h"
#include <algorithm>
#include <cassert>
#include <cmath>
#include <cstdio>
#include <limits>

static bool near(float a, float b, float eps = .0015f) { return std::abs(a - b) <= eps; }

int main() {
    using namespace bt;
    using namespace bt::flashaudio;
    using namespace bt::flashview;

    assert(near(environmentGain(0.f), 1.f));
    assert(near(environmentGain(.36f), std::pow(.5f, 1.3f)));
    assert(environmentGain(.72f) == 0.f && environmentGain(1.f) == 0.f);
    assert(environmentGain(-1.f) == 1.f && environmentGain(std::numeric_limits<float>::quiet_NaN()) == 1.f);

    assert(near(ringLevel(1.f), defaultRingCap));
    assert(near(ringLevel(.4f), .34f));
    assert(near(ringLevel(.2f), .17f));
    assert(near(ringLevel(.4f, .2f), .2f));
    auto mix = audio::defaults;
    assert(near(ringGain(.4f, mix), .34f));
    mix[audio::Master] = 50;
    assert(near(ringGain(.4f, mix), .17f));
    assert(ringGain(.4f, audio::defaults, defaultRingCap, false) == 0.f);
    assert(eligibleSoundName("random.explode") && eligibleSoundName("mob.zombie.attack") &&
           eligibleSoundName("bedrock_throw.blast") && eligibleSoundName("tacz_3d/tacz/ak47/ak47_shoot#1"));
    assert(!eligibleSoundName("") && !eligibleSoundName("unknown.sound") && !eligibleSoundName("step.grass") &&
           !eligibleSoundName("music.game") && !eligibleSoundName("record.cat") && !eligibleSoundName("ui.click") &&
           !eligibleSoundName("random.click") && !eligibleSoundName("voice.chat") && !eligibleSoundName("tts.speak") &&
           !eligibleSoundName("tacz_3d/tacz/ak47/ak47_reload#1") &&
           !eligibleSoundName("tacz_3d/tacz/ui/click_shoot#1") &&
           !eligibleSoundName("bedrock_throw.ring") && !eligibleSoundName("bedrock_throw.ui.click"));

    auto white = frame(.5f, false);
    assert(near(white.fillAlpha, .5f) && near(white.vignetteAlpha, .275f) && !white.dark);
    auto dark = frame(.5f, true);
    assert(near(dark.fillAlpha, .47f) && near(dark.vignetteAlpha, .21f) && dark.dark);
    assert(frame(-1.f, false).fillAlpha == 0.f);
    assert(frame(std::numeric_limits<float>::quiet_NaN(), true).fillAlpha == 0.f);

    auto calm = shakePulse(.5f, false);
    assert(calm && near(calm.amplitude, .11f) && calm.durationMs == 450);
    auto strongest = shakePulse(1.f, false);
    assert(strongest && near(strongest.amplitude, .22f) && strongest.durationMs == 650);
    assert(!shakePulse(1.f, true) && !shakePulse(0.f, false) && !shakePulse(-1.f, false));

    auto activeShake = shakeFrame(.8f, false, 1000000);
    auto nextShake = shakeFrame(.8f, false, 1050000);
    auto weakerShake = shakeFrame(.2f, false, 1000000);
    assert(activeShake && near(activeShake.strength, .8f));
    assert(std::abs(activeShake.jitterX) <= .8f + .0001f && std::abs(activeShake.jitterY) <= .8f + .0001f);
    assert(nextShake && std::max(std::abs(activeShake.jitterX - nextShake.jitterX),
                                 std::abs(activeShake.jitterY - nextShake.jitterY)) > .01f);
    assert(weakerShake && weakerShake.strength < activeShake.strength &&
           std::abs(weakerShake.jitterX) <= .2f + .0001f && std::abs(weakerShake.jitterY) <= .2f + .0001f);
    auto mutedShake = shakeFrame(.8f, true, 1000000);
    assert(!mutedShake && mutedShake.strength == 0.f && mutedShake.jitterX == 0.f && mutedShake.jitterY == 0.f);
    assert(!shakeFrame(0.f, false, 1000000) && !shakeFrame(-1.f, false, 1000000) &&
           !shakeFrame(std::numeric_limits<float>::quiet_NaN(), false, 1000000));
    assert(shakeFrame(1.f, false, std::numeric_limits<std::uint64_t>::max()));
    assert(maxShakeEdgeFraction > .02f && maxShakeEdgeFraction < .12f);

    bt::flash::Received concussed;
    bt::flash::Incoming concussPulse;
    concussPulse.session = 3;
    concussPulse.revision = 1;
    concussPulse.dimension = 0;
    concussPulse.channels[bt::flash::Concuss] = {.8f, 20, 80};
    assert(bt::flash::accept(concussed, concussPulse, 1000));
    auto concussAt = [&](std::uint64_t at) {
        return bt::flash::sample(concussed.state, at).channels[bt::flash::Concuss].intensity;
    };
    auto peak = shakeFrame(concussAt(1020), false, 1020000);
    auto tail = shakeFrame(concussAt(1070), false, 1070000);
    auto ended = shakeFrame(concussAt(1100), false, 1100000);
    assert(peak && tail && tail.strength > 0.f && peak.strength > tail.strength);
    assert(!ended && !shakeFrame(tail.strength, true, 1070000));

    assert(newEpisode(0.f, 0, .12f, 400));
    assert(!newEpisode(.5f, 300, .5f, 300));
    assert(!newEpisode(.6f, 300, .5f, 500));
    assert(newEpisode(.5f, 300, .53f, 100));
    assert(newEpisode(.5f, 300, .5f, 401));
    assert(!newEpisode(.5f, 300, 0.f, 0));

    using namespace bt::flash;
    Received received;
    Incoming first;
    first.session = 5;
    first.revision = 1;
    first.dimension = 0;
    first.tinnitusGain = .38f;
    first.channels[Visual] = {.7f, 100, 200};
    first.channels[Hearing] = {.6f, 50, 150};
    first.channels[Concuss] = {.4f, 20, 80};
    assert(accept(received, first, 1000));
    auto atArrival = sample(received.state, 1000);
    assert(near(atArrival.channels[Hearing].intensity, .6f));
    assert(remainingMs(atArrival.channels[Hearing]) == 200);
    assert(newEpisode(0.f, 0, atArrival.channels[Hearing].intensity, remainingMs(atArrival.channels[Hearing])));
    auto midRecover = sample(received.state, 1100);
    assert(midRecover.channels[Hearing].intensity > 0.f && midRecover.channels[Hearing].intensity < .6f);
    assert(sample(received.state, 1200).channels[Hearing].intensity == 0.f);
    assert(remainingMs(sample(received.state, 1200).channels[Hearing]) == 0);

    Incoming duplicate = first;
    assert(!accept(received, duplicate, 1050));
    Incoming clear;
    clear.session = 5;
    clear.revision = 2;
    clear.dimension = 0;
    clear.clear = true;
    assert(accept(received, clear, 1210));
    assert(sample(received.state, 1210).channels[Visual].intensity == 0.f);

    Incoming reconnect;
    reconnect.session = 6;
    reconnect.revision = 1;
    reconnect.dimension = 1;
    reconnect.channels[Visual] = {.12f, 100, 100};
    assert(accept(received, reconnect, 1300));
    assert(near(sample(received.state, 1300).channels[Visual].intensity, .12f));
    assert(received.dimension == 1);

    std::puts("PASS: flash event audio scaling, UI frame, shake frame fade/gate, episode merge and received lifecycle");
    return 0;
}
