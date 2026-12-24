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

using bt::clientlifecycle::AckWindow;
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
constexpr std::uint64_t RemoteA = 100;
constexpr std::uint64_t RemoteB = 200;

void testRequestBoundConfirmation() {
    Lifecycle lifecycle;
    assert(lifecycle.currentPhase() == Phase::Idle);
    assert(lifecycle.confirm(1, 10, RemoteA).greeting == Greeting::Rejected);

    lifecycle.beginJoin(100, false);
    assert(lifecycle.currentPhase() == Phase::Joining);
    assert(lifecycle.joinRequestValue() == 100);
    assert(lifecycle.pendingCount() == 0);
    assert(lifecycle.packetStatus(10, RemoteA) == PacketStatus::NoCandidate);

    auto wrongRequest = lifecycle.confirm(99, 10, RemoteA);
    assert(wrongRequest.greeting == Greeting::Rejected && wrongRequest.reason == GreetingReason::WrongRequest);
    assert(lifecycle.pendingCount() == 0);

    auto confirmed = lifecycle.confirm(100, 10, RemoteA);
    assert(confirmed.greeting == Greeting::Staged && confirmed.reason == GreetingReason::None);
    assert(lifecycle.confirmedSessionValue() == 10);
    assert(lifecycle.pendingCount() == 1);
    assert(lifecycle.packetStatus(10, RemoteA) == PacketStatus::AcceptedPending);
    assert(lifecycle.packetStatus(10, RemoteB) == PacketStatus::WrongSource);
    assert(lifecycle.packetStatus(11, RemoteA) == PacketStatus::WrongSession);

    auto joined = lifecycle.joinLevel(false);
    assert(joined.session == 10 && !joined.implicitBegin);
    assert(lifecycle.activeSessionValue() == 10);
    assert(lifecycle.packetStatus(10, RemoteA) == PacketStatus::AcceptedActive);
    assert(!lifecycle.accepts(10, RemoteB));

    // A late confirmation is still valid before level join, then promotes.
    lifecycle.leave();
    lifecycle.beginJoin(200, false);
    auto beforeConfirm = lifecycle.joinLevel(false);
    assert(beforeConfirm.session == 0 && lifecycle.pendingCount() == 0);
    assert(lifecycle.promote() == 0);
    auto late = lifecycle.confirm(200, 20, RemoteA);
    assert(late.greeting == Greeting::Staged && lifecycle.needsPromotion());
    assert(lifecycle.promote() == 20);
    assert(lifecycle.packetStatus(20, RemoteA) == PacketStatus::AcceptedActive);

    // Local integrated worlds use the same confirmation contract.
    lifecycle.leave();
    lifecycle.beginJoin(300, true);
    assert(lifecycle.joinLevel(true).session == 0);
    assert(lifecycle.promote() == 0);
    assert(lifecycle.confirm(300, 30, RemoteB).greeting == Greeting::Staged);
    assert(lifecycle.promote() == 30);
    assert(lifecycle.packetStatus(30, RemoteB) == PacketStatus::AcceptedActive);
}

void testAckWindowPreservesValidSerial() {
    AckWindow window;
    window.reset(50);
    window.add(20);
    window.add(10);
    assert(window.awaiting() && window.count() == 2 && window.matchesRequest(50));
    // The delayed older serial must not displace or hide the valid serial.
    assert(window.accepts(50, 20));
    assert(window.accepts(50, 10));
    assert(!window.accepts(51, 20) && !window.matchesRequest(51));
    window.confirmed();
    assert(!window.awaiting());
    assert(window.accepts(50, 20));
    window.reset(51);
    assert(!window.accepts(50, 20));
    for (std::uint32_t serial = 1; serial <= AckWindow::MaxSerials + 4; ++serial) window.add(serial);
    assert(window.count() == AckWindow::MaxSerials);
    assert(!window.accepts(51, 1));
    assert(window.accepts(51, static_cast<std::uint32_t>(AckWindow::MaxSerials + 4)));
}

