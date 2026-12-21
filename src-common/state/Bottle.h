// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
namespace bt {
// Retain the .65 pose boundary shared with other items. An early release
// compresses only the remaining preparation, without jumping past ignition.
constexpr unsigned bottleReady(unsigned held) { return held < 500 ? 650 : 850; }
inline float bottlePose(unsigned age, unsigned held = 30000) {
    auto end = bottleReady(held);
    if (age >= end) return .65f;
    float time = age;
    if (age > held && held < end) time = held + (age - held) * float(850 - held) / (end - held);
    return time * (.65f / 850);
}
struct Slosh {
    struct Axis {
        float prev = 0, value = 0, rate = 0;
        void step(float impulse, float drive) {
            prev = value;
            rate += std::clamp(impulse, -70.f, 70.f);
            for (int i = 0; i < 4; ++i) {
                rate += (drive - 8.f * rate - 125.f * value) * .0125f;
                value = std::clamp(value + .0125f * rate, -7.f, 7.f);
            }
        }
        float sample(float a) const { return std::lerp(prev, value, std::clamp(a, 0.f, 1.f)); }
    } side, forward;
    float x = 0, y = 0, z = 0, yaw = 0, phase = 0;
    bool ready = false;
    void step(float vx, float vy, float vz, float heading, float pitch) {
        if (!std::isfinite(vx + vy + vz + heading + pitch)) {
            *this = {};
            return;
        }
        float r = heading * .017453293f;
        float dx = vx - x, dz = vz - z;
        float speed = std::min(.4f, std::hypot(vx, vz));
        phase = std::fmod(phase + speed * 4.f, 6.2831853f);
        side.step(
            ready ? -180 * (dx * std::cos(r) + dz * std::sin(r)) - 1.3f * std::remainder(heading - yaw, 360.f) : 0,
            1400 * speed * std::sin(phase));
        forward.step(ready ? 160 * (dz * std::cos(r) - dx * std::sin(r)) + 65 * (vy - y) : 0,
                     950 * speed * std::cos(phase * 2) - std::clamp(pitch, -60.f, 60.f) * 7);
        x = vx;
        y = vy;
        z = vz;
        yaw = heading;
        ready = true;
    }
};
} // namespace bt
