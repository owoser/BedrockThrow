// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <algorithm>
#include <cmath>

namespace bt {
// Cosmetic pendulum in the ring plane. Tick inputs are blocks/tick, yaw in degrees.
struct RingSwing {
    float angle = 0, rate = 0, stride = 0;
    float previousX = 0, previousZ = 0, previousYaw = 0;
    bool ready = false;

    float step(float x, float z, float yaw, float frame) {
        if (frame >= .30f || !std::isfinite(x) || !std::isfinite(z) || !std::isfinite(yaw)) {
            *this = {};
            return 0;
        }
        const float speed = std::min(.4f, std::hypot(x, z));
        const float heading = yaw * .01745329252f;
        const float lateral = (x - previousX) * std::cos(heading) + (z - previousZ) * std::sin(heading);
        const float turn = std::remainder(yaw - previousYaw, 360.f);
        if (ready) rate += std::clamp(-lateral * 180.f - turn * 1.6f, -60.f, 60.f);
        previousX = x;
        previousZ = z;
        previousYaw = yaw;
        ready = true;
        // 20 Hz game tick, four fixed substeps for a damped pendulum.
        constexpr float dt = .0125f;
        for (int i = 0; i < 4; ++i) {
            stride = std::fmod(stride + speed * .8f, 6.28318531f);
            float drive = std::min(1.25f, speed * 5.f) * std::sin(stride) * 600.f;
            rate += (drive - 6.5f * rate - 130.f * angle) * dt;
            angle += rate * dt;
            if (std::abs(angle) > 18.f) {
                angle = std::copysign(18.f, angle);
                rate *= -.15f;
            }
        }
        return angle * std::clamp((.30f - frame) / .12f, 0.f, 1.f);
    }
};
} // namespace bt
