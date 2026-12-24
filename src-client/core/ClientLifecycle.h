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
    WrongRequest,
    Retired,
    WrongSource,
    Superseded,
};

struct StageResult {
    Greeting greeting = Greeting::Rejected;
    GreetingReason reason = GreetingReason::None;
};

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

// Pure lifecycle state machine. A session is bound only from a Hello
// confirmation carrying the current join request id and the server's
// authoritative serial. Raw server greetings never bind a source or session.
template <class NetworkId>
class State {
public:
    static constexpr std::size_t MaxRetired = 32;

    void beginJoin(std::uint32_t requestId, bool localServerHint = false) {
        retireCurrent();
        if (++generation == 0) generation = 1;
        phase = Phase::Joining;
        joinRequest = requestId;
        localServer = localServerHint;
        confirmedSession = 0;
        confirmedSource.reset();
        activeSession = 0;
        activeSource.reset();
    }

    JoinResult joinLevel(bool localHint = false) {
        JoinResult result;
        if (phase == Phase::InLevel) {
            if (localHint) localServer = true;
            result.session = activeSession ? activeSession : activate();
            return result;
        }
        if (phase == Phase::Idle) {
            beginJoin(0, localHint);
            result.implicitBegin = true;
        } else if (localHint) {
            localServer = true;
        }
        phase = Phase::InLevel;
        result.session = activate();
        return result;
    }

    void leave() {
        retireCurrent();
        if (++generation == 0) generation = 1;
        phase = Phase::Idle;
        joinRequest = 0;
        localServer = false;
        confirmedSession = 0;
        confirmedSource.reset();
        activeSession = 0;
        activeSource.reset();
    }

    StageResult confirm(std::uint32_t requestId, std::uint32_t serial, NetworkId const& source) {
        if (!serial) return {Greeting::Rejected, GreetingReason::NoSerial};
        if (phase == Phase::Idle) return {Greeting::Rejected, GreetingReason::Idle};
        if (!requestId || requestId != joinRequest) return {Greeting::Rejected, GreetingReason::WrongRequest};
        if (isRetired(source, serial)) return {Greeting::Rejected, GreetingReason::Retired};
        if (activeSession) {
            if (!activeSource || !(*activeSource == source)) {
                return {Greeting::Rejected, GreetingReason::WrongSource};
            }
            if (serial == activeSession) return {Greeting::Duplicate, GreetingReason::None};
            retire(source, activeSession, generation);
            activeSession = serial;
            activeSource = source;
            confirmedSession = serial;
            confirmedSource = source;
            return {Greeting::Renewed, GreetingReason::None};
        }
        if (confirmedSession) {
            if (!confirmedSource || !(*confirmedSource == source)) {
                return {Greeting::Rejected, GreetingReason::WrongSource};
            }
            if (serial == confirmedSession) return {Greeting::Duplicate, GreetingReason::None};
            retire(source, confirmedSession, generation);
            confirmedSession = serial;
            confirmedSource = source;
            return {Greeting::Staged, GreetingReason::Superseded};
        }
        confirmedSession = serial;
        confirmedSource = source;
        return {Greeting::Staged, GreetingReason::None};
    }

    std::uint32_t promote() {
        if (phase != Phase::InLevel || activeSession) return 0;
        return activate();
    }

    PacketStatus packetStatus(std::uint32_t serial, NetworkId const& source) const {
        if (!serial) return PacketStatus::NoSerial;
        if (activeSession) {
            if (!activeSource || !(*activeSource == source)) return PacketStatus::WrongSource;
            return serial == activeSession ? PacketStatus::AcceptedActive : PacketStatus::Retired;
        }
        if (phase == Phase::Idle) return PacketStatus::Idle;
        if (isRetired(source, serial)) return PacketStatus::Retired;
        if (confirmedSession) {
            if (!confirmedSource || !(*confirmedSource == source)) return PacketStatus::WrongSource;
            return serial == confirmedSession ? PacketStatus::AcceptedPending : PacketStatus::WrongSession;
        }
        return PacketStatus::NoCandidate;
    }

    bool accepts(std::uint32_t serial, NetworkId const& source) const {
        auto status = packetStatus(serial, source);
        return status == PacketStatus::AcceptedActive || status == PacketStatus::AcceptedPending;
    }

