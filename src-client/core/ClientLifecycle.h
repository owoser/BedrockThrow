// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <mutex>
#include <optional>

namespace bt::clientlifecycle {

enum class Phase : std::uint8_t { Idle, Joining, InLevel };
enum class Greeting : std::uint8_t { Rejected, Staged, Duplicate, Renewed };
enum class GreetingReason : std::uint8_t {
    None,
    NoSerial,
    Idle,
    Retired,
    WrongSource,
    Superseded,
    Capacity,
};

struct StageResult {
    Greeting greeting = Greeting::Rejected;
    GreetingReason reason = GreetingReason::None;
};

// Packet acceptance is source-and-serial bound. Pending packets are accepted
// only for the greeting of the current generation, so an early Settings can
// arrive before level activation without widening acceptance to other peers.
enum class PacketStatus : std::uint8_t {
    AcceptedActive,
    AcceptedPending,
    NoSerial,
    Idle,
    Retired,
    WrongSource,
    WrongSession,
    NoCandidate,
};

struct JoinResult {
    std::uint32_t session = 0;
    bool implicitBegin = false;
};

// Pure lifecycle state machine. NetworkId is an opaque comparable value. The
// client passes the packet handler's remote NetworkIdentifier while tests use
// integers. Client-local network identifiers are never used as remote peers.
template <class NetworkId>
class State {
public:
    static constexpr std::size_t MaxPending = 8;
    static constexpr std::size_t MaxRetired = 32;

    void beginJoin(bool localServerHint = false) {
        retireCurrent();
        if (++generation == 0) generation = 1;
        phase = Phase::Joining;
        localServer = localServerHint;
        activeSession = 0;
        activeSource.reset();
        clearPending();
        nextOrder = 1;
    }

    JoinResult joinLevel(std::optional<NetworkId> const& expected, bool localHint = false,
                         bool requireExpected = false) {
        JoinResult result;
        if (phase == Phase::InLevel) {
            if (localHint) localServer = true;
            // Repeated join events are idempotent. An already active session
            // stays active and its world state is not reset. If the greeting
            // arrived late, activate it without starting another generation.
            if (activeSession) {
                result.session = activeSession;
                return result;
            }
            result.session = activate(expected, requireExpected);
            return result;
        }
        if (phase == Phase::Idle) {
            beginJoin(localHint);
            result.implicitBegin = true;
        } else if (localHint) {
            localServer = true;
        }
        phase = Phase::InLevel;
        result.session = activate(expected, requireExpected);
        return result;
    }

    void leave() {
        retireCurrent();
        if (++generation == 0) generation = 1;
        phase = Phase::Idle;
        localServer = false;
        activeSession = 0;
        activeSource.reset();
        clearPending();
        nextOrder = 1;
    }

    StageResult stageDetailed(std::uint32_t serial, NetworkId const& source) {
        if (!serial) return {Greeting::Rejected, GreetingReason::NoSerial};
        if (phase == Phase::Idle) return {Greeting::Rejected, GreetingReason::Idle};
        if (isRetired(source, serial)) return {Greeting::Rejected, GreetingReason::Retired};
        if (activeSession) {
            if (!activeSource || !(*activeSource == source)) {
                return {Greeting::Rejected, GreetingReason::WrongSource};
            }
            if (serial == activeSession) return {Greeting::Duplicate, GreetingReason::None};
            retire(source, activeSession, generation);
            activeSession = serial;
            activeSource = source;
            clearPending();
            return {Greeting::Renewed, GreetingReason::None};
        }

        std::optional<Candidate>* sameSource = nullptr;
        std::optional<Candidate>* free = nullptr;
        for (auto& slot : pending) {
            if (!slot) {
                if (!free) free = &slot;
                continue;
            }
            if (slot->generation != generation) {
                slot.reset();
                if (!free) free = &slot;
                continue;
            }
            if (slot->source == source) {
                sameSource = &slot;
                break;
            }
        }
        if (sameSource) {
            auto& candidate = **sameSource;
            if (candidate.serial == serial) {
                candidate.order = nextOrder++;
                return {Greeting::Duplicate, GreetingReason::None};
            }
            retire(source, candidate.serial, generation);
            candidate.serial = serial;
            candidate.order = nextOrder++;
            return {Greeting::Staged, GreetingReason::Superseded};
        }
        if (!free) {
            std::optional<Candidate>* oldest = nullptr;
            for (auto& slot : pending)
                if (slot && (!oldest || slot->order < (*oldest)->order)) oldest = &slot;
            if (!oldest) return {Greeting::Rejected, GreetingReason::Capacity};
            retire((*oldest)->source, (*oldest)->serial, generation);
            oldest->reset();
            free = oldest;
        }
        free->emplace(Candidate{serial, source, generation, nextOrder++});
        return {Greeting::Staged, GreetingReason::None};
    }

