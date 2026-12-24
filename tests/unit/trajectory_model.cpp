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

    assert(!shouldEnumerateEntities(false) && shouldEnumerateEntities(true));
    assert(scanDue(0, 0, 2) && scanDue(2, 0, 2));
    assert(!scanDue(3, 2, 2) && scanDue(4, 2, 2) && scanDue(1, 2, 2));
    auto window = planScan(0, 5000, 2048);
    assert(window.start == 0 && window.count == 2048 && window.next == 2048);
    window = planScan(window.next, 5000, 2048);
    assert(window.start == 2048 && window.count == 2048 && window.next == 4096);
    window = planScan(window.next, 5000, 2048);
    assert(window.start == 4096 && window.count == 904 && window.next == 0);
    assert(planScan(0, 0, 2048).count == 0);

    SegmentTracker tracker;
    auto first = tracker.observe(7, 0, {0, 0, 0}, {2, 0, 0}, 10);
    assert(first && first->source == 7 && first->index == 1 && first->dimension == 0);
    assert(!tracker.observe(7, 0, {0, 0, 0}, {2, 0, 0}, 10));
    auto second = tracker.observe(7, 0, {2, 0, 0}, {3, 0, 0}, 11);
    assert(second && second->index == 2);
    assert(!tracker.scan(7, 0, {3, 0, 0}, 12));

    // First poll is baseline-only and must not run backwards from posDelta.
    assert(!tracker.scan(8, 0, {0, 0, 10}, 12));
    auto polled = tracker.scan(8, 0, {0, 0, 12}, 13);
    assert(polled && polled->index == 1);
    assert(std::abs(polled->from.z - 10.f) < 1e-5f && std::abs(polled->to.z - 12.f) < 1e-5f);

    // Same source/dimension/tick overlaps are merged: a move, scan and
    // collision can describe the same sweep with slightly different endpoints.
    tracker.clear();
    auto longMove = tracker.observe(21, 0, {0, 0, 0}, {2, 0, 0}, 20);
    assert(longMove && longMove->index == 1);
    assert(!tracker.observe(21, 0, {1.5f, 0, 0}, {2, 0, 0}, 20));
    assert(!tracker.observe(21, 0, {2, 0, 0}, {0, 0, 0}, 20));
    auto extended = tracker.observe(21, 0, {1.5f, 0, 0}, {2.5f, 0, 0}, 20);
    assert(extended && extended->index == 2);
    assert(std::abs(extended->from.x - 2.f) < 1e-5f && std::abs(extended->to.x - 2.5f) < 1e-5f);

    tracker.clear();
    auto shortFirst = tracker.observe(22, 0, {1.5f, 0, 0}, {2, 0, 0}, 30);
    assert(shortFirst && shortFirst->index == 1);
    auto wrappedLong = tracker.observe(22, 0, {0, 0, 0}, {2, 0, 0}, 30);
    assert(wrappedLong && wrappedLong->index == 2);
    assert(std::abs(wrappedLong->from.x - 0.f) < 1e-5f && std::abs(wrappedLong->to.x - 1.5f) < 1e-5f);

    tracker.clear();
    [[maybe_unused]] auto hookFirst = tracker.observe(23, 0, {0, 0, 0}, {2, 0, 0}, 40);
    assert(!tracker.scan(23, 0, {2, 0, 0}, 40));
    auto scanExtend = tracker.scan(23, 0, {3, 0, 0}, 40);
    assert(scanExtend && scanExtend->index == 2);
    assert(std::abs(scanExtend->from.x - 2.f) < 1e-5f && std::abs(scanExtend->to.x - 3.f) < 1e-5f);

    tracker.clear();
    [[maybe_unused]] auto beforeBounce = tracker.observe(24, 0, {0, 0, 0}, {2, 0, 0}, 50);
    auto afterBounce = tracker.observe(24, 0, {2, 0, 0}, {3, 0, 0}, 50);
    assert(afterBounce && afterBounce->index == 2);

    tracker.clear();
    // A same-tick projectile hit contributes the exact collision sweep start/end.
    auto collision = tracker.observe(9, 0, {20, 0, 0}, {23, 0, 0}, 20);
    assert(collision && collision->index == 1);
    assert(std::abs(collision->from.x - 20.f) < 1e-5f && std::abs(collision->to.x - 23.f) < 1e-5f);
    assert(!tracker.finish(9, 0, {23, 0, 0}, 20));

    // Removing an unseen actor must not synthesize a segment from delta.
    assert(!tracker.finish(10, 0, {12, 0, 0}, 20));
    assert(tracker.size() == 0);

    // A tracked removal uses the real previous position only.
    [[maybe_unused]] auto tracked = tracker.observe(11, 0, {0, 0, 0}, {1, 0, 0}, 30);
    auto finalSegment = tracker.finish(11, 0, {2, 0, 0}, 31);
    assert(finalSegment && finalSegment->index == 2 && std::abs(finalSegment->from.x - 1.f) < 1e-5f);

    // Dimension change discards the old baseline and resets segment numbering.
    tracker.clear();
    assert(!tracker.scan(12, 0, {0, 0, 0}, 40));
    assert(!tracker.scan(12, 1, {0, 0, 0}, 41));
    auto changedDim = tracker.scan(12, 1, {1, 0, 0}, 42);
    assert(changedDim && changedDim->index == 1 && changedDim->dimension == 1);

    // Long teleports and invalid/non-finite samples never carve.
    assert(!tracker.observe(13, 0, {0, 0, 0}, {65, 0, 0}, 50));
    assert(!tracker.observe(13, 0, {0, 0, 0}, {0, 0, 0}, 50));
    assert(!tracker.observe(13, 0, {std::numeric_limits<float>::quiet_NaN(), 0, 0}, {1, 0, 0}, 50));
    assert(!tracker.observe(0, 0, {0, 0, 0}, {1, 0, 0}, 50));

    tracker.observe(14, 0, {0, 0, 0}, {1, 0, 0}, 60);
    tracker.prune(200);
    assert(tracker.size() == 0);

    for (std::uint64_t i = 1; i <= SegmentTracker::maxSources + 20; ++i)
        tracker.observe(i, 0, {0, 0, 0}, {1, 0, 0}, 300);
    assert(tracker.size() <= SegmentTracker::maxSources);

    tracker.clear();
    assert(tracker.size() == 0);
    auto afterDisable = tracker.observe(1, 0, {0, 0, 0}, {1, 0, 0}, 301);
    assert(afterDisable && afterDisable->index == 1);

    std::puts("PASS: trajectory classification, credible first segment, collision sweep, dedup, teleport guard "
              "and reset");
    return 0;
}
