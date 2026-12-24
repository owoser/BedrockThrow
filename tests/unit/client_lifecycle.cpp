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

using bt::clientlifecycle::CatalogSync;
using bt::clientlifecycle::Greeting;
using bt::clientlifecycle::GreetingReason;
using bt::clientlifecycle::PacketStatus;
using bt::clientlifecycle::Phase;
using bt::clientlifecycle::SerializedState;
using bt::clientlifecycle::State;

namespace {
using Lifecycle = State<std::uint64_t>;
using LockedLifecycle = SerializedState<std::uint64_t>;
constexpr std::uint64_t Local = 0;
constexpr std::uint64_t RemoteA = 100;
constexpr std::uint64_t RemoteB = 200;

void testBasicAndEarlySettings() {
    Lifecycle lifecycle;
    assert(lifecycle.currentPhase() == Phase::Idle);
    assert(lifecycle.stage(1, RemoteA) == Greeting::Rejected);
    assert(lifecycle.stage(0, RemoteA) == Greeting::Rejected);

    lifecycle.beginJoin(false);
    assert(lifecycle.currentPhase() == Phase::Joining);
    assert(lifecycle.stage(7, RemoteA) == Greeting::Staged);
    assert(lifecycle.stage(7, RemoteA) == Greeting::Duplicate);
    assert(lifecycle.stage(9, RemoteA) == Greeting::Staged);
    assert(lifecycle.pendingCount() == 1);
    assert(lifecycle.activeSessionValue() == 0);
    assert(lifecycle.accepts(9, RemoteA));
    assert(!lifecycle.accepts(9, RemoteB));
    assert(lifecycle.packetStatus(7, RemoteA) == PacketStatus::Retired);
    assert(lifecycle.packetStatus(9, RemoteB) == PacketStatus::WrongSource);

    int applied = 0;
    PacketStatus status = PacketStatus::NoCandidate;
    assert(lifecycle.applyPacket(9, RemoteA, [&] { ++applied; }, &status));
    assert(status == PacketStatus::AcceptedPending && applied == 1);

    auto early = lifecycle.joinLevel(std::nullopt);
    assert(!early.implicitBegin && early.session == 9);
    assert(lifecycle.currentPhase() == Phase::InLevel);
    assert(lifecycle.activeSessionValue() == 9);
    assert(lifecycle.promote(std::nullopt) == 0);
    assert(lifecycle.accepts(9, RemoteA));
    assert(!lifecycle.accepts(9, RemoteB));
    assert(lifecycle.packetStatus(9, RemoteA) == PacketStatus::AcceptedActive);
    assert(lifecycle.applyPacket(9, RemoteA, [&] { ++applied; }, &status));
    assert(status == PacketStatus::AcceptedActive && applied == 2);
    assert(lifecycle.stage(9, RemoteA) == Greeting::Duplicate);
    assert(lifecycle.stage(7, RemoteA) == Greeting::Rejected);
    assert(lifecycle.stage(10, RemoteB) == Greeting::Rejected);
}

void testOldAndFreshSourceOrdering() {
    Lifecycle lifecycle;
    std::uint32_t serial = 20;
    for (bool oldFirst : {true, false}) {
        auto oldSerial = serial++;
        auto freshSerial = serial++;
        lifecycle.beginJoin(false);
        if (oldFirst) {
            assert(lifecycle.stage(oldSerial, RemoteA) == Greeting::Staged);
            assert(lifecycle.stage(freshSerial, RemoteB) == Greeting::Staged);
        } else {
            assert(lifecycle.stage(freshSerial, RemoteB) == Greeting::Staged);
            assert(lifecycle.stage(oldSerial, RemoteA) == Greeting::Staged);
        }
        assert(lifecycle.pendingCount() == 2);
        auto joined = lifecycle.joinLevel(std::optional<std::uint64_t>{RemoteB}, false, true);
        assert(joined.session == freshSerial);
        assert(lifecycle.accepts(freshSerial, RemoteB));
        assert(!lifecycle.accepts(oldSerial, RemoteA));
        lifecycle.leave();
    }

    // A remote path that lacks the real peer id must not guess by enqueue order.
    lifecycle.beginJoin(false);
    assert(lifecycle.stage(30, RemoteA) == Greeting::Staged);
    assert(lifecycle.stage(31, RemoteB) == Greeting::Staged);
    assert(lifecycle.joinLevel(std::nullopt, false, true).session == 0);
    assert(lifecycle.pendingCount() == 2 && lifecycle.needsPromotion());
    assert(lifecycle.promote(std::nullopt, true) == 0);
    assert(lifecycle.promote(std::optional<std::uint64_t>{RemoteB}, true) == 31);
    lifecycle.leave();
}

void testRepeatedJoinAndLatePromotion() {
    LockedLifecycle lifecycle;
    int resets = 0;
    lifecycle.beginJoin(false, [&] { ++resets; });
    assert(resets == 1);
    assert(lifecycle.stage(7, RemoteA) == Greeting::Staged);
    auto first = lifecycle.joinLevel(std::nullopt, false, [&] { ++resets; });
    assert(first.session == 7 && !first.implicitBegin);
    assert(lifecycle.session() == 7 && resets == 1);

    auto repeated = lifecycle.joinLevel(std::nullopt, false, [&] { ++resets; });
    assert(repeated.session == 7 && !repeated.implicitBegin);
    assert(lifecycle.session() == 7 && lifecycle.activeSessionValue() == 7);
    assert(lifecycle.currentPhase() == Phase::InLevel && resets == 1);

    auto mismatchedRepeat = lifecycle.joinLevel(std::optional<std::uint64_t>{RemoteB}, false, [&] { ++resets; });
    assert(mismatchedRepeat.session == 7 && lifecycle.session() == 7 && resets == 1);
    int applied = 0;
    assert(lifecycle.applyPacket(7, RemoteA, [&] { ++applied; }));
    assert(applied == 1);

    lifecycle.leave([&] { ++resets; });
    assert(lifecycle.session() == 0 && resets == 2);
    lifecycle.beginJoin(false, [&] { ++resets; });
    assert(resets == 3);
    auto late = lifecycle.joinLevel(std::nullopt, false, [&] { ++resets; });
    assert(late.session == 0 && !late.implicitBegin && resets == 3);
    assert(lifecycle.stage(12, RemoteB) == Greeting::Staged);
    assert(lifecycle.needsPromotion());
    auto lateAgain = lifecycle.joinLevel(std::nullopt, false, [&] { ++resets; });
    assert(lateAgain.session == 12 && !lateAgain.implicitBegin);
    assert(lifecycle.session() == 12 && resets == 3 && !lifecycle.needsPromotion());
}

void testMismatchPreservesPendingAndLocalFallback() {
    Lifecycle lifecycle;
    lifecycle.beginJoin(false);
    assert(lifecycle.stage(30, RemoteA) == Greeting::Staged);
    auto wrong = lifecycle.joinLevel(std::optional<std::uint64_t>{RemoteB});
    assert(wrong.session == 0 && lifecycle.pendingCount() == 1);
    assert(lifecycle.needsPromotion());
    int applied = 0;
    PacketStatus status = PacketStatus::NoCandidate;
    assert(lifecycle.applyPacket(30, RemoteA, [&] { ++applied; }, &status));
    assert(status == PacketStatus::AcceptedPending && applied == 1);
    assert(lifecycle.promote(std::optional<std::uint64_t>{RemoteB}) == 0);
    assert(lifecycle.pendingCount() == 1);
    assert(lifecycle.promote(std::nullopt) == 30);
    assert(lifecycle.accepts(30, RemoteA));

    lifecycle.leave();
    lifecycle.beginJoin(true);
    assert(lifecycle.stage(40, RemoteA) == Greeting::Staged);
    assert(lifecycle.stage(14, RemoteB) == Greeting::Staged);
    assert(lifecycle.pendingCount() == 2);
    auto localFallback = lifecycle.joinLevel(std::optional<std::uint64_t>{Local});
    assert(localFallback.session == 14);
    assert(lifecycle.accepts(14, RemoteB));
    assert(!lifecycle.accepts(40, RemoteA));
}

void testCrossGenerationAndSameGenerationRetired() {
    Lifecycle lifecycle;
    lifecycle.beginJoin(false);
    assert(lifecycle.stage(10, RemoteA) == Greeting::Staged);
    assert(lifecycle.joinLevel(std::optional<std::uint64_t>{RemoteA}, false, true).session == 10);

    lifecycle.leave();
    lifecycle.beginJoin(false);
    // Server restart/reconnect may reuse the same source and serial in a new generation.
    assert(lifecycle.stage(10, RemoteA) == Greeting::Staged);
    assert(lifecycle.joinLevel(std::optional<std::uint64_t>{RemoteA}, false, true).session == 10);

    lifecycle.leave();
    lifecycle.beginJoin(false);
    assert(lifecycle.stage(20, RemoteA) == Greeting::Staged);
    assert(lifecycle.stage(21, RemoteA) == Greeting::Staged);
    auto replay = lifecycle.stageDetailed(20, RemoteA);
    assert(replay.greeting == Greeting::Rejected && replay.reason == GreetingReason::Retired);
    assert(lifecycle.joinLevel(std::optional<std::uint64_t>{RemoteA}, false, true).session == 21);
}

void testRenewalAndSameSerialTwoSources() {
    Lifecycle lifecycle;
    lifecycle.beginJoin(false);
    assert(lifecycle.stage(11, RemoteA) == Greeting::Staged);
    assert(lifecycle.joinLevel(std::optional<std::uint64_t>{RemoteA}, false, true).session == 11);
    assert(lifecycle.stage(11, RemoteA) == Greeting::Duplicate);
    assert(lifecycle.stage(12, RemoteA) == Greeting::Renewed);
    assert(lifecycle.activeSessionValue() == 12);
    assert(lifecycle.accepts(12, RemoteA));
    assert(!lifecycle.accepts(11, RemoteA));
    assert(lifecycle.stage(13, RemoteB) == Greeting::Rejected);

    lifecycle.leave();
    lifecycle.beginJoin(false);
    assert(lifecycle.stage(7, RemoteA) == Greeting::Staged);
    assert(lifecycle.stage(7, RemoteB) == Greeting::Staged);
    int applied = 0;
    PacketStatus status = PacketStatus::NoCandidate;
    assert(!lifecycle.applyPacket(
        7, RemoteA, [&] { ++applied; }, &status, std::optional<std::uint64_t>{RemoteB}));
    assert(status == PacketStatus::WrongSource && applied == 0);
    assert(lifecycle.applyPacket(
        7, RemoteB, [&] { ++applied; }, &status, std::optional<std::uint64_t>{RemoteB}));
    assert(status == PacketStatus::AcceptedPending && applied == 1);
    auto joined = lifecycle.joinLevel(std::optional<std::uint64_t>{RemoteB}, false, true);
    assert(joined.session == 7 && lifecycle.accepts(7, RemoteB));
    assert(!lifecycle.accepts(7, RemoteA));
}

void testSettingsTimingAndRejectReasons() {
    Lifecycle lifecycle;
    lifecycle.beginJoin(false);
    int applied = 0;
    PacketStatus status = PacketStatus::AcceptedActive;
    assert(!lifecycle.applyPacket(0, RemoteA, [&] { ++applied; }, &status));
    assert(status == PacketStatus::NoSerial && applied == 0);
    assert(!lifecycle.applyPacket(7, RemoteA, [&] { ++applied; }, &status));
    assert(status == PacketStatus::NoCandidate && applied == 0);

    assert(lifecycle.stage(7, RemoteA) == Greeting::Staged);
    assert(!lifecycle.applyPacket(7, RemoteB, [&] { ++applied; }, &status));
    assert(status == PacketStatus::WrongSource);
    assert(!lifecycle.applyPacket(8, RemoteA, [&] { ++applied; }, &status));
    assert(status == PacketStatus::WrongSession);
    assert(lifecycle.applyPacket(7, RemoteA, [&] { ++applied; }, &status));
    assert(status == PacketStatus::AcceptedPending && applied == 1);

    assert(lifecycle.stage(8, RemoteA) == Greeting::Staged);
    assert(!lifecycle.applyPacket(7, RemoteA, [&] { ++applied; }, &status));
    assert(status == PacketStatus::Retired && applied == 1);
    assert(lifecycle.applyPacket(8, RemoteA, [&] { ++applied; }, &status));
    assert(status == PacketStatus::AcceptedPending && applied == 2);
    assert(lifecycle.joinLevel(std::nullopt).session == 8);

    lifecycle.leave();
    assert(!lifecycle.applyPacket(8, RemoteA, [&] { ++applied; }, &status));
    assert(status == PacketStatus::Idle && applied == 2);
}

void testCatalogResync() {
    CatalogSync sync;
    assert(!sync.due(0, 0));
    assert(!sync.due(7, 1000));
    assert(sync.attempts() == 0);
    assert(!sync.due(7, 1499));
    assert(sync.due(7, 1500));
    assert(sync.attempts() == 1);
    assert(!sync.due(7, 2000));
    assert(sync.due(7, 3500));
    assert(sync.attempts() == 2);
    sync.accepted(7, true);
    assert(sync.syncedSession() == 7 && sync.attempts() == 0);
    assert(!sync.due(7, 10000));
    // A renewed session whose catalog came from the old session must retry.
    assert(!sync.due(8, 10000));
    assert(sync.due(8, 10500));
    assert(sync.attempts() == 1);
    sync.accepted(8, false);
    assert(sync.syncedSession() == 0);

    sync.reset();
    assert(!sync.due(9, 20000));
    for (std::uint32_t i = 0; i < CatalogSync::MaxAttempts; ++i) {
        assert(sync.due(9, 20500 + i * CatalogSync::RetryMs));
    }
    assert(sync.attempts() == CatalogSync::MaxAttempts);
    assert(!sync.due(9, 20500 + CatalogSync::MaxAttempts * CatalogSync::RetryMs));
    assert(sync.attempts() == CatalogSync::MaxAttempts);
}

void testAtomicApplication() {
    LockedLifecycle lifecycle;
    std::atomic<int> writes{0};

    lifecycle.beginJoin(false, [&] { writes.store(0); });
    assert(lifecycle.stage(10, RemoteB) == Greeting::Staged);
    assert(lifecycle.joinLevel(std::nullopt, false, [&] { writes.store(0); }).session == 10);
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

    lifecycle.beginJoin(false, [&] { writes.store(0); });
    assert(lifecycle.stage(52, RemoteA) == Greeting::Staged);
    assert(lifecycle.joinLevel(std::nullopt, false, [&] { writes.store(0); }).session == 52);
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

    assert(lifecycle.stage(60, RemoteA) == Greeting::Staged);
    assert(lifecycle.session() == 0);
    assert(lifecycle.applyPacket(60, RemoteA, [&] { writes.store(4); }));
    assert(writes.load() == 4);
    assert(lifecycle.stage(61, RemoteA) == Greeting::Staged);
    assert(!lifecycle.applyPacket(60, RemoteA, [&] { writes.store(91); }));
    assert(writes.load() == 4);

    assert(lifecycle.joinLevel(std::nullopt, false, [&] { writes.store(0); }).session == 61);
    auto repeated = lifecycle.joinLevel(std::nullopt, false, [&] { writes.store(99); });
    assert(repeated.session == 61 && writes.load() == 4);
    assert(lifecycle.stage(62, RemoteA) == Greeting::Renewed);
    assert(lifecycle.session() == 62);
    assert(!lifecycle.applyPacket(61, RemoteA, [&] { writes.store(90); }));
    assert(lifecycle.applyPacket(62, RemoteA, [&] { writes.store(3); }));
    assert(writes.load() == 3);
    assert(lifecycle.stage(62, RemoteB) == Greeting::Rejected);
    assert(lifecycle.stage(61, RemoteA) == Greeting::Rejected);
    lifecycle.leave([&] { writes.store(0); });
}

} // namespace

int main() {
    testBasicAndEarlySettings();
    testOldAndFreshSourceOrdering();
    testRepeatedJoinAndLatePromotion();
    testMismatchPreservesPendingAndLocalFallback();
    testCrossGenerationAndSameGenerationRetired();
    testRenewalAndSameSerialTwoSources();
    testSettingsTimingAndRejectReasons();
    testCatalogResync();
    testAtomicApplication();
    std::puts("PASS: client lifecycle peer selection, early settings, repeated join, reconnect, resync cap and atomic apply");
    return 0;
}