    Greeting stage(std::uint32_t serial, NetworkId const& source) {
        return stageDetailed(serial, source).greeting;
    }

    std::uint32_t promote(std::optional<NetworkId> const& expected, bool requireExpected = false) {
        if (phase != Phase::InLevel || activeSession) return 0;
        return activate(expected, requireExpected);
    }

    PacketStatus packetStatus(std::uint32_t serial, NetworkId const& source,
                              std::optional<NetworkId> const& expected = std::nullopt) const {
        if (!serial) return PacketStatus::NoSerial;
        if (expected && !(*expected == source)) return PacketStatus::WrongSource;
        if (activeSession) {
            if (!activeSource || !(*activeSource == source)) return PacketStatus::WrongSource;
            return serial == activeSession ? PacketStatus::AcceptedActive : PacketStatus::Retired;
        }
        if (phase == Phase::Idle) return PacketStatus::Idle;
        if (isRetired(source, serial)) return PacketStatus::Retired;
        bool sameSource = false;
        bool sameSerial = false;
        for (auto const& slot : pending) {
            if (!slot || slot->generation != generation) continue;
            if (slot->source == source) {
                sameSource = true;
                if (slot->serial == serial) return PacketStatus::AcceptedPending;
            }
            if (slot->serial == serial) sameSerial = true;
        }
        if (sameSource) return PacketStatus::WrongSession;
        if (sameSerial) return PacketStatus::WrongSource;
        return PacketStatus::NoCandidate;
    }

    bool accepts(std::uint32_t serial, NetworkId const& source,
                 std::optional<NetworkId> const& expected = std::nullopt) const {
        auto status = packetStatus(serial, source, expected);
        return status == PacketStatus::AcceptedActive || status == PacketStatus::AcceptedPending;
    }

    template <class Apply>
    bool applyPacket(std::uint32_t serial, NetworkId const& source, Apply&& apply,
                     PacketStatus* decision = nullptr,
                     std::optional<NetworkId> const& expected = std::nullopt) {
        auto status = packetStatus(serial, source, expected);
        if (decision) *decision = status;
        if (status != PacketStatus::AcceptedActive && status != PacketStatus::AcceptedPending) return false;
        apply();
        return true;
    }

    [[nodiscard]] Phase currentPhase() const noexcept { return phase; }
    [[nodiscard]] std::uint32_t activeSessionValue() const noexcept { return activeSession; }
    [[nodiscard]] std::uint64_t currentGeneration() const noexcept { return generation; }
    [[nodiscard]] bool localServerJoin() const noexcept { return localServer; }
    [[nodiscard]] bool needsPromotion() const noexcept {
        return phase == Phase::InLevel && !activeSession && pendingCount() != 0;
    }
    [[nodiscard]] std::size_t pendingCount() const noexcept {
        std::size_t count = 0;
        for (auto const& slot : pending)
            if (slot && slot->generation == generation) ++count;
        return count;
    }
    [[nodiscard]] std::optional<NetworkId> activeNetworkId() const { return activeSource; }
    [[nodiscard]] std::optional<NetworkId> pendingNetworkId() const {
        std::optional<NetworkId> result;
        std::uint64_t order = 0;
        for (auto const& slot : pending) {
            if (!slot || slot->generation != generation) continue;
            if (!result || slot->order > order) {
                result = slot->source;
                order = slot->order;
            }
        }
        return result;
    }

private:
    struct Candidate {
        std::uint32_t serial = 0;
        NetworkId source{};
        std::uint64_t generation = 0;
        std::uint64_t order = 0;
    };
    struct Retired {
        NetworkId source{};
        std::uint32_t serial = 0;
        std::uint64_t generation = 0;
    };

    void clearPending() {
        for (auto& slot : pending) slot.reset();
    }

    void retirePending() {
        for (auto const& slot : pending)
            if (slot && slot->generation == generation) retire(slot->source, slot->serial, generation);
    }

    void retireCurrent() {
        if (activeSession && activeSource) retire(*activeSource, activeSession, generation);
        retirePending();
    }

