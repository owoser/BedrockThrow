// SPDX-License-Identifier: GPL-3.0-only
#include "SmokeConfig.h"
#include <cassert>
#include <cstdio>

using namespace bt;
using namespace bt::smoke;

int main() {
    Rules rules;
    rules[rule::smokeRadius] = 6.f;
    rules[rule::smokeLife] = 18.f;
    rules[rule::smokeVoxelSize] = .5f;
    rules[rule::smokeHeight] = 3.5f;
    rules[rule::smokeVoxels] = 4096.f;
    rules[rule::smokeActive] = 8.f;
    rules[rule::grow] = 2.f;
    rules[rule::fade] = 3.f;
    rules[rule::density] = 100.f;
    rules[rule::tint] = 0.f;
    rules[rule::aiCover] = 1.f;

    auto blue = policyFromRules(rules, 360);
    assert(blue.volume.radius == 6.f && blue.volume.height == 3.5f);
    assert(blue.volume.durationTicks == 360 && blue.volume.maxCells == 4096);
    assert(blue.tint == 0 && blue.cover && blue.density == 100.f);

    // Alt+B edits Rules after compilation; runtime policy must see every override.
    rules[rule::smokeRadius] = 8.f;
    rules[rule::smokeLife] = 22.f;
    rules[rule::smokeVoxelSize] = .25f;
    rules[rule::smokeHeight] = 4.5f;
    rules[rule::smokeVoxels] = 2048.f;
    rules[rule::smokeActive] = 12.f;
    rules[rule::grow] = 3.f;
    rules[rule::fade] = 4.f;
    rules[rule::density] = 55.f;
    rules[rule::tint] = 2.f;
    rules[rule::aiCover] = 0.f;
    auto overridden = policyFromRules(rules, 0);
    assert(overridden.volume.radius == 8.f && overridden.volume.height == 4.5f);
    assert(overridden.volume.cellSize == .25f && overridden.volume.maxCells == 2048);
    assert(overridden.volume.maxVolumes == 12 && overridden.volume.durationTicks == 440);
    assert(overridden.volume.spreadTicks == 60 && overridden.volume.fadeTicks == 80);
    assert(overridden.density == 55.f && overridden.tint == 2 && !overridden.cover);
    std::puts("PASS: blue smoke and Alt+B rule overrides are authoritative");
}
