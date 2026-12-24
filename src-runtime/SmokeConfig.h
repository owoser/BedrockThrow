// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "config/Rules.h"
#include "state/Smoke.h"
#include <algorithm>
#include <cmath>
#include <cstdint>

namespace bt::smoke {

struct RuntimePolicy {
    Config volume{};
    std::uint8_t tint = 0;
    bool cover = true;
    float density = 100.f;
};

// Rule-backed effect parameters are mirrored into Rules by the pack compiler.
// Runtime, snapshot, replay and Alt+B must therefore share Rules as the single
// authority. Raw effects JSON remains available only for non-rule data such as
// particle identity.
inline RuntimePolicy policyFromRules(Rules const& r, std::uint32_t requestedDuration = 0) noexcept {
    RuntimePolicy policy;
    Config& c = policy.volume;
    c.cellSize = std::clamp(r[rule::smokeVoxelSize], .25f, 1.f);
    c.radius = std::clamp(r[rule::smokeRadius], 1.f, 12.f);
    c.height = std::clamp(r[rule::smokeHeight], .5f, 12.f);
    c.maxCells = static_cast<std::uint16_t>(
        std::clamp(int(std::lround(r[rule::smokeVoxels])), 256, int(DefaultMaxCells)));
    c.maxVolumes = static_cast<std::uint16_t>(
        std::clamp(int(std::lround(r[rule::smokeActive])), 1, int(MaxActiveVolumes)));
    std::uint32_t const duration = requestedDuration
                                       ? requestedDuration
                                       : std::uint32_t(std::max(1.f, r[rule::smokeLife] * 20.f));
    c.durationTicks = static_cast<std::uint16_t>(std::clamp<std::uint32_t>(duration, 1, 1200));
    c.spreadTicks = static_cast<std::uint16_t>(
        std::clamp(int(std::lround(r[rule::grow] * 20.f)), 0, int(c.durationTicks)));
    c.fadeTicks = static_cast<std::uint16_t>(
        std::clamp(int(std::lround(r[rule::fade] * 20.f)), 0, int(c.durationTicks)));
    c.densityScale = std::clamp(r[rule::density] * .01f, .01f, 1.f);
    c.carveHoldTicks = static_cast<std::uint16_t>(
        std::clamp(int(std::lround(r[rule::smokeCarveHold] * 20.f)), 0, 1200));
    c.carveRegrowTicks = static_cast<std::uint16_t>(
        std::clamp(int(std::lround(r[rule::smokeCarveRefill] * 20.f)), 0, 1200));
    policy.tint = static_cast<std::uint8_t>(std::clamp(int(std::lround(r[rule::tint])), 0, 3));
    policy.cover = r[rule::aiCover] > .5f;
    policy.density = std::clamp(r[rule::density], 1.f, 100.f);
    return policy;
}

inline Config configFromRules(Rules const& r, std::uint32_t requestedDuration = 0) noexcept {
    return policyFromRules(r, requestedDuration).volume;
}

} // namespace bt::smoke
