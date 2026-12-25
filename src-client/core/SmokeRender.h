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
    // Core samples are a deterministic per-volume display floor. They do not
    // consume the quality-dependent detail budget and never depend on the
    // client's view distance / quality tier.
    bool core = false;
};

// All quality tiers share one detail range. The core layer is not distance
// capped, so quality only changes the extra detail density inside this range.
inline constexpr float SharedViewDistance = 56.f;
// Guaranteed core sprites stay outside this radius so an eye inside a cloud
// cannot turn into an opaque full-screen gray veil.
inline constexpr float CoreNearEyeRadius = 1.45f;
// The core layer is a quality-independent spatial/density floor. It scales with
// the cloud's occupied volume instead of a fixed handful of sprites, and is
// never cut by the detail view distance or detail budget.
inline constexpr std::size_t MinCoreSamplesPerVolume = 12;
inline constexpr std::size_t MaxCoreSamplesPerVolume = 48;
// Only this many closest in-range clouds build the expensive detail pools per
// tick; every other cloud still keeps the same lightweight basic core layer.
inline constexpr std::size_t MaxDetailVolumes = 4;
// Core anchors are emitted on staggered ticks at or below the corresponding
// particle lifetime (0.17-0.21 s for body/edge/thin, 0.12 s for vortex) so a
// cloud remains continuous without emitting every anchor every tick.
inline constexpr std::uint32_t CoreRotationTicks = 3;
inline constexpr std::uint32_t VortexCoreRotationTicks = 2;
// Even ordinary detail samples very close to the eye are capped per tick.
inline constexpr std::size_t MaxNearEyeDetailPerTick = 2;

struct SampleOptions {
    int quality = 2; // 0 low, 1 medium, 2 high; affects the detail layer only
    std::uint32_t tick = 0;
    std::uint32_t budget = 144; // detail-layer cap; core samples are additional
    float viewDistance = SharedViewDistance;
};

// Samples only existing, effective voxels reported by bt::smoke::Volume. A
// carved or dispersed cell produces no candidate, so its opening remains open.
// Every visible active volume gets deterministic core samples outside the
// detail budget; the detail layer remains bounded by options.budget and
// quality. The function never expands the cloud or changes bt::smoke state.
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

inline float viewDistanceForQuality(int /*quality*/) noexcept { return SharedViewDistance; }

inline std::uint32_t budgetForQuality(int quality, bool particlesOnly) {
    if (particlesOnly) quality = 0;
    return quality <= 0 ? 64u : quality == 1 ? 112u : 144u;
}

// Near-eye suppression is shared by the core selector and emission planner.
bool coreNearEye(bt::smoke::Vec3f eye, bt::smoke::Vec3f at) noexcept;

// Applies camera attenuation and deterministic emission tests. Core samples
// outside the near-eye radius are always retained. Near-eye detail samples are
// capped per tick so close billboards cannot stack into a full-screen veil.
// Returned values index into `samples`.
std::vector<std::size_t> selectEmissions(std::span<Sample const> samples, bt::smoke::Vec3f eye,
                                         std::uint32_t tick);
} // namespace bt::smokeview
