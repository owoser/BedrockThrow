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
