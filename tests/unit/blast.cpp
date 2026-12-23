// SPDX-License-Identifier: GPL-3.0-only
#include "../../src-client/core/BlastView.h"
#include "state/FirePrefs.h"
#include <cassert>
#include <cstdio>
#include <type_traits>
#include <vector>

int main() {
    using namespace bt;
    using namespace bt::blastview;
    static_assert(coreLife == .08f);
    static_assert(fireballLife == .25f);
    static_assert(waveLife == .35f);
    static_assert(debrisLife == .8f && dustLife == .8f);
    static_assert(smokeLife >= 2.f && smokeLife <= 3.f);
    static_assert(foamLife >= 2.f && foamLife <= 3.f);
    static_assert(emberLife > 0.f && emberLife <= .6f);
    static_assert(lightLevel == 15 && lightTicks > 0 && lightTicks <= 10);
    static_assert(radius == 64.f && maxAge >= 48 && particleBudget > 0);
    static_assert(maxActive > 0 && maxPending >= maxActive);
    static_assert(
        std::is_same_v<decltype(&tick), void (*)(Level&, uint32_t, unsigned, std::vector<bt::fireview::Lamp>&)>);
    static_assert(std::is_same_v<decltype(&clear), void (*)()>);

    unsigned full = visual::defaults;
    assert(visual::quality(full) == 2 && visual::brightness(full) == 15);
    assert(effectiveQuality(full, 1.f) == 2);
    assert(effectiveQuality(full, 16.f * 16.f) == 2);
    assert(effectiveQuality(full, 16.f * 16.f + .01f) == 1);
    assert(effectiveQuality(full, 32.f * 32.f) == 1);
    assert(effectiveQuality(full, 32.f * 32.f + .01f) == 0);

    unsigned noLod = full & ~visual::lod;
    assert(effectiveQuality(noLod, 64.f * 64.f) == 2);
    unsigned low = full & ~(3u << 21);
    assert(effectiveQuality(low, 1.f) == 0);
    unsigned raw3 = (full & ~(3u << 21)) | (3u << 21);
    assert(visual::quality(raw3) == 3 && effectiveQuality(raw3, 1.f) == 2);
    unsigned switches = full & ~(visual::light | visual::sparks | visual::smoke | visual::lod);
    assert(effectiveQuality(switches, 60.f * 60.f) == 2);

    std::puts("PASS: blast timeline, light, switches, quality cap and distance LOD");
}