    template <class Apply>
    bool applyPacket(std::uint32_t serial, NetworkId const& source, Apply&& apply,
                     PacketStatus* decision = nullptr, bool activeOnly = false) {
        auto status = packetStatus(serial, source);
        if (decision) *decision = status;
        if (status == PacketStatus::AcceptedPending && !activeOnly) {
            apply();
            return true;
        }
        if (status != PacketStatus::AcceptedActive) return false;
        apply();
        return true;
    }

    [[nodiscard]] Phase currentPhase() const noexcept { return phase; }
    [[nodiscard]] std::uint32_t activeSessionValue() const noexcept { return activeSession; }
    [[nodiscard]] std::uint32_t confirmedSessionValue() const noexcept { return confirmedSession; }
    [[nodiscard]] std::uint32_t joinRequestValue() const noexcept { return joinRequest; }
    [[nodiscard]] std::uint64_t currentGeneration() const noexcept { return generation; }
    [[nodiscard]] bool localServerJoin() const noexcept { return localServer; }
    [[nodiscard]] bool needsPromotion() const noexcept {
        return phase == Phase::InLevel && !activeSession && confirmedSession != 0;
    }
    [[nodiscard]] std::size_t pendingCount() const noexcept { return confirmedSession ? 1u : 0u; }
    [[nodiscard]] std::optional<NetworkId> activeNetworkId() const { return activeSource; }
    [[nodiscard]] std::optional<NetworkId> pendingNetworkId() const { return confirmedSource; }

private:
    struct Retired {
        NetworkId source{};
        std::uint32_t serial = 0;
        std::uint64_t generation = 0;
    };

    void retireCurrent() {
        if (activeSession && activeSource) retire(*activeSource, activeSession, generation);
        if (confirmedSession && confirmedSource) retire(*confirmedSource, confirmedSession, generation);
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

    std::optional<std::uint32_t> currentSerialForSource(NetworkId const& source) const {
        if (activeSession && activeSource && *activeSource == source) return activeSession;
        if (confirmedSession && confirmedSource && *confirmedSource == source) return confirmedSession;
        return std::nullopt;
    }

    bool isRetired(NetworkId const& source, std::uint32_t serial) const {
        for (auto const& slot : retired) {
            if (!slot || slot->source != source || slot->serial != serial) continue;
            if (slot->generation == generation) return true;
            // A prior-generation retired serial is allowed only when this
            // source has no different current binding. Same-number reconnect
            // therefore works, while a delayed old serial cannot roll back a
            // newer confirmed session.
            auto current = currentSerialForSource(source);
            if (current && *current != serial) return true;
        }
        return false;
    }

    std::uint32_t activate() {
        if (phase != Phase::InLevel || activeSession || !confirmedSession || !confirmedSource) return 0;
        activeSession = confirmedSession;
        activeSource = confirmedSource;
        return activeSession;
    }

    Phase phase = Phase::Idle;
    std::uint64_t generation = 0;
    std::uint32_t joinRequest = 0;
    std::uint32_t confirmedSession = 0;
    std::optional<NetworkId> confirmedSource;
    std::uint32_t activeSession = 0;
    std::optional<NetworkId> activeSource;
    bool localServer = false;
    std::array<std::optional<Retired>, MaxRetired> retired{};
    std::size_t retiredNext = 0;
};

// Bounded acknowledgement window for the current join request. A delayed old
// greeting serial may be acknowledged, but it must not evict a still-valid
// serial or cause the matching confirmation to be rejected.
class AckWindow {
public:
    static constexpr std::size_t MaxSerials = 16;

    void reset(std::uint32_t request = 0) {
        request_ = request;
        count_ = 0;
        awaitingConfirm_ = false;
    }

    void add(std::uint32_t serial) {
        if (!request_ || !serial) return;
        for (std::size_t i = 0; i < count_; ++i) {
            if (serials_[i] == serial) {
                for (std::size_t j = i; j + 1 < count_; ++j) serials_[j] = serials_[j + 1];
                serials_[count_ - 1] = serial;
                awaitingConfirm_ = true;
                return;
            }
        }
        if (count_ == MaxSerials) {
            for (std::size_t i = 1; i < MaxSerials; ++i) serials_[i - 1] = serials_[i];
            serials_[MaxSerials - 1] = serial;
        } else {
            serials_[count_++] = serial;
        }
        awaitingConfirm_ = true;
    }

    [[nodiscard]] bool matchesRequest(std::uint32_t request) const noexcept {
        return request && request == request_;
    }