    void retire(NetworkId const& source, std::uint32_t serial, std::uint64_t retiredGeneration) {
        if (!serial) return;
        for (auto const& slot : retired)
            if (slot && slot->generation == retiredGeneration && slot->serial == serial &&
                slot->source == source)
                return;
        retired[retiredNext] = Retired{source, serial, retiredGeneration};
        retiredNext = (retiredNext + 1) % retired.size();
    }

    bool isRetired(NetworkId const& source, std::uint32_t serial) const {
        for (auto const& slot : retired)
            if (slot && slot->generation == generation && slot->serial == serial && slot->source == source)
                return true;
        return false;
    }

    std::uint32_t activate(std::optional<NetworkId> const& expected, bool requireExpected) {
        if (phase != Phase::InLevel || activeSession) return 0;
        Candidate const* chosen = nullptr;
        if (expected) {
            for (auto const& slot : pending) {
                if (!slot || slot->generation != generation || !(slot->source == *expected)) continue;
                if (!chosen || slot->order > chosen->order) chosen = &*slot;
            }
            // A local world can expose a local identity that does not match
            // the greeting source. Fall back only for that local marker.
            if (!chosen && localServer) {
                for (auto const& slot : pending) {
                    if (!slot || slot->generation != generation) continue;
                    if (!chosen || slot->order > chosen->order) chosen = &*slot;
                }
            }
            // A mismatched remote expectation is not proof that the staged
            // source is stale. Keep pending intact so a later expected or
            // local promotion can still activate the observed connection.
            if (!chosen) return 0;
        } else {
            if (requireExpected && !localServer) return 0;
            for (auto const& slot : pending) {
                if (!slot || slot->generation != generation) continue;
                if (!chosen || slot->order > chosen->order) chosen = &*slot;
            }
            if (!chosen) return 0;
        }
        auto serial = chosen->serial;
        auto source = chosen->source;
        for (auto const& slot : pending) {
            if (!slot || slot->generation != generation) continue;
            if (slot->serial == serial && slot->source == source) continue;
            retire(slot->source, slot->serial, generation);
        }
        activeSession = serial;
        activeSource = source;
        clearPending();
        return activeSession;
    }

    Phase phase = Phase::Idle;
    std::uint64_t generation = 0;
    std::uint32_t activeSession = 0;
    std::optional<NetworkId> activeSource;
    bool localServer = false;
    std::uint64_t nextOrder = 1;
    std::array<std::optional<Candidate>, MaxPending> pending{};
    std::array<std::optional<Retired>, MaxRetired> retired{};
    std::size_t retiredNext = 0;
};

// Bounded retry state for the first Settings snapshot. A missing catalog is
// retried through the existing Refresh request after a short grace period and
// then every two seconds until the current session has a non-empty view.
class CatalogSync {
public:
    static constexpr std::uint64_t InitialDelayMs = 500;
    static constexpr std::uint64_t RetryMs = 2000;
    static constexpr std::uint32_t MaxAttempts = 8;

    void reset() {
        synced_.store(0, std::memory_order_relaxed);
        retryAt_.store(0, std::memory_order_relaxed);
        attempts_.store(0, std::memory_order_relaxed);
    }

    void accepted(std::uint32_t session, bool hasCatalog) {
        synced_.store(hasCatalog ? session : 0, std::memory_order_relaxed);
        if (hasCatalog) {
            retryAt_.store(0, std::memory_order_relaxed);
            attempts_.store(0, std::memory_order_relaxed);
        }
    }

    bool due(std::uint32_t session, std::uint64_t now) {
        if (!session) return false;
        if (synced_.load(std::memory_order_relaxed) == session) return false;
        if (attempts_.load(std::memory_order_relaxed) >= MaxAttempts) return false;
        auto dueAt = retryAt_.load(std::memory_order_relaxed);
        if (!dueAt) {
            auto expected = std::uint64_t{0};
            retryAt_.compare_exchange_strong(expected, now + InitialDelayMs, std::memory_order_relaxed);
            return false;
        }
        if (now < dueAt) return false;
        auto expected = dueAt;
        if (!retryAt_.compare_exchange_strong(expected, now + RetryMs, std::memory_order_relaxed)) return false;
        auto previous = attempts_.load(std::memory_order_relaxed);
        if (previous >= MaxAttempts) return false;
        // Only one thread can advance an expired slot. Keep the cap exact
        // when a concurrent waiter observes the same timer value.
        if (!attempts_.compare_exchange_strong(previous, previous + 1, std::memory_order_relaxed)) return false;
        return previous < MaxAttempts;
    }

