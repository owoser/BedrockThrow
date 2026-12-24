// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "state/Perception.h"
#include <cstddef>
#include <cstdint>

class Level;
class Vec3;

namespace bt::perception {
struct Observation {
    std::uint64_t observer = 0;
    std::uint64_t target = 0;
    std::int32_t dimension = 0;
    std::uint64_t updatedAt = 0;
    float thickness = 0.f;
    float effectiveThickness = 0.f;
    float blind = 0.f;
    float deaf = 0.f;
    float concuss = 0.f;
    float effectiveBlind = 0.f;
    float effectiveDeaf = 0.f;
    float lastKnown[3]{};
    bool sightAllowed = false;
    bool hearingAllowed = true;
    bool contactAllowed = false;
    bool targetVisible = false;
    bool lastKnownValid = false;
    bool wardenOverload = false;
    std::uint64_t lastSeenAt = 0;
    std::uint32_t flags = 0;
};

struct LineObservation {
    float thickness = 0.f;
    bool occluded = false;
};

struct HookStatus {
    bool enabled = false;
    bool canSee = false;
    bool setTarget = false;
    bool canSeeAvailable = false;
    bool setTargetAvailable = false;
};

struct Stats {
    std::uint64_t ticks = 0;
    std::uint64_t idleTicks = 0;
    std::uint64_t effectTicks = 0;
    std::uint64_t hookFastBypass = 0;
    std::uint64_t hookEvaluated = 0;
    std::uint64_t discoveryScans = 0;
    std::uint64_t discoveryScanned = 0;
    std::uint64_t actionsInterrupted = 0;
    std::uint64_t trackedProcessed = 0;
    std::uint64_t discoveryRegions = 0;
};

// Game-thread lifecycle. enable() installs Actor::canSee and Mob::$setTarget hooks; disable() removes them.
bool enable();
void disable();
bool enabled();
Ticks now();
HookStatus hookStatus();
Stats stats();

// Stable fixed-signature entry points used by server lifecycle and integration.
void tick(Level& level, std::uint64_t now);
void clear();
std::size_t size();

// Optional policy source. Defaults to the documented zero-argument Rules defaults.
void configure(Rules const& rules);
Policy policy();

// Read-only state queries. snapshot() returns the latest tick/hook result.
// query() computes from the current authoritative smoke/flash state without mutating it.
bool snapshot(std::uint64_t observer, Observation& out);
bool query(std::uint64_t observer, std::uint64_t target, Observation& out, std::uint64_t now);
bool queryLine(int dimension, Vec3 const& from, Vec3 const& to, float minThickness, LineObservation& out);
} // namespace bt::perception