    [[nodiscard]] bool accepts(std::uint32_t request, std::uint32_t serial) const {
        if (!matchesRequest(request) || !serial) return false;
        for (std::size_t i = 0; i < count_; ++i)
            if (serials_[i] == serial) return true;
        return false;
    }

    void confirmed() { awaitingConfirm_ = false; }
    [[nodiscard]] std::uint32_t request() const noexcept { return request_; }
    [[nodiscard]] std::size_t count() const noexcept { return count_; }
    [[nodiscard]] bool awaiting() const noexcept { return awaitingConfirm_; }
    [[nodiscard]] std::array<std::uint32_t, MaxSerials> serials() const {
        std::array<std::uint32_t, MaxSerials> result{};
        for (std::size_t i = 0; i < count_; ++i) result[i] = serials_[i];
        return result;
    }

private:
    std::uint32_t request_ = 0;
    std::array<std::uint32_t, MaxSerials> serials_{};
    std::size_t count_ = 0;
    bool awaitingConfirm_ = false;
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
        budgetSession_.store(0, std::memory_order_relaxed);
    }

    void accepted(std::uint32_t session, bool hasCatalog) {
        resetBudgetFor(session);
        synced_.store(hasCatalog ? session : 0, std::memory_order_relaxed);
        if (hasCatalog) {
            retryAt_.store(0, std::memory_order_relaxed);
            attempts_.store(0, std::memory_order_relaxed);
        }
    }

    bool due(std::uint32_t session, std::uint64_t now) {
        if (!session) return false;
        resetBudgetFor(session);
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
    void resetBudgetFor(std::uint32_t session) {
        auto current = budgetSession_.load(std::memory_order_relaxed);
        if (current == session) return;
        if (!budgetSession_.compare_exchange_strong(current, session, std::memory_order_relaxed)) return;
        attempts_.store(0, std::memory_order_relaxed);
        retryAt_.store(0, std::memory_order_relaxed);
        if (synced_.load(std::memory_order_relaxed) != session) synced_.store(0, std::memory_order_relaxed);
    }

    std::atomic<std::uint32_t> synced_{0};
    std::atomic<std::uint32_t> attempts_{0};
    std::atomic<std::uint64_t> retryAt_{0};
    std::atomic<std::uint32_t> budgetSession_{0};
};

// Thread-safe wrapper. All transitions and packet applications are serialized
// by the same mutex so validation and application cannot cross leave/join.
template <class NetworkId>
class SerializedState {
public:
    template <class Reset>
    void beginJoin(std::uint32_t requestId, bool localServer, Reset&& reset) {
        std::lock_guard lock(mutex_);
        state_.beginJoin(requestId, localServer);
        session_.store(0, std::memory_order_release);
        reset();
    }

    template <class Reset>
    JoinResult joinLevel(bool localHint, Reset&& reset) {
        std::lock_guard lock(mutex_);
        auto result = state_.joinLevel(localHint);
        if (result.implicitBegin) {
            session_.store(0, std::memory_order_release);
            reset();
        }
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

    StageResult confirm(std::uint32_t requestId, std::uint32_t serial, NetworkId const& source) {
        std::lock_guard lock(mutex_);
        auto result = state_.confirm(requestId, serial, source);
        session_.store(state_.activeSessionValue(), std::memory_order_release);
        return result;
    }

    std::uint32_t promote() {
        std::lock_guard lock(mutex_);
        auto session = state_.promote();
        if (session) session_.store(session, std::memory_order_release);
        return session;
    }

    template <class Apply>
    bool applyPacket(std::uint32_t serial, NetworkId const& source, Apply&& apply,
                     PacketStatus* decision = nullptr, bool activeOnly = false) {
        std::lock_guard lock(mutex_);
        return state_.applyPacket(serial, source, apply, decision, activeOnly);
    }

    [[nodiscard]] PacketStatus packetStatus(std::uint32_t serial, NetworkId const& source) const {
        std::lock_guard lock(mutex_);
        return state_.packetStatus(serial, source);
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
    [[nodiscard]] std::uint32_t confirmedSessionValue() const {
        std::lock_guard lock(mutex_);
        return state_.confirmedSessionValue();
    }
    [[nodiscard]] std::uint32_t joinRequestValue() const {
        std::lock_guard lock(mutex_);
        return state_.joinRequestValue();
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
