// SPDX-License-Identifier: GPL-3.0-only
#include "state/Action.h"
#include "state/RingSwing.h"
#include <cassert>
#include <cmath>
#include <cstdio>
int main() {
    using namespace bt;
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
