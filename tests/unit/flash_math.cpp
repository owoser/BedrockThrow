// SPDX-License-Identifier: GPL-3.0-only
#include "state/Flash.h"
#include <cassert>
#include <cmath>
#include <cstdio>
#include <limits>

static bool near(float a, float b, float eps = 0.001f) { return std::abs(a - b) <= eps; }

int main() {
    using namespace bt::flash;
    Config cfg;
    assert(cfg.fullRadius == 4.f && cfg.maxRadius == 16.f && cfg.concussRadius == 6.5f);
    assert(near(cfg.backScale, .12f) && near(cfg.smokeFlashScale, .35f));
    assert(near(cfg.glassVisual, .85f) && near(cfg.glassHearing, .95f) && near(cfg.glassConcuss, .9f));

    auto front = evaluate(cfg, 3.f, 1.f, {}, 0.f);
    assert(near(front.strength[Visual], 1.f) && near(front.strength[Hearing], 1.f));
    assert(near(front.strength[Concuss], 1.f - 3.f / 6.5f));

    auto back = evaluate(cfg, 3.f, -1.f, {}, 0.f);
    assert(near(back.strength[Visual], .12f) && near(back.strength[Hearing], 1.f));
    assert(near(back.strength[Concuss], front.strength[Concuss]));

    auto side = evaluate(cfg, 10.f, .5f, {}, 0.f);
    float expectedSide = std::pow(.5f, 1.4f) * (.12f + .88f * (.7f / .9f));
    assert(near(side.strength[Visual], expectedSide));
    assert(near(side.strength[Visual], .3048f, .002f));
    assert(near(side.strength[Hearing], std::pow(.5f, .85f)));
    assert(side.strength[Concuss] == 0.f);

    auto walled = evaluate(cfg, 3.f, 1.f, Occlusion{0.f, 0.f, 0.f}, 0.f);
    assert(walled.strength[Visual] == 0.f && walled.strength[Hearing] == 0.f && walled.strength[Concuss] == 0.f);

    auto smoked = evaluate(cfg, 3.f, 1.f, {}, .5f);
    assert(near(smoked.strength[Visual], 1.f + (.35f - 1.f) * .5f));
    assert(near(smoked.strength[Hearing], 1.f) && near(smoked.strength[Concuss], front.strength[Concuss]));
    auto dense = evaluate(cfg, 3.f, 1.f, {}, 4.f);
    assert(near(dense.strength[Visual], .35f) && near(dense.strength[Hearing], 1.f));

    auto glass = evaluate(cfg, 3.f, 1.f, Occlusion{cfg.glassVisual, cfg.glassHearing, cfg.glassConcuss}, 0.f);
    assert(near(glass.strength[Visual], .85f) && near(glass.strength[Hearing], .95f) &&
           near(glass.strength[Concuss], front.strength[Concuss] * .9f));

    for (float c = -.2f; c <= -.199f; c += .0005f) {
        assert(near(angleFactor(cfg, c), .12f, .002f));
    }
    for (float c = .699f; c <= .701f; c += .0005f) {
        assert(angleFactor(cfg, c) > .997f && angleFactor(cfg, c) <= 1.f);
    }
    for (float c = -.19f; c < .69f; c += .05f) {
        float a = angleFactor(cfg, c), b = angleFactor(cfg, c + .01f);
        assert(b >= a && b - a < .03f);
    }

    Config flat;
    flat.distance = false;
    auto noFalloff = evaluate(flat, 15.f, 1.f, {}, 0.f);
    assert(near(noFalloff.strength[Visual], 1.f) && near(noFalloff.strength[Hearing], 1.f));
    assert(evaluate(flat, 16.1f, 1.f, {}, 0.f).strength[Visual] == 0.f);

    Config separate = cfg;
    separate.visualRadius = 8.f;
    separate.hearingRadius = 12.f;
    auto radii = evaluate(separate, 10.f, 1.f, {}, 0.f);
    assert(radii.strength[Visual] == 0.f && radii.strength[Hearing] > 0.f);
    assert(near(radii.strength[Hearing], std::pow(1.f - 6.f / 8.f, .85f)));

    auto invalid = evaluate(cfg, std::numeric_limits<float>::quiet_NaN(), 1.f, {}, 0.f);
    assert(invalid.strength[Visual] == 0.f && invalid.strength[Hearing] == 0.f &&
           invalid.strength[Concuss] == 0.f);

    // Real world-space directions: forward is the target eye's view vector
    // toward the explosion, not the vector from explosion to eye.
    auto pointFront = evaluate(cfg, Point{0, 0, 0}, Point{3, 0, 0}, Point{-1, 0, 0}, {}, 0.f);
    assert(near(pointFront.strength[Visual], 1.f));
    auto pointBack = evaluate(cfg, Point{0, 0, 0}, Point{3, 0, 0}, Point{1, 0, 0}, {}, 0.f);
    assert(near(pointBack.strength[Visual], .12f));
    float sideExpected = .12f + .88f * (.2f / .9f);
    auto pointRight = evaluate(cfg, Point{0, 0, 0}, Point{3, 0, 0}, Point{0, 0, 1}, {}, 0.f);
    auto pointLeft = evaluate(cfg, Point{0, 0, 0}, Point{3, 0, 0}, Point{0, 0, -1}, {}, 0.f);
    assert(near(pointRight.strength[Visual], sideExpected));
    assert(near(pointLeft.strength[Visual], sideExpected));
    // North/south axis symmetry catches a flipped sign on any other axis.
    auto northFront = evaluate(cfg, Point{0, 0, 0}, Point{0, 0, 3}, Point{0, 0, -1}, {}, 0.f);
    auto northBack = evaluate(cfg, Point{0, 0, 0}, Point{0, 0, 3}, Point{0, 0, 1}, {}, 0.f);
    assert(near(northFront.strength[Visual], 1.f) && near(northBack.strength[Visual], .12f));

    std::puts("PASS: flash distance, facing continuity, smoke, glass, independent channels and invalid input");
    return 0;
}
