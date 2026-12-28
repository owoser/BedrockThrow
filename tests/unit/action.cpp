// SPDX-License-Identifier: GPL-3.0-only
#include "state/Action.h"
#include "state/RingSwing.h"
#include "state/Presentation.h"
#include "state/Bottle.h"
#include <cassert>
#include <cmath>
#include <cstdio>
int main() {
    using namespace bt;
    assert(newerPose(1, 0) && newerPose(1, UINT32_MAX));
    assert(!newerPose(0, 1) && !newerPose(3, 3) && !newerPose(2, 3));
    assert(liveHand(249, 5) && !liveHand(250, 5) && !liveHand(0, 0));
    assert(liveHand(1499, 70) && !liveHand(1500, 70));
    assert(!showArmedHand(1000, 0, 0, true, false));
    assert(showArmedHand(1449, 1000, 0, false, false));
    assert(!showArmedHand(1450, 1000, 0, false, false));
    assert(showArmedHand(1990, 1000, 0, true, false));
    assert(!showArmedHand(1990, 1000, 1990, true, false));
    assert(!showArmedHand(1990, 1000, 0, true, true));
    ReleaseGuard recovery;
    assert(!recovery.busy(7, 0));
    recovery.start(7, 1000);
    assert(recovery.busy(7, 1000) && recovery.busy(7, 1519));
    assert(!recovery.busy(7, 1520) && !recovery.busy(8, 1001) && !recovery.busy(0, 1001));
    assert(inWorldInput(true, true, true, false, "hud_screen"));
    for (auto name :
         {"inventory_screen", "chest_screen", "chat_screen", "pause_screen", "modal_screen", "custom_ui", ""})
        assert(!inWorldInput(true, true, true, false, name));
    assert(!inWorldInput(false, true, true, false, "hud_screen"));
    assert(!inWorldInput(true, false, true, false, "hud_screen"));
    assert(!inWorldInput(true, true, false, false, "hud_screen"));
    assert(!inWorldInput(true, true, true, true, "hud_screen"));
    for (unsigned held : {0, 80, 490, 500, 650, 849, 1600}) {
        auto end = bottleReady(held);
        assert(end == (held < 500 ? 650 : 850));
        float prev = 0;
        for (unsigned age = 0; age < end; ++age) {
            float frame = bottlePose(age, held);
            assert(frame >= prev && frame - prev < .004f && frame < .65f);
            if (age <= held) assert(frame == bottlePose(age));
            prev = frame;
        }
        assert(bottlePose(end, held) == .65f && bottlePose(30000, held) == .65f);
    }
    Slosh liquid;
    liquid.step(0, 0, 0, 179, 0);
    liquid.step(0, 0, 0, -179, 0);
    assert(std::abs(liquid.side.value) < .2f);
    float wavePeak = 0;
    for (int i = 0; i < 100; ++i) {
        liquid.step(.23f, (i % 8 == 0) ? .4f : 0, .12f, -179, 0);
        assert(std::abs(liquid.side.value) <= 7 && std::abs(liquid.forward.value) <= 7);
        assert(liquid.side.sample(0) == liquid.side.prev && liquid.side.sample(1) == liquid.side.value);
        wavePeak = std::max(wavePeak, std::abs(liquid.side.value));
    }
    assert(wavePeak > 1);
    for (int i = 0; i < 80; ++i)
        liquid.step(0, 0, 0, -179, 0);
    assert(std::abs(liquid.side.value) < .001f && std::abs(liquid.forward.value) < .001f);
    std::puts("PASS: bottle quick/hold, liquid inertia, yaw wrap, bounds and settling");
    SwingSamples samples;
    samples.push(-4);
    samples.push(4);
    assert(samples.render(0, 0) == -4 && samples.render(.5f, 0) == 0 && samples.render(1, 0) == 4);
    assert(samples.render(.8f, .3f) == 0);
    for (int fps : {60, 120, 144, 240}) {
        float last = -1;
        for (int i = 0; i < fps * 65 / 100; ++i) {
            auto time = poseTime(1000 + i * 1000 / fps, 1000, 0, 0);
            assert(time > last && time < .65f);
            last = time;
        }
    }
    assert(poseTime(1660, 1000, 0, 0) == .65f);
    assert(poseTime(1700, 1000, 1700, 0) == .7f);
    assert(poseTime(2150, 1000, 1700, 0) == .95f);
    assert(poseTime(2150, 1000, 1700, 2150) == 1.f);
    assert(poseTime(2671, 1000, 1700, 2150) == 0);
    std::puts("PASS: gameplay focus and menu gating, 60/120/144/240 Hz pose sampling and ring interpolation");
    RingSwing ring;
    assert(ring.step(0, 0, 179, 0) == 0);
    assert(std::abs(ring.step(0, 0, -179, 0)) < 1.f);
    float peak = 0;
    for (int tick = 0; tick < 100; ++tick) {
        float value = ring.step(0, .21f, -179, 0);
        peak = std::max(peak, std::abs(value));
        assert(std::abs(value) <= 18);
    }
    assert(peak > 3);
    for (int tick = 0; tick < 60; ++tick)
        ring.step(0, 0, -179, 0);
    assert(std::abs(ring.angle) < .01f);
    assert(ring.step(.4f, 0, 80, .3f) == 0 && !ring.ready);
    assert(ring.step(0, 0, 0, 0) == 0);
    std::printf("PASS: ring walking peak %.2f deg, damping, yaw wrap and pin handoff\n", peak);
    for (unsigned ms : {0u, 100u, 179u, 180u, 181u, 200u, 680u, 1180u, 1500u}) {
        Action a{100, 2000};
        assert(a.release(2000 + ms, ms));
        assert(!a.release(7500, 5500));
        assert(!a.arm(114, 7500, 5500));
        assert(!a.canSpawn(112) && a.canSpawn(113));
        assert(a.lockedMs == ms);
        assert(std::abs(a.speed() - (0.62f + 0.63f * std::clamp((float(ms) - 180.f) / 1000.f, 0.f, 1.f))) <
               0.00001f);
    }
    Action a{0, 0};
    assert(!a.arm(12, 600, 600));
    assert(!a.arm(13, 650, 179));
    assert(a.arm(13, 650, 700));
    assert(!a.arm(40, 2000, 2000));
    assert(a.deadline == 83);
    assert(a.release(800, 50));
    assert(a.lockedMs == 650);
    assert(a.canSpawn(82) && a.expired(83) && !a.canSpawn(83));
    Action b{0, 100};
    assert(b.release(200, 65535) && b.lockedMs == 100);
    Action c{0, 100};
    assert(c.release(1300, 100) && c.lockedMs == 100);
    std::puts("PASS: charge boundaries, early release, duplicate actions, fuse priority and clock clamping");
}
