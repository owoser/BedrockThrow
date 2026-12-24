// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>

namespace bt::clientlifecycle {

enum class Phase : std::uint8_t { Idle, Joining, InLevel };
enum class Greeting : std::uint8_t { Rejected, Staged, Duplicate };

struct JoinResult {
    std::uint32_t session = 0;
    bool implicitBegin = false;
};

// Pure lifecycle state machine shared by Client.cpp and unit tests. NetworkId
// is an opaque comparable value, which lets the client pass the packet
// handler's NetworkIdentifier without adding engine dependencies here.
template <class NetworkId>
class State {
public:
    static constexpr std::size_t MaxPending = 8;

    void beginJoin(bool localServerHint = false) {
        if (++generation == 0) generation = 1;
        phase = Phase::Joining;
        localServer = localServerHint;
        activeSession = 0;
        activeSource.reset();
        clearPending();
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
        if (++generation == 0) generation = 1;
        phase = Phase::Idle;
        localServer = false;
        activeSession = 0;
        activeSource.reset();
        clearPending();
    }

    Greeting stage(std::uint32_t serial, NetworkId const& source) {
        if (!serial || phase == Phase::Idle) return Greeting::Rejected;
        if (activeSession) {
            if (serial == activeSession && activeSource && *activeSource == source) return Greeting::Duplicate;
            return Greeting::Rejected;
        }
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
                if (slot->serial == serial) return Greeting::Duplicate;
                slot->serial = serial;
                return Greeting::Staged;
            }
        }
        if (!free) return Greeting::Rejected;
        free->emplace(Candidate{serial, source, generation});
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
    };

    void clearPending() {
        for (auto& slot : pending) slot.reset();
    }

    std::uint32_t activate(std::optional<NetworkId> const& expected) {
        if (phase != Phase::InLevel || activeSession) return 0;
        Candidate const* chosen = nullptr;
        for (auto const& slot : pending) {
            if (slot && slot->generation == generation && expected && slot->source == *expected) {
                chosen = &*slot;
                break;
            }
        }
        if (!chosen && (localServer || !expected)) {
            for (auto const& slot : pending) {
                if (slot && slot->generation == generation) {
                    chosen = &*slot;
                    break;
                }
            }
        }
        if (!chosen) {
            // A real remote identity is known, so mismatched source greetings
            // are stale and must not occupy slots while waiting for the real
            // connection to deliver its greeting after the level is ready.
            if (expected && !localServer) clearPending();
            return 0;
        }
        activeSession = chosen->serial;
        activeSource = chosen->source;
        clearPending();
        return activeSession;
    }

    Phase phase = Phase::Idle;
    std::uint64_t generation = 0;
    std::uint32_t activeSession = 0;
    std::optional<NetworkId> activeSource;
    bool localServer = false;
    std::array<std::optional<Candidate>, MaxPending> pending{};
};

} // namespace bt::clientlifecycle
