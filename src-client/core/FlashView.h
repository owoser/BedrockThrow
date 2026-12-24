// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "state/Flash.h"
#include <algorithm>
#include <cmath>
#include <cstdint>

class Player;

namespace bt::flashview {
inline constexpr float maxShakeAmplitude = .22f;
inline constexpr float episodeEpsilon = .01f;
inline constexpr std::uint64_t episodeExtensionMs = 100;

struct ViewFrame {
    float fillAlpha = 0.f;
    float vignetteAlpha = 0.f;
    bool dark = false;
};

struct ShakePulse {
    float amplitude = 0.f;
    std::uint32_t durationMs = 0;
    explicit operator bool() const { return amplitude > 0.f && durationMs > 0; }
};

inline float unit(float value) {
    return std::isfinite(value) ? std::clamp(value, 0.f, 1.f) : 0.f;
}

inline ViewFrame frame(float visual, bool dark) {
    float value = unit(visual);
    return {value * (dark ? .94f : 1.f), value * (dark ? .42f : .55f), dark};
}

inline ShakePulse shakePulse(float concuss, bool noShake) {
    float value = unit(concuss);
    if (noShake || value <= 0.f) return {};
    return {maxShakeAmplitude * value, 250u + static_cast<std::uint32_t>(std::lround(400.f * value))};
}

inline std::uint64_t remainingMs(bt::flash::ChannelSample const& sample) {
    return std::uint64_t(sample.holdRemaining) + sample.recoverRemaining;
}

inline bool newEpisode(float before, std::uint64_t beforeRemaining, float after, std::uint64_t afterRemaining) {
    float old = unit(before), now = unit(after);
    if (now <= .001f || afterRemaining == 0) return false;
    if (old <= .001f || beforeRemaining == 0) return true;
    if (now > old + episodeEpsilon) return true;
    return now + episodeEpsilon >= old && afterRemaining > beforeRemaining + episodeExtensionMs;
}

bool enable();
void disable();
void tick(Player& player, std::uint32_t session);
void clear();
void prefs(bool dark, bool noShake, bool noRing);
} // namespace bt::flashview