void testDuplicateJoinAndRenewal() {
    LockedLifecycle lifecycle;
    int resets = 0;
    lifecycle.beginJoin(7, false, [&] { ++resets; });
    assert(resets == 1);
    assert(lifecycle.confirm(7, 10, RemoteA).greeting == Greeting::Staged);
    auto first = lifecycle.joinLevel(false, [&] { ++resets; });
    assert(first.session == 10 && resets == 1 && lifecycle.session() == 10);

    auto repeated = lifecycle.joinLevel(false, [&] { ++resets; });
    assert(repeated.session == 10 && lifecycle.session() == 10 && resets == 1);
    assert(lifecycle.confirm(8, 10, RemoteA).greeting == Greeting::Rejected);
    assert(lifecycle.confirm(7, 10, RemoteA).greeting == Greeting::Duplicate);
    auto renewed = lifecycle.confirm(7, 11, RemoteA);
    assert(renewed.greeting == Greeting::Renewed);
    assert(lifecycle.session() == 11 && lifecycle.activeSessionValue() == 11);
    assert(lifecycle.packetStatus(10, RemoteA) == PacketStatus::Retired);
    assert(lifecycle.applyPacket(10, RemoteA, [] {} ) == false);
    assert(lifecycle.applyPacket(11, RemoteA, [] {} ) == true);
    assert(lifecycle.confirm(7, 12, RemoteB).greeting == Greeting::Rejected);
    assert(lifecycle.session() == 11);
    lifecycle.leave([&] { ++resets; });
    assert(lifecycle.session() == 0 && lifecycle.activeSessionValue() == 0);
}

void testCrossGenerationReconnectAndDelayedOldSerial() {
    Lifecycle lifecycle;
    lifecycle.beginJoin(1, false);
    assert(lifecycle.confirm(1, 10, RemoteA).greeting == Greeting::Staged);
    assert(lifecycle.joinLevel(false).session == 10);
    lifecycle.leave();

    // Same source + same serial is valid for a fresh join request.
    lifecycle.beginJoin(2, false);
    assert(lifecycle.confirm(2, 10, RemoteA).greeting == Greeting::Staged);
    assert(lifecycle.joinLevel(false).session == 10);
    lifecycle.leave();

    lifecycle.beginJoin(3, false);
    // A delayed confirmation from the old request cannot bind the new join.
    auto oldRequest = lifecycle.confirm(2, 10, RemoteA);
    assert(oldRequest.greeting == Greeting::Rejected && oldRequest.reason == GreetingReason::WrongRequest);
    assert(lifecycle.confirm(3, 20, RemoteA).greeting == Greeting::Staged);
    // A delayed old serial with the current request cannot replace a newer binding.
    auto oldSerial = lifecycle.confirm(3, 10, RemoteA);
    assert(oldSerial.greeting == Greeting::Rejected && oldSerial.reason == GreetingReason::Retired);
    assert(lifecycle.joinLevel(false).session == 20);
    auto late = lifecycle.confirm(3, 10, RemoteA);
    assert(late.greeting == Greeting::Rejected && late.reason == GreetingReason::Retired);
    assert(lifecycle.activeSessionValue() == 20);
}

