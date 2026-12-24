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
// Form selects the particle family and lifetime. It is derived from the
// authoritative local density, occlusion boundary and layer, never from a
// client-only diffusion model.
enum class Form : std::uint8_t { Body, Root, Crown, Core, Wisp, Thin, Vortex };

struct Sample {
    bt::smoke::Vec3f at{};
    std::uint8_t density = 0;
    std::uint8_t tint = 0;
    Layer layer = Layer::Surface;
    std::uint32_t volumeId = 0;
    Form form = Form::Body;
    float coverage = 1.f; // Compensate for fewer lanes per cloud, within the global cap.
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

// Per-form probabilities decrease with effective density. The deterministic
// lane test also accounts for the shared budget when several clouds overlap.
float emissionChance(Sample const& sample);
bool shouldEmit(Sample const& sample, std::uint32_t tick, std::uint32_t lane);

// Camera-proximate billboards stack into an opaque screen veil when the eye is
// inside the cloud. The scale bottoms out at a small nonzero value (so a tiny
// cloud cannot vanish completely), then ramps smoothly to full emission.
// Multiplied into Sample::coverage by the runtime; it changes neither
// authoritative density nor sample positions.
float cameraCoverageScale(bt::smoke::Vec3f eye, bt::smoke::Vec3f at);

inline std::uint32_t budgetForQuality(int quality, bool particlesOnly) {
    if (particlesOnly) quality = 0;
    return quality <= 0 ? 64u : quality == 1 ? 112u : 144u;
}
} // namespace bt::smokeview
