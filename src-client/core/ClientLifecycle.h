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

struct JoinResult {
    std::uint32_t session = 0;
    bool implicitBegin = false;
};

// Pure lifecycle state machine. NetworkId is an opaque comparable value: the
// client passes the packet handler's NetworkIdentifier while tests use an
// integer. Verification and client state application are serialized by
// SerializedState below so a packet cannot cross a leave/join transition.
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

    JoinResult joinLevel(std::optional<NetworkId> const& expected, bool localHint = false) {
        JoinResult result;
        if (phase != Phase::Joining) {
            beginJoin(localHint);
            result.implicitBegin = true;
        }
        if (localHint) localServer = true;
        phase = Phase::InLevel;
        result.session = activate(expected);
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

    Greeting stage(std::uint32_t serial, NetworkId const& source) {
        if (!serial || phase == Phase::Idle || isRetired(source, serial)) return Greeting::Rejected;
        if (activeSession) {
            if (!activeSource || !(*activeSource == source)) return Greeting::Rejected;
            if (serial == activeSession) return Greeting::Duplicate;
            // The server can time out its peer and issue a new challenge,
            // including a lower serial after an integrated-server restart.
            // Rejecting only previously retired serials prevents replay while
            // still allowing that re-numbering path.
            retire(source, activeSession);
            activeSession = serial;
            activeSource = source;
            clearPending();
            return Greeting::Renewed;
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
                return Greeting::Duplicate;
            }
            retire(source, candidate.serial);
            candidate.serial = serial;
            candidate.order = nextOrder++;
            return Greeting::Staged;
        }
        if (!free) {
            std::optional<Candidate>* oldest = nullptr;
            for (auto& slot : pending)
                if (slot && (!oldest || slot->order < (*oldest)->order)) oldest = &slot;
            if (!oldest) return Greeting::Rejected;
            retire((*oldest)->source, (*oldest)->serial);
            oldest->reset();
            free = oldest;
        }
        free->emplace(Candidate{serial, source, generation, nextOrder++});
        return Greeting::Staged;
    }

    std::uint32_t promote(std::optional<NetworkId> const& expected) {
        if (phase != Phase::InLevel || activeSession) return 0;
        return activate(expected);
    }

    bool accepts(std::uint32_t serial, NetworkId const& source) const {
        if (!serial) return false;
        if (activeSession) return serial == activeSession && activeSource && *activeSource == source;
        if (phase == Phase::Idle) return false;
        for (auto const& slot : pending)
            if (slot && slot->generation == generation && slot->serial == serial && slot->source == source) return true;
        return false;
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
    };

    void clearPending() {
        for (auto& slot : pending) slot.reset();
    }

    void retirePending() {
        for (auto const& slot : pending)
            if (slot && slot->generation == generation) retire(slot->source, slot->serial);
    }

    void retireCurrent() {
        if (activeSession && activeSource) retire(*activeSource, activeSession);
        retirePending();
    }

    void retire(NetworkId const& source, std::uint32_t serial) {
        if (!serial) return;
        for (auto const& slot : retired)
            if (slot && slot->serial == serial && slot->source == source) return;
        retired[retiredNext] = Retired{source, serial};
        retiredNext = (retiredNext + 1) % retired.size();
    }

    bool isRetired(NetworkId const& source, std::uint32_t serial) const {
        for (auto const& slot : retired)
            if (slot && slot->serial == serial && slot->source == source) return true;
        return false;
    }

    std::uint32_t activate(std::optional<NetworkId> const& expected) {
        if (phase != Phase::InLevel || activeSession) return 0;
        Candidate const* chosen = nullptr;
        if (expected) {
            for (auto const& slot : pending) {
                if (!slot || slot->generation != generation || !(slot->source == *expected)) continue;
                if (!chosen || slot->order > chosen->order) chosen = &*slot;
            }
        }
        if (!chosen && (localServer || !expected)) {
            for (auto const& slot : pending) {
                if (!slot || slot->generation != generation) continue;
                if (!chosen || slot->order > chosen->order) chosen = &*slot;
            }
        }
        if (!chosen) {
            // A real remote identity is known. Retire mismatched greetings so
            // they cannot be replayed against a later handshake.
            if (expected && !localServer) {
                retirePending();
                clearPending();
            }
            return 0;
        }
        auto serial = chosen->serial;
        auto source = chosen->source;
        for (auto const& slot : pending) {
            if (!slot || slot->generation != generation) continue;
            if (slot->serial == serial && slot->source == source) continue;
            retire(slot->source, slot->serial);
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
    JoinResult joinLevel(std::optional<NetworkId> const& expected, bool localHint, Reset&& reset) {
        std::lock_guard lock(mutex_);
        auto result = state_.joinLevel(expected, localHint);
        if (result.implicitBegin) {
            session_.store(0, std::memory_order_release);
            reset();
        }
        session_.store(result.session, std::memory_order_release);
        return result;
    }

    template <class Reset>
    void leave(Reset&& reset) {
        std::lock_guard lock(mutex_);
        state_.leave();
        session_.store(0, std::memory_order_release);
        reset();
    }

    Greeting stage(std::uint32_t serial, NetworkId const& source) {
        std::lock_guard lock(mutex_);
        auto result = state_.stage(serial, source);
        session_.store(state_.activeSessionValue(), std::memory_order_release);
        return result;
    }

    std::uint32_t promote(std::optional<NetworkId> const& expected) {
        std::lock_guard lock(mutex_);
        auto session = state_.promote(expected);
        if (session) session_.store(session, std::memory_order_release);
        return session;
    }

    template <class Apply>
    bool applyPacket(std::uint32_t serial, NetworkId const& source, Apply&& apply) {
        std::lock_guard lock(mutex_);
        if (!state_.accepts(serial, source)) return false;
        apply();
        return true;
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

private:
    mutable std::mutex mutex_;
    State<NetworkId> state_;
    std::atomic<std::uint32_t> session_{0};
};

} // namespace bt::clientlifecycle
