// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <limits>

namespace bt::flash {
using Ticks = std::uint64_t;
constexpr auto tickMs = 50u;
constexpr unsigned tickPerSecond = 20u;
constexpr std::size_t tinnitusEventBytes = 64;
enum Channel : unsigned { Visual = 0, Hearing = 1, Concuss = 2, ChannelCount = 3 };

struct Point {
    float x = 0.f, y = 0.f, z = 0.f;
};
inline Point operator-(Point a, Point b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
inline float dot(Point a, Point b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline float length(Point p) { return std::sqrt(dot(p, p)); }
inline Point normalized(Point p) {
    float l = length(p);
    return l > 1e-6f && std::isfinite(l) ? Point{p.x / l, p.y / l, p.z / l} : Point{};
}

struct Config {
    float fullRadius = 4.f;
    float maxRadius = 16.f;
    float visualRadius = 0.f;  // 0 selects maxRadius
    float hearingRadius = 0.f; // 0 selects maxRadius
    float concussRadius = 6.5f;
    float backScale = .12f;
    float smokeFlashScale = .35f;
    bool distance = true;
    bool facing = true;
    bool walls = true;
    float visualHold = 1.8f, visualRecover = 2.f, visualCap = 4.5f;
    float hearingHold = 2.f, hearingRecover = 3.5f, hearingCap = 6.5f;
    float concussHold = 1.f, concussRecover = 2.f, concussCap = 0.f;
    float glassVisual = .85f, glassHearing = .95f, glassConcuss = .9f;
    float maxSlowdown = .4f;
};

struct Occlusion {
    float visual = 1.f, hearing = 1.f, concuss = 1.f;
};

struct Exposure {
    std::array<float, ChannelCount> strength{};
};

struct ChannelSample {
    float intensity = 0.f;
    std::uint32_t holdRemaining = 0;
    std::uint32_t recoverRemaining = 0;
};

struct Sample {
    std::array<ChannelSample, ChannelCount> channels{};
};

struct ChannelEnvelope {
    float peak = 0.f;
    Ticks start = 0;
    std::uint32_t hold = 0;
    std::uint32_t recover = 0;
};

struct State {
    std::array<ChannelEnvelope, ChannelCount> channels{};
    std::array<Ticks, ChannelCount> chainCap{};
    std::uint64_t revision = 0;
};

struct ChannelPulse {
    float intensity = 0.f;
    std::uint32_t hold = 0;
    std::uint32_t recover = 0;
};

struct Incoming {
    std::uint32_t session = 0;
    std::uint32_t revision = 0;
    int dimension = 0;
    float tinnitusGain = 0.f;
    bool clear = false;
    bool customTinnitus = false;
    std::array<char, tinnitusEventBytes> tinnitusEvent{};
    std::array<ChannelPulse, ChannelCount> channels{};
};

struct Received {
    State state{};
    std::uint32_t session = 0;
    std::uint32_t revision = 0;
    int dimension = 0;
    float tinnitusGain = 0.f;
    bool customTinnitus = false;
    std::array<char, tinnitusEventBytes> tinnitusEvent{};
};

inline bool finite(float value) { return std::isfinite(value); }
inline float clamp01(float value) { return finite(value) ? std::clamp(value, 0.f, 1.f) : 0.f; }
inline Ticks satAdd(Ticks a, std::uint64_t b) {
    constexpr auto limit = (std::numeric_limits<Ticks>::max)();
    return b > limit - a ? limit : a + b;
}
inline std::uint32_t toTicks(float seconds) {
    if (!finite(seconds) || seconds <= 0.f) return 0;
    float ticks =
        std::clamp(seconds * float(tickPerSecond), 0.f, float((std::numeric_limits<std::uint32_t>::max)()));
    return static_cast<std::uint32_t>(std::lround(ticks));
}

inline float distanceLinear(float distance, float fullRadius, float maxRadius, bool enabled) {
    if (!finite(distance) || distance < 0.f || !finite(maxRadius)) return 0.f;
    maxRadius = std::max(0.f, maxRadius);
    if (distance > maxRadius) return 0.f;
    if (!enabled) return 1.f;
    fullRadius = std::clamp(fullRadius, 0.f, maxRadius);
    if (distance <= fullRadius) return 1.f;
    if (maxRadius <= fullRadius + 1e-6f) return 0.f;
    return std::clamp(1.f - (distance - fullRadius) / (maxRadius - fullRadius), 0.f, 1.f);
}

inline float distanceFactor(float distance, float fullRadius, float maxRadius, bool enabled) {
    return std::pow(distanceLinear(distance, fullRadius, maxRadius, enabled), 1.4f);
}

inline float distanceFactor(Config const& cfg, float distance) {
    return distanceFactor(distance, cfg.fullRadius, cfg.maxRadius, cfg.distance);
}

inline float angleFactor(Config const& cfg, float cosAngle) {
    if (!finite(cosAngle) || !cfg.facing) return 1.f;
    float back = clamp01(cfg.backScale);
    float c = std::clamp(cosAngle, -1.f, 1.f);
    if (c >= .7f) return 1.f;
    if (c <= -.2f) return back;
    return back + (1.f - back) * ((c + .2f) / .9f);
}

inline float smokeFactor(Config const& cfg, float smokeThicknessBlocks) {
    float t = finite(smokeThicknessBlocks) ? std::clamp(smokeThicknessBlocks, 0.f, 1.f) : 0.f;
    float scale = clamp01(cfg.smokeFlashScale);
    return 1.f + (scale - 1.f) * t;
}

inline Exposure evaluate(Config const& cfg, float distance, float cosAngle, Occlusion const& occlusion,
                         float smokeThicknessBlocks) {
    Exposure result;
    if (!finite(distance) || distance < 0.f) return result;
    float visualRadius = cfg.visualRadius > 0.f ? cfg.visualRadius : cfg.maxRadius;
    float hearingRadius = cfg.hearingRadius > 0.f ? cfg.hearingRadius : cfg.maxRadius;
    float visualDistance = distanceFactor(distance, cfg.fullRadius, visualRadius, cfg.distance);
    float hearingDistance = distanceLinear(distance, cfg.fullRadius, hearingRadius, cfg.distance);
    float visual = visualDistance * angleFactor(cfg, cosAngle) * clamp01(occlusion.visual) *
                   smokeFactor(cfg, smokeThicknessBlocks);
    float hearing = std::pow(hearingDistance, .85f) * clamp01(occlusion.hearing);
    float concuss = cfg.concussRadius > 0.f && finite(cfg.concussRadius)
                        ? std::max(0.f, 1.f - distance / cfg.concussRadius) * clamp01(occlusion.concuss)
                        : 0.f;
    result.strength[Visual] = clamp01(visual);
    result.strength[Hearing] = clamp01(hearing);
    result.strength[Concuss] = clamp01(concuss);
    return result;
}

inline Exposure evaluate(Config const& cfg, Point const& origin, Point const& eye, Point const& forward,
                         Occlusion const& occlusion, float smokeThicknessBlocks) {
    // Facing is measured from the target's eye toward the explosion, as in the
    // normative formula: forward · normalize(origin - eye).
    Point toOrigin = origin - eye;
    float distance = length(toOrigin);
    if (!(distance > 1e-6f) || !finite(distance)) return evaluate(cfg, 0.f, 1.f, occlusion, smokeThicknessBlocks);
    float cosine = dot(normalized(forward), normalized(toOrigin));
    return evaluate(cfg, distance, cosine, occlusion, smokeThicknessBlocks);
}

inline float envelopeValue(ChannelEnvelope const& env, Ticks now) {
    if (!(env.peak > 0.f) || !finite(env.peak) || now < env.start) return 0.f;
    Ticks elapsed = now - env.start;
    Ticks hold = env.hold;
    Ticks total = hold + env.recover;
    if (elapsed >= total) return 0.f;
    if (elapsed < hold) return clamp01(env.peak);
    if (!env.recover) return 0.f;
    float p = static_cast<float>(elapsed - hold) / static_cast<float>(env.recover);
    p = std::clamp(p, 0.f, 1.f);
    float smooth = p * p * (3.f - 2.f * p);
    return clamp01(env.peak * (1.f - smooth));
}

inline ChannelSample envelopeSample(ChannelEnvelope const& env, Ticks now) {
    ChannelSample result;
    if (!(env.peak > 0.f) || !finite(env.peak) || now < env.start) return result;
    Ticks elapsed = now - env.start;
    Ticks hold = env.hold;
    Ticks total = hold + env.recover;
    if (elapsed >= total) return result;
    result.intensity = envelopeValue(env, now);
    if (elapsed < hold) {
        result.holdRemaining = static_cast<std::uint32_t>(
            std::min<Ticks>(hold - elapsed, (std::numeric_limits<std::uint32_t>::max)()));
        result.recoverRemaining = env.recover;
    } else {
        result.recoverRemaining = static_cast<std::uint32_t>(
            std::min<Ticks>(total - elapsed, (std::numeric_limits<std::uint32_t>::max)()));
    }
    return result;
}

inline Sample sample(State const& state, Ticks now) {
    Sample result;
    for (unsigned i = 0; i < ChannelCount; ++i)
        result.channels[i] = envelopeSample(state.channels[i], now);
    return result;
}

inline bool active(State const& state, Ticks now) {
    for (auto const& env : state.channels)
        if (envelopeValue(env, now) > 0.f) return true;
    return false;
}

inline void clear(State& state) { state = State{}; }

inline void clearReceived(Received& received) {
    received.state = State{};
    received.session = 0;
    received.revision = 0;
    received.dimension = 0;
    received.tinnitusGain = 0.f;
    received.customTinnitus = false;
    received.tinnitusEvent.fill(0);
}

inline bool apply(State& state, Exposure const& exposure, Config const& cfg, Ticks now) {
    constexpr std::array<float Config::*, ChannelCount> holdFields{&Config::visualHold, &Config::hearingHold,
                                                                   &Config::concussHold};
    constexpr std::array<float Config::*, ChannelCount> recoverFields{
        &Config::visualRecover, &Config::hearingRecover, &Config::concussRecover};
    constexpr std::array<float Config::*, ChannelCount> capFields{&Config::visualCap, &Config::hearingCap,
                                                                  &Config::concussCap};
    bool changed = false;
    for (unsigned i = 0; i < ChannelCount; ++i) {
        float strength = clamp01(exposure.strength[i]);
        if (strength <= 0.f) continue;
        auto& env = state.channels[i];
        bool wasActive = envelopeValue(env, now) > 0.f;
        std::uint32_t capTicks = toTicks(cfg.*(capFields[i]));
        Ticks capDeadline =
            capTicks == 0 ? (std::numeric_limits<Ticks>::max)()
                          : (wasActive && state.chainCap[i] > now ? state.chainCap[i] : satAdd(now, capTicks));
        if (capDeadline <= now) continue;
        std::uint32_t incomingHold = toTicks((cfg.*(holdFields[i])) * strength);
        std::uint32_t incomingRecover = toTicks((cfg.*(recoverFields[i])) * strength);
        if (incomingHold == 0 && incomingRecover == 0) continue;
        ChannelSample old = envelopeSample(env, now);
        Ticks oldEnd = satAdd(now, Ticks(old.holdRemaining) + old.recoverRemaining);
        Ticks proposedEnd = satAdd(now, Ticks(incomingHold) + incomingRecover);
        Ticks newEnd = std::min(capDeadline, std::max(oldEnd, proposedEnd));
        if (newEnd <= now) continue;
        Ticks available = newEnd - now;
        Ticks desiredHold = std::max<Ticks>(old.holdRemaining, incomingHold);
        Ticks newHold = std::min(available, desiredHold);
        std::uint64_t newRecover =
            std::min<Ticks>(available - newHold, (std::numeric_limits<std::uint32_t>::max)());
        float peak = std::max(old.intensity, strength);
        if (peak <= 0.f) continue;
        env.peak = peak;
        env.start = now;
        env.hold = static_cast<std::uint32_t>(newHold);
        env.recover = static_cast<std::uint32_t>(newRecover);
        state.chainCap[i] = capTicks == 0 ? 0 : capDeadline;
        ++state.revision;
        if (state.revision == 0) state.revision = 1;
        changed = true;
    }
    return changed;
}

inline bool accept(Received& received, Incoming const& incoming, Ticks localNowMs) {
    if (incoming.session == 0 || incoming.revision == 0) return false;
    if (incoming.session != received.session) {
        received.session = incoming.session;
        received.revision = 0;
        received.state = State{};
    }
    if (incoming.revision <= received.revision) return false;
    received.revision = incoming.revision;
    received.state = State{};
    received.state.revision = incoming.revision;
    received.dimension = incoming.dimension;
    received.tinnitusGain = std::clamp(finite(incoming.tinnitusGain) ? incoming.tinnitusGain : 0.f, 0.f, 4.f);
    received.customTinnitus = incoming.customTinnitus;
    received.tinnitusEvent =
        incoming.customTinnitus ? incoming.tinnitusEvent : std::array<char, tinnitusEventBytes>{};
    received.tinnitusEvent.back() = '\0';
    if (incoming.clear) {
        received.tinnitusGain = 0.f;
        received.customTinnitus = false;
        received.tinnitusEvent.fill(0);
        return true;
    }
    for (unsigned i = 0; i < ChannelCount; ++i) {
        auto const& pulse = incoming.channels[i];
        float strength = clamp01(pulse.intensity);
        std::uint32_t hold = std::min<std::uint32_t>(pulse.hold, 60'000u);
        std::uint32_t recover = std::min<std::uint32_t>(pulse.recover, 60'000u);
        if (strength <= 0.f || (hold == 0 && recover == 0)) continue;
        received.state.channels[i] = ChannelEnvelope{strength, localNowMs, hold, recover};
    }
    return true;
}

inline float intensity(Received const& received, Channel channel, Ticks localNowMs) {
    return channel < ChannelCount ? envelopeValue(received.state.channels[channel], localNowMs) : 0.f;
}
} // namespace bt::flash
