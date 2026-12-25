// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "mc/deps/core/math/Vec3.h"
#include <cstdint>
#include <vector>

class Level;

namespace bt::smoke {
struct WakeBounds {
    int dimension = 0;
    Vec3 min{};
    Vec3 max{};
    // Effective smokeWalkRadius for this volume. Zero means the caller did not
    // provide one, so SmokeWake uses the conservative upper rule bound.
    float walkRadius = 0.f;
    std::uint64_t scopeId = 0;
};

// Implemented in Smoke.cpp by the smoke owner. These calls acquire their own
// state lock and must be invoked without holding Smoke.cpp's state guard.
std::vector<WakeBounds> wakeBounds();
void disturb(int dim, Vec3 const& previousCenter, Vec3 const& currentCenter, Vec3 const& halfSize, bool player,
             std::uint64_t scopeId = 0);

namespace wake {
void tick(Level& level, std::uint64_t now);
void clear();
} // namespace wake
} // namespace bt::smoke
