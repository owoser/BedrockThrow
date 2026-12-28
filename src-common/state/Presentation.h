// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string_view>

namespace bt {
inline bool inWorldInput(bool focused, bool enabled, bool grabbed, bool menu, std::string_view screen) {
    return focused && enabled && grabbed && !menu && screen == "hud_screen";
}

// The first 300 ms are the swing. The tail keeps the same input guard until both hands settle.
constexpr unsigned swingMs = 300, settleMs = 220, recoveryMs = swingMs + settleMs;
constexpr unsigned recoveryDelay(unsigned cooldownTicks) { return std::max(recoveryMs, cooldownTicks * 50); }
// Only the authoritative host uses this guard to defer inventory swaps.
// Use the same monotonic time base as the client pose, independent of server TPS.
struct ReleaseGuard {
    std::uint64_t scope = 0, until = 0;
    void start(std::uint64_t id, std::uint64_t now) { scope = id; until = now + recoveryMs; }
    bool busy(std::uint64_t id, std::uint64_t now) const { return id && id == scope && now < until; }
};

// Serials are assigned once per broadcast, independent of client action numbers.
constexpr bool newerPose(uint32_t incoming, uint32_t previous) {
    return incoming && (!previous || (incoming != previous && uint32_t(incoming - previous) < 0x80000000u));
}
constexpr bool liveHand(uint64_t elapsed, unsigned remainingTicks) {
    return remainingTicks && elapsed < 1500 && elapsed < uint64_t(remainingTicks) * 50;
}

constexpr bool showArmedHand(uint64_t now, uint64_t arm, uint64_t release, bool confirmed, bool terminal) {
    return arm && now >= arm && !release && !terminal && (confirmed || now - arm < 450);
}

constexpr unsigned returnDuration(float from, bool bottle) {
    return bottle ? (from < .365f ? 450 : 700) : (from < .35f ? 450 : 600);
}
constexpr int lighterLevel = 10, wickLevel = 15;
constexpr unsigned bottleLight(float pose, float cancel) {
    if (pose >= 1.f || cancel < 0 || cancel >= .59f) return 0;
    return pose >= .365f ? wickLevel : pose >= .25f ? lighterLevel : 0;
}
// The action clock is sampled at display time. Server physics still runs in ticks.
inline float poseTime(uint64_t now, uint64_t press, uint64_t arm, uint64_t release) {
    if (!press || now < press) return 0;
    if (release && now >= release) return now - release >= recoveryMs ? 0.f : 1.f + float(now - release) / 1000.f;
    if (arm && now >= arm) return .7f + std::min(.25f, float(now - arm) / 1000.f);
    return std::min(.65f, float(now - press) / 1000.f);
}
inline float smooth(float v) {
    v = std::clamp(v, 0.f, 1.f);
    return v * v * (3 - 2 * v);
}
inline float retract(float from, float t, bool bottle) {
    // Roll back the paired pin tracks. Keep an ignited wick on its forward timeline.
    if (!bottle) {
        // Come back to contact, seat the pin, then lower the hand.
        if (from < .35f) return from * (1 - smooth(t * 1.12f));
        if (t < .43f) return std::lerp(from, .31f, smooth(t / .43f));
        if (t < .59f) return std::lerp(.31f, .264f, smooth((t - .43f) / .16f));
        return .264f * (1 - smooth((t - .59f) / .36f));
    }
    return from < .115f ? from * (1 - smooth(t)) : std::lerp(from, .65f, smooth(t * 1.7f));
}
struct ArmMotion {
    float stride = 0, sway = 0, lift = 0, yaw = 0, lastY = 0;
    bool ready = false;
    void step(float x, float y, float z, float heading, bool run, bool crouch) {
        if (!std::isfinite(x + y + z + heading)) {
            *this = {};
            return;
        }
        auto speed = std::min(.36f, std::hypot(x, z));
        stride = std::fmod(stride + speed * 3.7f, 6.2831853f);
        float turn = ready ? std::clamp(std::remainder(heading - yaw, 360.f) * .027f, -.85f, .85f) : 0;
        float land = ready && lastY < -.22f ? std::clamp(y - lastY, 0.f, .9f) : 0;
        sway = std::lerp(sway, speed * (run ? 2.f : 1.35f) * std::sin(stride) - turn, .44f);
        lift = std::lerp(lift,
                         speed * (run ? 1.8f : 1.2f) * std::cos(stride * 2) - land * 1.8f -
                             std::clamp(y, -.6f, .6f) * .8f - (crouch ? .52f : 0.f),
                         .54f);
        ready = true;
        yaw = heading;
        lastY = y;
    }
};
struct SwingSamples {
    float from = 0, to = 0;
    void push(float v) {
        from = to;
        to = v;
    }
    float render(float alpha, float pose) const {
        if (pose >= .30f) return 0;
        return std::lerp(from, to, std::clamp(alpha, 0.f, 1.f));
    }
};
} // namespace bt
