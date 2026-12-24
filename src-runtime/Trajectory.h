// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <cstddef>
#include <cstdint>
#include <string>

class Level;

namespace bt::trajectory {
enum class AdapterState : std::uint8_t { Disabled, Absent, PresentDisabled, UnsupportedVersion, ReadyBeta3 };

struct Capabilities {
    bool enabled = false;
    bool genericProjectiles = true;
    bool taczInstalled = false;
    bool taczBeta3 = false;
    bool taczEntityBulletSeen = false;
    bool motionHook = false;
    bool removeHook = false;
    bool collisionHook = false;
    std::uint32_t scanIntervalTicks = 0;
    std::uint64_t scanPasses = 0;
    std::uint64_t scannedEntities = 0;
    std::uint64_t lastScanMicros = 0;
    std::uint64_t segments = 0;
    std::uint64_t carved = 0;
    std::size_t trackedSources = 0;
    std::string taczName;
    std::string taczVersion;
    std::string reason;
};

void tick(Level& level, std::uint64_t now);
void clear();
bool enable();
void disable();
Capabilities capabilities();
std::size_t tracked();
} // namespace bt::trajectory
