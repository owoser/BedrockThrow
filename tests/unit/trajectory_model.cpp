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
    assert(first.size() == 1 && first[0].source == 7 && first[0].index == 1 && first[0].dimension == 0);
    assert(tracker.observe(7, 0, {0, 0, 0}, {2, 0, 0}, 10).empty());
    auto second = tracker.observe(7, 0, {2, 0, 0}, {3, 0, 0}, 11);
    assert(second.size() == 1 && second[0].index == 2);
    assert(tracker.scan(7, 0, {3, 0, 0}, 12).empty());

    // First poll is baseline-only and must not run backwards from posDelta.
    assert(tracker.scan(8, 0, {0, 0, 10}, 12).empty());
    auto polled = tracker.scan(8, 0, {0, 0, 12}, 13);
    assert(polled.size() == 1 && polled[0].index == 1);
    assert(std::abs(polled[0].from.z - 10.f) < 1e-5f && std::abs(polled[0].to.z - 12.f) < 1e-5f);

    // Same source/dimension/tick overlaps are merged: a move, scan and
    // collision can describe the same sweep with slightly different endpoints.
    tracker.clear();
    auto longMove = tracker.observe(21, 0, {0, 0, 0}, {2, 0, 0}, 20);
    assert(longMove.size() == 1 && longMove[0].index == 1);
    assert(tracker.observe(21, 0, {1.5f, 0, 0}, {2, 0, 0}, 20).empty());
    assert(tracker.observe(21, 0, {2, 0, 0}, {0, 0, 0}, 20).empty());
    auto extended = tracker.observe(21, 0, {1.5f, 0, 0}, {2.5f, 0, 0}, 20);
    assert(extended.size() == 1 && extended[0].index == 2);
    assert(std::abs(extended[0].from.x - 2.f) < 1e-5f && std::abs(extended[0].to.x - 2.5f) < 1e-5f);

    tracker.clear();
    auto shortFirst = tracker.observe(22, 0, {1.5f, 0, 0}, {2, 0, 0}, 30);
    assert(shortFirst.size() == 1 && shortFirst[0].index == 1);
    auto wrappedLong = tracker.observe(22, 0, {0, 0, 0}, {2, 0, 0}, 30);
    assert(wrappedLong.size() == 1 && wrappedLong[0].index == 2);
    assert(std::abs(wrappedLong[0].from.x - 0.f) < 1e-5f && std::abs(wrappedLong[0].to.x - 1.5f) < 1e-5f);

    tracker.clear();
    auto hookFirst = tracker.observe(23, 0, {0, 0, 0}, {2, 0, 0}, 40);
    assert(hookFirst.size() == 1);
    assert(tracker.scan(23, 0, {2, 0, 0}, 40).empty());
    auto scanExtend = tracker.scan(23, 0, {3, 0, 0}, 40);
    assert(scanExtend.size() == 1 && scanExtend[0].index == 2);
    assert(std::abs(scanExtend[0].from.x - 2.f) < 1e-5f && std::abs(scanExtend[0].to.x - 3.f) < 1e-5f);

    tracker.clear();
    auto beforeBounce = tracker.observe(24, 0, {0, 0, 0}, {2, 0, 0}, 50);
    auto afterBounce = tracker.observe(24, 0, {2, 0, 0}, {3, 0, 0}, 50);
    assert(beforeBounce.size() == 1 && afterBounce.size() == 1 && afterBounce[0].index == 2);

    // A same-tick projectile hit contributes the exact collision sweep start/end.
    tracker.clear();
    auto collision = tracker.observe(9, 0, {20, 0, 0}, {23, 0, 0}, 20);
    assert(collision.size() == 1 && collision[0].index == 1);
    assert(std::abs(collision[0].from.x - 20.f) < 1e-5f && std::abs(collision[0].to.x - 23.f) < 1e-5f);
    assert(tracker.finish(9, 0, {23, 0, 0}, 20).empty());

    // Removing an unseen actor must not synthesize a segment from delta.
    assert(tracker.finish(10, 0, {12, 0, 0}, 20).empty());
    assert(tracker.size() == 0);

    // A tracked removal uses the real previous position only.
    auto tracked = tracker.observe(11, 0, {0, 0, 0}, {1, 0, 0}, 30);
    assert(tracked.size() == 1);
    auto finalSegment = tracker.finish(11, 0, {2, 0, 0}, 31);
    assert(finalSegment.size() == 1 && finalSegment[0].index == 2 && std::abs(finalSegment[0].from.x - 1.f) < 1e-5f);

    // R-01: finite long jumps rebaseline instead of poisoning the track forever.
    tracker.clear();
    assert(tracker.scan(31, 0, {0, 0, 0}, 1).empty());
    assert(tracker.scan(31, 0, {100, 0, 0}, 2).empty());
    auto afterJump = tracker.scan(31, 0, {101, 0, 0}, 3);
    assert(afterJump.size() == 1 && afterJump[0].index == 1);
    assert(afterJump[0].from.x == 100.f && afterJump[0].to.x == 101.f);

    assert(tracker.scan(32, 0, {0, 0, 0}, 10).empty());
    assert(tracker.scan(32, 0, {-100, 0, 0}, 11).empty());
    auto reverseAfterJump = tracker.scan(32, 0, {-101, 0, 0}, 12);
    assert(reverseAfterJump.size() == 1 && reverseAfterJump[0].from.x == -100.f &&
           reverseAfterJump[0].to.x == -101.f);

    auto hookSegment = tracker.observe(33, 0, {0, 0, 0}, {2, 0, 0}, 20);
    assert(hookSegment.size() == 1 && hookSegment[0].index == 1);
    assert(tracker.observe(33, 0, {2, 0, 0}, {100, 0, 0}, 21).empty());
    auto hookAfterJump = tracker.observe(33, 0, {100, 0, 0}, {101, 0, 0}, 22);
    assert(hookAfterJump.size() == 1 && hookAfterJump[0].index == 2);
    assert(hookAfterJump[0].from.x == 100.f && hookAfterJump[0].to.x == 101.f);

    assert(tracker.scan(34, 0, {0, 0, 0}, 30).empty());
    auto hookThenScan = tracker.observe(34, 0, {0, 0, 0}, {1, 0, 0}, 31);
    assert(hookThenScan.size() == 1 && hookThenScan[0].index == 1);
    auto scanAfterHook = tracker.scan(34, 0, {2, 0, 0}, 32);
    assert(scanAfterHook.size() == 1 && scanAfterHook[0].index == 2 && scanAfterHook[0].from.x == 1.f &&
           scanAfterHook[0].to.x == 2.f);

    // R-03: all gaps of a same-tick cover are emitted with unique segment IDs.
    tracker.clear();
    auto seedA = tracker.observe(41, 0, {2, 0, 0}, {3, 0, 0}, 20);
    auto seedB = tracker.observe(41, 0, {6, 0, 0}, {7, 0, 0}, 20);
    assert(seedA.size() == 1 && seedB.size() == 1 && seedB[0].index == 2);
    auto gaps = tracker.observe(41, 0, {0, 0, 0}, {10, 0, 0}, 20);
    assert(gaps.size() == 3);
    assert(gaps[0].index == 3 && gaps[0].from.x == 0.f && gaps[0].to.x == 2.f);
    assert(gaps[1].index == 4 && gaps[1].from.x == 3.f && gaps[1].to.x == 6.f);
    assert(gaps[2].index == 5 && gaps[2].from.x == 7.f && gaps[2].to.x == 10.f);
    assert(tracker.observe(41, 0, {0, 0, 0}, {10, 0, 0}, 20).empty());

    // Reverse multi-gap coverage and R-07: history over 16 same-tick segments.
    tracker.clear();
    auto revA = tracker.observe(42, 0, {4, 0, 0}, {5, 0, 0}, 30);
    auto revB = tracker.observe(42, 0, {8, 0, 0}, {9, 0, 0}, 30);
    auto reverseGaps = tracker.observe(42, 0, {10, 0, 0}, {0, 0, 0}, 30);
    assert(revA.size() == 1 && revB.size() == 1 && reverseGaps.size() == 3);
    assert(reverseGaps[0].from.x == 10.f && reverseGaps[0].to.x == 9.f);
    assert(reverseGaps[1].from.x == 8.f && reverseGaps[1].to.x == 5.f);
    assert(reverseGaps[2].from.x == 4.f && reverseGaps[2].to.x == 0.f);
    assert(tracker.observe(42, 0, {10, 0, 0}, {0, 0, 0}, 30).empty());

    tracker.clear();
    for (int i = 0; i < 16; ++i) {
        auto piece = tracker.observe(43, 0, {float(i), 0, 0}, {float(i + 1), 0, 0}, 40);
        assert(piece.size() == 1 && piece[0].index == std::uint64_t(i + 1));
    }
    auto seventeenth = tracker.observe(43, 0, {16, 0, 0}, {17, 0, 0}, 40);
    assert(seventeenth.size() == 1 && seventeenth[0].index == 17);
    assert(tracker.observe(43, 0, {0, 0, 0}, {1, 0, 0}, 40).empty());

    // Dimension change discards the old baseline and resets segment numbering.
    tracker.clear();
    assert(tracker.scan(12, 0, {0, 0, 0}, 40).empty());
    assert(tracker.scan(12, 1, {0, 0, 0}, 41).empty());
    auto changedDim = tracker.scan(12, 1, {1, 0, 0}, 42);
    assert(changedDim.size() == 1 && changedDim[0].index == 1 && changedDim[0].dimension == 1);

    // Long teleports and invalid/non-finite samples never carve.
    assert(tracker.observe(13, 0, {0, 0, 0}, {65, 0, 0}, 50).empty());
    assert(tracker.observe(13, 0, {0, 0, 0}, {0, 0, 0}, 50).empty());
    assert(tracker.observe(13, 0, {std::numeric_limits<float>::quiet_NaN(), 0, 0}, {1, 0, 0}, 50).empty());
    assert(tracker.observe(0, 0, {0, 0, 0}, {1, 0, 0}, 50).empty());

    tracker.observe(14, 0, {0, 0, 0}, {1, 0, 0}, 60);
    tracker.prune(200);
    assert(tracker.size() == 0);

    // TR-2: finish must not synthesize a segment from an expired last point.
    tracker.clear();
    assert(tracker.observe(15, 0, {0, 0, 0}, {1, 0, 0}, 0).size() == 1);
    auto staleFinish = tracker.finish(15, 0, {2, 0, 0}, SegmentTracker::maxAge + 1);
    assert(staleFinish.empty() && tracker.size() == 0);
    tracker.clear();
    assert(tracker.observe(16, 0, {0, 0, 0}, {1, 0, 0}, 0).size() == 1);
    auto boundaryFinish = tracker.finish(16, 0, {2, 0, 0}, SegmentTracker::maxAge);
    assert(boundaryFinish.size() == 1 && boundaryFinish[0].from.x == 1.f && boundaryFinish[0].to.x == 2.f);
    tracker.clear();
    assert(tracker.observe(17, 0, {0, 0, 0}, {1, 0, 0}, 10).size() == 1);
    assert(tracker.finish(17, 0, {2, 0, 0}, 9).empty() && tracker.size() == 0);

    for (std::uint64_t i = 1; i <= SegmentTracker::maxSources + 20; ++i)
        tracker.observe(i, 0, {0, 0, 0}, {1, 0, 0}, 300);
    assert(tracker.size() <= SegmentTracker::maxSources);

    tracker.clear();
    assert(tracker.size() == 0);
    auto afterDisable = tracker.observe(1, 0, {0, 0, 0}, {1, 0, 0}, 301);
    assert(afterDisable.size() == 1 && afterDisable[0].index == 1);

    std::puts("PASS: trajectory classification, credible first segment, collision sweep, multi-gap dedup, "
              "rebaseline, teleport guard and reset");
    return 0;
}
