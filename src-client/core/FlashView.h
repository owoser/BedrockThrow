// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "state/Flash.h"
#include <algorithm>
#include <cmath>
#include <cstdint>

class Player;

namespace bt::flashview {
inline constexpr float maxShakeAmplitude = .22f;
inline constexpr float maxShakeEdgeFraction = .055f;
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

struct ShakeFrame {
    float strength = 0.f;
    float jitterX = 0.f;
    float jitterY = 0.f;
    explicit operator bool() const { return strength > 0.f; }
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

// Pure screen-space jitter. Strength follows the authoritative Concuss envelope
// and is resampled on every frame; no camera, aim, or player state is changed.
inline ShakeFrame shakeFrame(float concuss, bool noShake, std::uint64_t nowMicros) {
    auto pulse = shakePulse(concuss, noShake);
    if (!pulse) return {};
    constexpr double tau = 6.283185307179586476925286766559;
    double seconds = static_cast<double>(nowMicros % 60000000ull) / 1000000.0;
    float x = static_cast<float>(.64 * std::sin(seconds * tau * 11.3 + .45) +
                                 .36 * std::sin(seconds * tau * 17.7 + 1.7));
    float y = static_cast<float>(.62 * std::sin(seconds * tau * 13.1 + 2.1) +
                                 .38 * std::sin(seconds * tau * 19.3 + .9));
    float strength = unit(pulse.amplitude / maxShakeAmplitude);
    return {strength, x * strength, y * strength};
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
