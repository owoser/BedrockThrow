// SPDX-License-Identifier: GPL-3.0-only
#include "TrajectoryModel.h"
#include <cassert>
#include <cmath>
#include <cstdio>
#include <limits>

int main() {
    using namespace bt::trajectory;
    assert(classifyTaczVersion("1.2.0-beta.3") == TaczCompatibility::Beta3);
    assert(classifyTaczVersion("v1.2.0-beta.3") == TaczCompatibility::Beta3);
    assert(classifyTaczVersion("1.2.0-beta.4") == TaczCompatibility::UnsupportedVersion);
    assert(classifyTaczVersion("1.2.0") == TaczCompatibility::UnsupportedVersion);
    assert(classifyTaczVersion("") == TaczCompatibility::Absent);

    assert(classifyProjectile("minecraft:arrow", false) == ProjectileKind::Arrow);
    assert(classifyProjectile("minecraft:tipped_arrow", true) == ProjectileKind::Arrow);
    assert(classifyProjectile("minecraft:snowball", false) == ProjectileKind::VanillaProjectile);
    assert(classifyProjectile("tacz:bullet", false) == ProjectileKind::None);
    assert(classifyProjectile("tacz:bullet", true) == ProjectileKind::TaczBullet);
    assert(classifyProjectile("minecraft:cow", true) == ProjectileKind::None);

    SegmentTracker tracker;
    auto first = tracker.observe(7, 0, {0, 0, 0}, {2, 0, 0}, 10);
    assert(first && first->source == 7 && first->index == 1 && first->dimension == 0);
    assert(!tracker.observe(7, 0, {0, 0, 0}, {2, 0, 0}, 10));
    auto second = tracker.observe(7, 0, {2, 0, 0}, {3, 0, 0}, 11);
    assert(second && second->index == 2);
    auto same = tracker.scan(7, 0, {3, 0, 0}, {0, 0, 0}, 12);
    assert(!same);

    auto scanned = tracker.scan(8, 0, {5, 0, 0}, {1.5f, 0, 0}, 12);
    assert(scanned && scanned->index == 1);
    assert(std::abs(scanned->from.x - 3.5f) < 1e-5f && std::abs(scanned->to.x - 5.f) < 1e-5f);

    assert(!tracker.observe(9, 0, {0, 0, 0}, {0, 0, 0}, 12));
    assert(!tracker.observe(9, 0, {0, 0, 0}, {200, 0, 0}, 12));
    assert(!tracker.observe(9, 0, {std::numeric_limits<float>::quiet_NaN(), 0, 0}, {1, 0, 0}, 12));
    assert(!tracker.observe(0, 0, {0, 0, 0}, {1, 0, 0}, 12));

    auto sameTick = tracker.finish(10, 0, {12, 0, 0}, {2, 0, 0}, 20);
    assert(sameTick && sameTick->index == 1 && std::abs(sameTick->from.x - 10.f) < 1e-5f);
    assert(tracker.finish(10, 0, {12, 0, 0}, {0, 0, 0}, 20) == std::nullopt);

    tracker.observe(11, 0, {0, 0, 0}, {1, 0, 0}, 30);
    auto finalSegment = tracker.finish(11, 0, {2, 0, 0}, {0, 0, 0}, 31);
    assert(finalSegment && finalSegment->index == 2 && std::abs(finalSegment->from.x - 1.f) < 1e-5f);

    tracker.observe(12, 0, {0, 0, 0}, {1, 0, 0}, 40);
    auto changedDim = tracker.observe(12, 1, {0, 0, 0}, {1, 0, 0}, 41);
    assert(changedDim && changedDim->index == 1 && changedDim->dimension == 1);

    tracker.prune(200);
    assert(tracker.size() == 0);

    for (std::uint64_t i = 1; i <= SegmentTracker::maxSources + 20; ++i)
        tracker.observe(i, 0, {0, 0, 0}, {1, 0, 0}, 300);
    assert(tracker.size() <= SegmentTracker::maxSources);
    tracker.clear();
    assert(tracker.size() == 0);

    std::puts("PASS: trajectory version/type classification, segment identity, sweep fallback, dedup, bounds and "
              "lifecycle");
    return 0;
}
