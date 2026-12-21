// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <algorithm>
#include <cstdint>

namespace bt {
using Tick = std::uint64_t;
constexpr unsigned thresholdMs = 180;
constexpr unsigned fullMs = 1000;
constexpr Tick prepareTicks = 13;
constexpr Tick fuseTicks = 70;
constexpr auto itemId = "bedrock_throw:m67_frag";

struct Action {
    Tick start;
    std::uint64_t pressMs;
    Tick deadline = 0;
    bool released = false;
    unsigned lockedMs = 0;
    unsigned armedMs = 0;

    unsigned elapsed(std::uint64_t at, unsigned reported) const {
        auto actual = at < pressMs ? 0 : at - pressMs;
        return static_cast<unsigned>(std::min<std::uint64_t>(actual, reported));
    }
    bool arm(Tick now, std::uint64_t at, unsigned reported, Tick fuse = fuseTicks) {
        auto ms = elapsed(at, reported);
        if (released || deadline || now < start + prepareTicks || ms < thresholdMs) return false;
        deadline = now + fuse;
        armedMs = ms;
        return true;
    }
    bool release(std::uint64_t at, unsigned reported) {
        if (released) return false;
        lockedMs = std::max(armedMs, elapsed(at, reported));
        released = true;
        return true;
    }
    bool expired(Tick tick) const { return deadline && tick >= deadline; }
    bool canSpawn(Tick tick) const { return released && tick >= start + prepareTicks && !expired(tick); }
    static float progress(unsigned ms) {
        return ms <= thresholdMs ? 0.f : std::min(1.f, float(ms - thresholdMs) / fullMs);
    }
    float speed() const { return 0.62f + progress(lockedMs) * 0.63f; }
};
} // namespace bt