void testSettingsActiveOnlyAndStrictSource() {
    LockedLifecycle lifecycle;
    std::atomic<int> applied{0};
    lifecycle.beginJoin(9, false, [] {});
    assert(lifecycle.confirm(9, 42, RemoteA).greeting == Greeting::Staged);

    PacketStatus status = PacketStatus::NoCandidate;
    assert(!lifecycle.applyPacket(42, RemoteA, [&] { ++applied; }, &status, true));
    assert(status == PacketStatus::AcceptedPending && applied.load() == 0);
    assert(!lifecycle.applyPacket(42, RemoteB, [&] { ++applied; }, &status, true));
    assert(status == PacketStatus::WrongSource && applied.load() == 0);
    // Default API still reports the confirmed pending candidate, while the
    // production Client path passes activeOnly=true.
    assert(lifecycle.applyPacket(42, RemoteA, [&] { ++applied; }, &status));
    assert(status == PacketStatus::AcceptedPending && applied.load() == 1);

    assert(lifecycle.joinLevel(false, [] {}).session == 42);
    assert(!lifecycle.applyPacket(42, RemoteB, [&] { ++applied; }, &status, true));
    assert(status == PacketStatus::WrongSource && applied.load() == 1);
    assert(lifecycle.applyPacket(42, RemoteA, [&] { ++applied; }, &status, true));
    assert(status == PacketStatus::AcceptedActive && applied.load() == 2);
}

void testCatalogSyncSessionBudgetAndCap() {
    CatalogSync sync;
    assert(!sync.due(0, 0));
    assert(!sync.due(9, 1000));
    for (std::uint32_t i = 0; i < CatalogSync::MaxAttempts; ++i) {
        assert(sync.due(9, 1500 + i * CatalogSync::RetryMs));
    }
    assert(sync.attempts() == CatalogSync::MaxAttempts);
    assert(!sync.due(9, 50000));
    sync.accepted(9, false);
    assert(sync.attempts() == CatalogSync::MaxAttempts);
    assert(!sync.due(9, 50000));

    // A new session gets a fresh retry budget and timer.
    sync.accepted(10, false);
    assert(sync.syncedSession() == 0 && sync.attempts() == 0);
    assert(!sync.due(10, 1000));
    assert(sync.due(10, 1500));
    assert(sync.attempts() == 1);
    sync.accepted(10, true);
    assert(sync.syncedSession() == 10 && sync.attempts() == 0);
    assert(!sync.due(10, 50000));

    // Session change alone resets an exhausted budget even before a snapshot.
    sync.reset();
    sync.due(11, 1000);
    for (std::uint32_t i = 0; i < CatalogSync::MaxAttempts; ++i) {
        assert(sync.due(11, 1500 + i * CatalogSync::RetryMs));
    }
    assert(sync.attempts() == CatalogSync::MaxAttempts);
    assert(!sync.due(11, 50000));
    assert(!sync.due(12, 60000));
    assert(sync.due(12, 60500));
}

void testAtomicApplication() {
    LockedLifecycle lifecycle;
    std::atomic<int> writes{0};

    lifecycle.beginJoin(1, false, [&] { writes.store(0); });
    assert(lifecycle.confirm(1, 10, RemoteB).greeting == Greeting::Staged);
    assert(lifecycle.joinLevel(false, [&] { writes.store(0); }).session == 10);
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

    lifecycle.beginJoin(2, false, [&] { writes.store(0); });
    assert(lifecycle.confirm(2, 20, RemoteA).greeting == Greeting::Staged);
    assert(lifecycle.joinLevel(false, [&] { writes.store(0); }).session == 20);
    std::promise<void> joinCallbackEntered, joinStarting;
    std::atomic<bool> joinDone{false};
    {
        std::lock_guard lock(waitMutex);
        release = false;
    }
    {
        std::thread packet([&] {
            bool accepted = lifecycle.applyPacket(20, RemoteA, [&] {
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
            lifecycle.beginJoin(3, false, [&] { writes.store(0); });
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
}

} // namespace

int main() {
    testRequestBoundConfirmation();
    testAckWindowPreservesValidSerial();
    testDuplicateJoinAndRenewal();
    testCrossGenerationReconnectAndDelayedOldSerial();
    testSettingsActiveOnlyAndStrictSource();
    testCatalogSyncSessionBudgetAndCap();
    testAtomicApplication();
    std::puts("PASS: client lifecycle confirmation binding, ack window, active-only settings, reconnect and resync cap");
    return 0;
}
