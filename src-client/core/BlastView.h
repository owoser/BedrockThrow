// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "FireView.h"
#include "state/FirePrefs.h"
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace bt::blastview {
// Authored durations in seconds, mirrored by the blast pixel flipbooks.
inline constexpr float coreLife = .08f;
inline constexpr float fireballLife = .25f;
inline constexpr float waveLife = .35f;
inline constexpr float debrisLife = .8f;
inline constexpr float dustLife = .8f;
inline constexpr float emberLife = .4f;
inline constexpr float smokeLife = 2.4f;
inline constexpr float splashLife = .65f;
inline constexpr float bubbleLife = .9f;
inline constexpr float foamLife = 2.4f;
inline constexpr int lightLevel = 15;
inline constexpr unsigned lightTicks = 6;
inline constexpr unsigned maxAge = 60;
inline constexpr float radius = 64.f;
inline constexpr size_t maxActive = 64;
inline constexpr size_t maxPending = 256;
inline constexpr unsigned particleBudget = 96;

// Match FireView's LOD thresholds; low quality retains the core silhouette.
inline int effectiveQuality(unsigned prefs, float distanceSquared) {
    int quality = std::clamp(visual::quality(prefs), 0, 2);
    if (prefs & visual::lod)
        quality = std::min(quality, distanceSquared > 32.f * 32.f ? 0 : distanceSquared > 16.f * 16.f ? 1 : 2);
    return quality;
}

void tick(Level& level, uint32_t session, unsigned prefs, std::vector<bt::fireview::Lamp>& movingLamps);
void clear();
} // namespace bt::blastview