    [[nodiscard]] std::uint32_t syncedSession() const noexcept {
        return synced_.load(std::memory_order_relaxed);
    }
    [[nodiscard]] std::uint32_t attempts() const noexcept {
        return attempts_.load(std::memory_order_relaxed);
    }

private:
    std::atomic<std::uint32_t> synced_{0};
    std::atomic<std::uint32_t> attempts_{0};
    std::atomic<std::uint64_t> retryAt_{0};
};

// Thread-safe production wrapper. Lock order is:
//   SerializedState::mutex_ -> Client::lock -> module locks.
// Callback code may acquire Client/module locks, but must never re-enter this
// state machine. All lifecycle transitions and packet applications are
// serialized by the same mutex, closing the validate/apply race without a
// second lock or reversed acquisition path.
template <class NetworkId>
class SerializedState {
public:
    template <class Reset>
    void beginJoin(bool localServer, Reset&& reset) {
        std::lock_guard lock(mutex_);
        state_.beginJoin(localServer);
        session_.store(0, std::memory_order_release);
        reset();
    }

    template <class Reset>
    JoinResult joinLevel(std::optional<NetworkId> const& expected, bool localHint, Reset&& reset,
                         bool requireExpected = false) {
        std::lock_guard lock(mutex_);
        auto result = state_.joinLevel(expected, localHint, requireExpected);
        if (result.implicitBegin) {
            session_.store(0, std::memory_order_release);
            reset();
        }
        // A repeated join without an active session must not erase a mirror
        // that an earlier activation already published.
        if (result.session) session_.store(result.session, std::memory_order_release);
        return result;
    }

    template <class Reset>
    void leave(Reset&& reset) {
        std::lock_guard lock(mutex_);
        state_.leave();
        session_.store(0, std::memory_order_release);
        reset();
    }

    StageResult stageDetailed(std::uint32_t serial, NetworkId const& source) {
        std::lock_guard lock(mutex_);
        auto result = state_.stageDetailed(serial, source);
        session_.store(state_.activeSessionValue(), std::memory_order_release);
        return result;
    }

    Greeting stage(std::uint32_t serial, NetworkId const& source) {
        return stageDetailed(serial, source).greeting;
    }

    std::uint32_t promote(std::optional<NetworkId> const& expected, bool requireExpected = false) {
        std::lock_guard lock(mutex_);
        auto session = state_.promote(expected, requireExpected);
        if (session) session_.store(session, std::memory_order_release);
        return session;
    }

    template <class Apply>
    bool applyPacket(std::uint32_t serial, NetworkId const& source, Apply&& apply,
                     PacketStatus* decision = nullptr,
                     std::optional<NetworkId> const& expected = std::nullopt) {
        std::lock_guard lock(mutex_);
        return state_.applyPacket(serial, source, apply, decision, expected);
    }

    [[nodiscard]] PacketStatus packetStatus(std::uint32_t serial, NetworkId const& source,
                                            std::optional<NetworkId> const& expected = std::nullopt) const {
        std::lock_guard lock(mutex_);
        return state_.packetStatus(serial, source, expected);
    }
    [[nodiscard]] bool needsPromotion() const {
        std::lock_guard lock(mutex_);
        return state_.needsPromotion();
    }
    [[nodiscard]] std::uint32_t session() const noexcept { return session_.load(std::memory_order_acquire); }
    [[nodiscard]] Phase currentPhase() const {
        std::lock_guard lock(mutex_);
        return state_.currentPhase();
    }
    [[nodiscard]] std::uint32_t activeSessionValue() const {
        std::lock_guard lock(mutex_);
        return state_.activeSessionValue();
    }
    [[nodiscard]] std::uint64_t currentGeneration() const {
        std::lock_guard lock(mutex_);
        return state_.currentGeneration();
    }
    [[nodiscard]] bool localServerJoin() const {
        std::lock_guard lock(mutex_);
        return state_.localServerJoin();
    }
    [[nodiscard]] std::size_t pendingCount() const {
        std::lock_guard lock(mutex_);
        return state_.pendingCount();
    }
    [[nodiscard]] std::optional<NetworkId> activeNetworkId() const {
        std::lock_guard lock(mutex_);
        return state_.activeNetworkId();
    }
    [[nodiscard]] std::optional<NetworkId> pendingNetworkId() const {
        std::lock_guard lock(mutex_);
        return state_.pendingNetworkId();
    }

private:
    mutable std::mutex mutex_;
    State<NetworkId> state_;
    std::atomic<std::uint32_t> session_{0};
};

} // namespace bt::clientlifecycle
