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

// The action clock is sampled at display time. Server physics still runs in ticks.
inline float poseTime(uint64_t now, uint64_t press, uint64_t arm, uint64_t release) {
    if (!press || now < press) return 0;
    if (release && now >= release) return now - release > 520 ? 0.f : 1.f + float(now - release) / 1000.f;
    if (arm && now >= arm) return .7f + std::min(.25f, float(now - arm) / 1000.f);
    return std::min(.65f, float(now - press) / 1000.f);
}
constexpr unsigned returnMs = 340;
inline float smooth(float v) {
    v = std::clamp(v, 0.f, 1.f);
    return v * v * (3 - 2 * v);
}
inline float retract(float from, float t, bool bottle) {
    // Roll back the paired pin tracks. Keep an ignited wick on its forward timeline.
    if (!bottle) return from * (1 - smooth(t * 1.16f));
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
