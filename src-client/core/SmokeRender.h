// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "state/Smoke.h"
#include <cstdint>
#include <span>
#include <vector>

namespace bt::smokeview {
// Visual layers are kept separate so the renderer can degrade without altering
// the shared authority/replica state.
enum class Layer : std::uint8_t { Surface = 0, Interior = 1, Edge = 2 };

struct Sample {
    bt::smoke::Vec3f at{};
    std::uint8_t density = 0;
    std::uint8_t tint = 0;
    Layer layer = Layer::Surface;
    std::uint32_t volumeId = 0;
};

struct SampleOptions {
    int quality = 2; // 0 low, 1 medium, 2 high
    std::uint32_t tick = 0;
    std::uint32_t budget = 144;
    float viewDistance = 48.f;
};

// Samples only existing, effective voxels reported by bt::smoke::Volume. A
// carved or dispersed cell produces no candidate, so its opening remains open.
// The function never expands the cloud or changes bt::smoke state.
std::vector<Sample> sample(std::span<bt::smoke::Volume const> volumes, std::int32_t dimension,
                           bt::smoke::Vec3f eye, SampleOptions const& options);

inline std::uint32_t budgetForQuality(int quality, bool particlesOnly) {
    if (particlesOnly) quality = 0;
    return quality <= 0 ? 64u : quality == 1 ? 112u : 144u;
}
} // namespace bt::smokeview
