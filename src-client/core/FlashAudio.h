// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "state/Audio.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string_view>

class Player;

namespace bt::flashaudio {
inline constexpr float defaultRingCap = .38f;
inline constexpr float mutePoint = .72f;
inline constexpr float envelopeExponent = 1.3f;
inline constexpr float ringSlope = .85f;

inline float finiteClamp(float value, float low, float high) {
    return std::isfinite(value) ? std::clamp(value, low, high) : 0.f;
}

// Event scaling fallback. SoundEngine does not expose a mutable per-handle gain for
// handles returned by play(), so only BedrockThrow-owned event paths use this factor.
inline float environmentGain(float hearing) {
    float u = finiteClamp(hearing, 0.f, 1.f);
    if (u >= mutePoint) return 0.f;
    return std::pow(std::max(0.f, 1.f - u / mutePoint), envelopeExponent);
}

inline float ringLevel(float hearing, float cap = defaultRingCap) {
    float u = finiteClamp(hearing, 0.f, 1.f);
    return std::min(std::max(0.f, std::isfinite(cap) ? cap : 0.f), ringSlope * u);
}

inline float ringGain(float hearing, audio::Mix const& mix, float cap = defaultRingCap,
                      bool allowed = true) {
    if (!allowed) return 0.f;
    return ringLevel(hearing, cap) * audio::gain(mix, audio::Cue::Ring);
}

bool enable();
void disable();
void clear();
void setRingAllowed(bool allowed) noexcept;
void update(Player& player, std::uint32_t session, float hearing, std::uint64_t remainingMs,
            bool trigger, std::string_view event, float gainCap);
float environmentScale(audio::Cue cue) noexcept;
} // namespace bt::flashaudio
