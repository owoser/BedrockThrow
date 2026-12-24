// SPDX-License-Identifier: GPL-3.0-only
#include "ClientLifecycle.h"
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <optional>

using bt::clientlifecycle::Greeting;
using bt::clientlifecycle::Phase;
using bt::clientlifecycle::State;

namespace {
using Lifecycle = State<std::uint64_t>;
constexpr std::uint64_t Local = 0;
constexpr std::uint64_t RemoteA = 100;
constexpr std::uint64_t RemoteB = 200;
} // namespace

int main() {
    Lifecycle lifecycle;
    assert(lifecycle.currentPhase() == Phase::Idle);
    assert(lifecycle.stage(1, RemoteA) == Greeting::Rejected);
    assert(lifecycle.stage(0, RemoteA) == Greeting::Rejected);

    // Early greeting: it is staged while joining and activated exactly once at
    // level join, with its original source retained for later packets.
    lifecycle.beginJoin(false);
    assert(lifecycle.currentPhase() == Phase::Joining);
    assert(lifecycle.stage(7, RemoteA) == Greeting::Staged);
    assert(lifecycle.stage(7, RemoteA) == Greeting::Duplicate);
    assert(lifecycle.stage(9, RemoteA) == Greeting::Staged);
    assert(lifecycle.pendingCount() == 1);
    assert(lifecycle.activeSessionValue() == 0);
    assert(lifecycle.accepts(9, RemoteA));
    assert(!lifecycle.accepts(9, RemoteB));
    auto early = lifecycle.joinLevel(std::optional<std::uint64_t>{RemoteA});
    assert(!early.implicitBegin && early.session == 9);
    assert(lifecycle.currentPhase() == Phase::InLevel);
    assert(lifecycle.activeSessionValue() == 9);
    assert(lifecycle.promote(RemoteA) == 0);
    assert(lifecycle.accepts(9, RemoteA));
    assert(!lifecycle.accepts(9, RemoteB));
    assert(lifecycle.stage(9, RemoteA) == Greeting::Duplicate);
    assert(lifecycle.stage(8, RemoteA) == Greeting::Rejected);

    // Late greeting: join completes first, the greeting arrives later, and
    // the next game tick promotes it using the same expected connection.
    lifecycle.leave();
    lifecycle.beginJoin(false);
    auto lateJoin = lifecycle.joinLevel(std::optional<std::uint64_t>{RemoteB});
    assert(!lateJoin.implicitBegin && lateJoin.session == 0);
    assert(lifecycle.stage(12, RemoteB) == Greeting::Staged);
    assert(lifecycle.needsPromotion());
    auto late = lifecycle.promote(std::optional<std::uint64_t>{RemoteB});
    assert(late == 12);
    assert(!lifecycle.needsPromotion());
    assert(lifecycle.promote(std::optional<std::uint64_t>{RemoteB}) == 0);

    // Cancel clears the active and pending state. A late greeting from the
    // cancelled attempt cannot leak into the next join generation.
    lifecycle.stage(13, RemoteA);
    lifecycle.leave();
    assert(lifecycle.currentPhase() == Phase::Idle);
    assert(lifecycle.activeSessionValue() == 0 && lifecycle.pendingCount() == 0);
    assert(lifecycle.stage(13, RemoteA) == Greeting::Rejected);
    lifecycle.beginJoin(false);
    assert(lifecycle.currentGeneration() != 0);
    auto afterCancel = lifecycle.joinLevel(std::optional<std::uint64_t>{RemoteA});
    assert(afterCancel.session == 0);

    // Reconnect with a late old-source greeting and a real new-source
    // greeting in either order. Matching by source selects the live server.
    for (bool oldFirst : {true, false}) {
        lifecycle.beginJoin(false);
        std::uint64_t expected = RemoteB;
        if (oldFirst) {
            assert(lifecycle.stage(20, RemoteA) == Greeting::Staged);
            assert(lifecycle.stage(21, RemoteB) == Greeting::Staged);
        } else {
            assert(lifecycle.stage(21, RemoteB) == Greeting::Staged);
            assert(lifecycle.stage(20, RemoteA) == Greeting::Staged);
        }
        auto reconnected = lifecycle.joinLevel(std::optional<std::uint64_t>{expected});
        assert(reconnected.session == 21);
        assert(lifecycle.accepts(21, RemoteB));
        assert(!lifecycle.accepts(20, RemoteA));
        lifecycle.leave();
    }

    // A mismatched remote source is rejected for the known identity. Once the
    // correct source arrives later, promotion resumes without stale state.
    lifecycle.beginJoin(false);
    assert(lifecycle.stage(30, RemoteA) == Greeting::Staged);
    auto wrongSource = lifecycle.joinLevel(std::optional<std::uint64_t>{RemoteB});
    assert(wrongSource.session == 0 && lifecycle.pendingCount() == 0);
    assert(lifecycle.stage(31, RemoteB) == Greeting::Staged);
    assert(lifecycle.promote(std::optional<std::uint64_t>{RemoteB}) == 31);
    lifecycle.leave();

    // Integrated/local server can have an absent or non-matching network
    // identity. The local-server marker and player host hint must keep it
    // playable instead of filtering the legitimate greeting away.
    lifecycle.beginJoin(true);
    assert(lifecycle.stage(40, Local) == Greeting::Staged);
    auto localJoin = lifecycle.joinLevel(std::optional<std::uint64_t>{RemoteA});
    assert(localJoin.session == 40);
    assert(lifecycle.localServerJoin());
    lifecycle.leave();

    lifecycle.beginJoin(false);
    assert(lifecycle.stage(41, Local) == Greeting::Staged);
    auto hostHint = lifecycle.joinLevel(std::optional<std::uint64_t>{RemoteA}, true);
    assert(hostHint.session == 41);
    lifecycle.leave();

    // Missing local-network identity on a non-local transport keeps the
    // compatibility fallback so transports that do not expose an id still work.
    lifecycle.beginJoin(false);
    assert(lifecycle.stage(42, RemoteA) == Greeting::Staged);
    assert(lifecycle.joinLevel(std::nullopt).session == 42);
    lifecycle.leave();

    // Same source re-handshake replaces the older serial instead of creating a
    // second candidate. A duplicated active handshake remains idempotent.
    lifecycle.beginJoin(false);
    assert(lifecycle.stage(50, RemoteA) == Greeting::Staged);
    assert(lifecycle.stage(51, RemoteA) == Greeting::Staged);
    assert(lifecycle.pendingCount() == 1);
    assert(lifecycle.joinLevel(std::optional<std::uint64_t>{RemoteA}).session == 51);
    assert(lifecycle.stage(51, RemoteA) == Greeting::Duplicate);
    assert(lifecycle.stage(52, RemoteA) == Greeting::Rejected);
    lifecycle.leave();

    // A join event without a preceding start event is handled defensively.
    auto implicit = lifecycle.joinLevel(std::optional<std::uint64_t>{RemoteA}, false);
    assert(implicit.implicitBegin && implicit.session == 0);
    assert(lifecycle.stage(60, RemoteA) == Greeting::Staged);
    assert(lifecycle.promote(std::optional<std::uint64_t>{RemoteA}) == 60);
    lifecycle.leave();

    // Reuse a session serial over a new connection after reconnect.
    lifecycle.beginJoin(false);
    assert(lifecycle.stage(1, RemoteA) == Greeting::Staged);
    assert(lifecycle.joinLevel(std::optional<std::uint64_t>{RemoteA}).session == 1);
    lifecycle.leave();
    lifecycle.beginJoin(false);
    assert(lifecycle.stage(1, RemoteB) == Greeting::Staged);
    assert(lifecycle.joinLevel(std::optional<std::uint64_t>{RemoteB}).session == 1);
    assert(lifecycle.accepts(1, RemoteB));
    assert(!lifecycle.accepts(1, RemoteA));

    std::puts("PASS: client lifecycle early/late greetings, cancel, reconnect, source filtering and local-server fallback");
    return 0;
}
