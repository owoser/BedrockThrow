// SPDX-License-Identifier: GPL-3.0-only
#include "ClientLifecycle.h"
#include <atomic>
#include <cassert>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <future>
#include <mutex>
#include <optional>
#include <thread>

using bt::clientlifecycle::Greeting;
using bt::clientlifecycle::Phase;
using bt::clientlifecycle::SerializedState;
using bt::clientlifecycle::State;

namespace {
using Lifecycle = State<std::uint64_t>;
using LockedLifecycle = SerializedState<std::uint64_t>;
constexpr std::uint64_t Local = 0;
constexpr std::uint64_t RemoteA = 100;
constexpr std::uint64_t RemoteB = 200;

void testBasicLifecycle() {
    Lifecycle lifecycle;
    assert(lifecycle.currentPhase() == Phase::Idle);
    assert(lifecycle.stage(1, RemoteA) == Greeting::Rejected);
    assert(lifecycle.stage(0, RemoteA) == Greeting::Rejected);

    // Early greeting: staged while joining, then activated once at level join.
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
    assert(lifecycle.stage(7, RemoteA) == Greeting::Rejected); // retired superseded serial

    // Late greeting: join completes first, then the next tick promotes it.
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

    // Cancel clears active and pending state. An already staged/active serial
    // is retired so the next generation cannot promote it again.
    lifecycle.stage(13, RemoteA);
    lifecycle.leave();
    assert(lifecycle.currentPhase() == Phase::Idle);
    assert(lifecycle.activeSessionValue() == 0 && lifecycle.pendingCount() == 0);
    assert(lifecycle.stage(12, RemoteB) == Greeting::Rejected);
    lifecycle.beginJoin(false);
    assert(lifecycle.currentGeneration() != 0);
    auto afterCancel = lifecycle.joinLevel(std::optional<std::uint64_t>{RemoteA});
    assert(afterCancel.session == 0);

    // Reconnect with an old-source greeting and the live source in either
    // order: source binding selects the live server, never the stale source.
    std::uint32_t generationSerial = 20;
    for (bool oldFirst : {true, false}) {
        auto oldSerial = generationSerial++;
        auto freshSerial = generationSerial++;
        lifecycle.beginJoin(false);
        if (oldFirst) {
            assert(lifecycle.stage(oldSerial, RemoteA) == Greeting::Staged);
            assert(lifecycle.stage(freshSerial, RemoteB) == Greeting::Staged);
        } else {
            assert(lifecycle.stage(freshSerial, RemoteB) == Greeting::Staged);
            assert(lifecycle.stage(oldSerial, RemoteA) == Greeting::Staged);
        }
        auto reconnected = lifecycle.joinLevel(std::optional<std::uint64_t>{RemoteB});
        assert(reconnected.session == freshSerial);
        assert(lifecycle.accepts(freshSerial, RemoteB));
        assert(!lifecycle.accepts(oldSerial, RemoteA));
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

    // Integrated/local server can have an absent or non-matching identity.
    // The local marker and player host hint must keep it playable.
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
    // compatibility fallback for transports that do not expose an id.
    lifecycle.beginJoin(false);
    assert(lifecycle.stage(42, RemoteA) == Greeting::Staged);
    assert(lifecycle.joinLevel(std::nullopt).session == 42);
    lifecycle.leave();

    // A join event without a preceding start event is handled defensively.
    auto implicit = lifecycle.joinLevel(std::optional<std::uint64_t>{RemoteA}, false);
    assert(implicit.implicitBegin && implicit.session == 0);
    assert(lifecycle.stage(60, RemoteA) == Greeting::Staged);
    assert(lifecycle.promote(std::optional<std::uint64_t>{RemoteA}) == 60);
    lifecycle.leave();
}

void testTimeoutReissueAndRetiredSerials() {
    Lifecycle lifecycle;
    lifecycle.beginJoin(false);
    assert(lifecycle.stage(20, RemoteA) == Greeting::Staged);
    assert(lifecycle.joinLevel(std::optional<std::uint64_t>{RemoteA}).session == 20);

    // ACK missing/retransmitted: same source + same challenge stays idempotent.
    assert(lifecycle.stage(20, RemoteA) == Greeting::Duplicate);
    // Integrated server timed out its peer and issued a fresh, lower serial.
    // The old serial is retired after rekey; the fresh one is accepted.
    assert(lifecycle.stage(11, RemoteA) == Greeting::Renewed);
    assert(lifecycle.activeSessionValue() == 11);
    assert(lifecycle.accepts(11, RemoteA));
    assert(!lifecycle.accepts(20, RemoteA));
    assert(lifecycle.stage(20, RemoteA) == Greeting::Rejected);
    assert(lifecycle.stage(11, RemoteA) == Greeting::Duplicate);
    // A later same-source greeting from a different transport is not allowed
    // to steal an active session.
    assert(lifecycle.stage(12, RemoteB) == Greeting::Rejected);

    // After a world transition, the previous active serial cannot be replayed
    // into the new generation, while a fresh serial can be staged.
    lifecycle.leave();
    lifecycle.beginJoin(false);
    assert(lifecycle.stage(11, RemoteA) == Greeting::Rejected);
    assert(lifecycle.stage(21, RemoteA) == Greeting::Staged);
    assert(lifecycle.joinLevel(std::optional<std::uint64_t>{RemoteA}).session == 21);
    lifecycle.leave();

    // Same-source pre-join replacement retains the newest greeting and
    // retires the older challenge.
    lifecycle.beginJoin(false);
    assert(lifecycle.stage(30, RemoteA) == Greeting::Staged);
    assert(lifecycle.stage(13, RemoteA) == Greeting::Staged);
    assert(lifecycle.pendingCount() == 1);
    assert(lifecycle.stage(30, RemoteA) == Greeting::Rejected);
    assert(lifecycle.joinLevel(std::optional<std::uint64_t>{RemoteA}).session == 13);
    lifecycle.leave();

    // Local integrated server can expose more than one source during join.
    // The freshest staged greeting wins when no local-network id is available.
    lifecycle.beginJoin(true);
    assert(lifecycle.stage(40, RemoteA) == Greeting::Staged);
    assert(lifecycle.stage(14, RemoteB) == Greeting::Staged);
    auto local = lifecycle.joinLevel(std::nullopt);
    assert(local.session == 14);
    assert(lifecycle.accepts(14, RemoteB));
    assert(!lifecycle.accepts(40, RemoteA));
    lifecycle.leave();
}

void testAtomicApplication() {
    LockedLifecycle lifecycle;
    std::atomic<int> writes{0};

    lifecycle.beginJoin(false, [&] { writes.store(0); });
    assert(lifecycle.stage(10, RemoteA) == Greeting::Staged);
    assert(lifecycle.joinLevel(std::optional<std::uint64_t>{RemoteA}, false, [&] { writes.store(0); }).session == 10);
    assert(lifecycle.session() == 10);
    assert(lifecycle.applyPacket(10, RemoteA, [&] { writes.store(1); }));
    assert(writes.load() == 1);

    // Once the world is cleared, a packet that was valid before cannot write.
    lifecycle.leave([&] { writes.store(0); });
    assert(!lifecycle.applyPacket(10, RemoteA, [&] { writes.store(99); }));
    assert(writes.load() == 0);

    // Same numeric session on a new source must not pass the old source's
    // packet into the new world. A concurrent leave cannot interleave between
    // validation and application because both happen under the state mutex.
    lifecycle.beginJoin(false, [&] { writes.store(0); });
    assert(lifecycle.stage(10, RemoteB) == Greeting::Staged);
    assert(lifecycle.joinLevel(std::optional<std::uint64_t>{RemoteB}, false, [&] { writes.store(0); }).session == 10);
    assert(!lifecycle.applyPacket(10, RemoteA, [&] { writes.store(88); }));
    assert(writes.load() == 0);
    assert(lifecycle.applyPacket(10, RemoteB, [&] { writes.store(2); }));
    assert(writes.load() == 2);

    std::mutex waitMutex;
    std::condition_variable waitCv;
    bool release = false;
    std::promise<void> callbackEntered;
    std::promise<void> leaveStarting;
    std::atomic<bool> leaveDone{false};
    std::thread packet([&] {
        bool accepted = lifecycle.applyPacket(10, RemoteB, [&] {
            callbackEntered.set_value();
            std::unique_lock lock(waitMutex);
            waitCv.wait(lock, [&] { return release; });
            writes.store(7);
        });
        assert(accepted);
    });
    callbackEntered.get_future().wait();
    std::thread transition([&] {
        leaveStarting.set_value();
        lifecycle.leave([&] { writes.store(0); });
        leaveDone.store(true);
    });
    leaveStarting.get_future().wait();
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
    assert(!leaveDone.load());
    {
        std::lock_guard lock(waitMutex);
        release = true;
    }
    waitCv.notify_one();
    packet.join();
    transition.join();
    assert(leaveDone.load());
    assert(writes.load() == 0);
    assert(lifecycle.session() == 0);

    // A beginJoin transition arriving during packet application must wait for
    // that application to finish, then clear it before publishing the new
    // generation. The late callback never lands after cleanup.
    lifecycle.beginJoin(false, [&] { writes.store(0); });
    assert(lifecycle.stage(52, RemoteA) == Greeting::Staged);
    assert(lifecycle.joinLevel(std::optional<std::uint64_t>{RemoteA}, false, [&] { writes.store(0); }).session == 52);
    std::promise<void> joinCallbackEntered, joinStarting;
    std::atomic<bool> joinDone{false};
    {
        std::lock_guard lock(waitMutex);
        release = false;
    }
    {
        std::thread packet([&] {
            bool accepted = lifecycle.applyPacket(52, RemoteA, [&] {
                joinCallbackEntered.set_value();
                std::unique_lock lock(waitMutex);
                waitCv.wait(lock, [&] { return release; });
                writes.store(8);
            });
            assert(accepted);
        });
        joinCallbackEntered.get_future().wait();
        std::thread transition([&] {
            joinStarting.set_value();
            lifecycle.beginJoin(false, [&] { writes.store(0); });
            joinDone.store(true);
        });
        joinStarting.get_future().wait();
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
        assert(!joinDone.load());
        {
            std::lock_guard lock(waitMutex);
            release = true;
        }
        waitCv.notify_one();
        packet.join();
        transition.join();
    }
    assert(joinDone.load());
    assert(writes.load() == 0);
    assert(lifecycle.currentPhase() == Phase::Joining);
    assert(lifecycle.session() == 0);

    // Early Settings are allowed for a pending candidate, but replacing that
    // candidate serial retires the old one immediately.
    assert(lifecycle.stage(60, RemoteA) == Greeting::Staged);
    assert(lifecycle.session() == 0);
    assert(lifecycle.applyPacket(60, RemoteA, [&] { writes.store(4); }));
    assert(writes.load() == 4);
    assert(lifecycle.stage(61, RemoteA) == Greeting::Staged);
    assert(!lifecycle.applyPacket(60, RemoteA, [&] { writes.store(91); }));
    assert(writes.load() == 4);

    // Reissued active serial updates the atomic mirror and old session packets
    // stay rejected, including after a source-preserving timeout reissue.
    assert(lifecycle.joinLevel(std::optional<std::uint64_t>{RemoteA}, false, [&] { writes.store(0); }).session == 61);
    assert(lifecycle.stage(62, RemoteA) == Greeting::Renewed);
    assert(lifecycle.session() == 62);
    assert(!lifecycle.applyPacket(61, RemoteA, [&] { writes.store(90); }));
    assert(lifecycle.applyPacket(62, RemoteA, [&] { writes.store(3); }));
    assert(writes.load() == 3);
    // Rekey also retires every superseded pending greeting; the old session is
    // not resurrected by a late duplicate from another or the same source.
    assert(lifecycle.stage(62, RemoteB) == Greeting::Rejected);
    assert(lifecycle.stage(61, RemoteA) == Greeting::Rejected);
    lifecycle.leave([&] { writes.store(0); });
}

} // namespace

int main() {
    testBasicLifecycle();
    testTimeoutReissueAndRetiredSerials();
    testAtomicApplication();
    std::puts("PASS: client lifecycle source/generation, timeout reissue, atomic apply and no reverse-lock deadlock");
    return 0;
}
