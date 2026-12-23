// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <limits>
#include <optional>
#include <string_view>

namespace bt::physics {
struct Vec3 {
    float x = 0.f, y = 0.f, z = 0.f;
};
inline constexpr Vec3 operator+(Vec3 a, Vec3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
inline constexpr Vec3 operator-(Vec3 a, Vec3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
inline constexpr Vec3 operator*(Vec3 a, float s) { return {a.x * s, a.y * s, a.z * s}; }
inline constexpr Vec3 operator/(Vec3 a, float s) { return {a.x / s, a.y / s, a.z / s}; }
inline constexpr Vec3 operator-(Vec3 a) { return {-a.x, -a.y, -a.z}; }
inline constexpr float dot(Vec3 a, Vec3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline float length(Vec3 a) { return std::sqrt(dot(a, a)); }
inline constexpr float horizontal(Vec3 a) { return std::hypot(a.x, a.z); }

inline constexpr float minBounceSpeed = .038f;
inline constexpr float minSlideSpeed = .018f;
inline constexpr float waterSinkSpeed = .085f;

struct Config {
    float gravity = .045f;
    float drag = 0.f;
    float bounce = .24f;
    float friction = .38f;
    float speed = 1.f;
    float waterDrag = .35f;
    float waterBounce = 0.f;
    float materialResponse = 1.f;
    float bounceDecay = .65f;
};

inline Config normalized(Config c) {
    c.gravity = std::clamp(c.gravity, 0.f, 1.f);
    c.drag = std::clamp(c.drag, 0.f, 1.f);
    c.bounce = std::clamp(c.bounce, 0.f, 2.f);
    c.friction = std::clamp(c.friction, 0.f, 1.f);
    c.speed = std::clamp(c.speed, .1f, 4.f);
    c.waterDrag = std::clamp(c.waterDrag, 0.f, 1.f);
    c.waterBounce = std::clamp(c.waterBounce, 0.f, 2.f);
    c.materialResponse = std::clamp(c.materialResponse, 0.f, 2.f);
    c.bounceDecay = std::clamp(c.bounceDecay, 0.f, 1.f);
    return c;
}

enum class Material { Soft, Wood, Hard, Ice, Slime };

inline bool has(std::string_view name, std::string_view key) { return name.find(key) != std::string_view::npos; }

inline Material classify(std::string_view name) {
    if (has(name, "slime")) return Material::Slime;
    if (has(name, "ice")) return Material::Ice;
    if (has(name, "planks") || has(name, "wood") || has(name, "log") || has(name, "stem") || has(name, "bamboo") ||
        has(name, "oak") || has(name, "spruce") || has(name, "birch") || has(name, "jungle") ||
        has(name, "acacia") || has(name, "mangrove") || has(name, "cherry") || has(name, "crimson") ||
        has(name, "warped") || has(name, "fence") || has(name, "door") || has(name, "chest") ||
        has(name, "barrel") || has(name, "crafting_table"))
        return Material::Wood;
    if (has(name, "wool") || has(name, "carpet") || has(name, "mud") || has(name, "clay") || has(name, "dirt") ||
        has(name, "grass") || has(name, "soil") || has(name, "gravel") || has(name, "moss") || has(name, "snow") ||
        has(name, "leaves") || has(name, "sapling") || (has(name, "sand") && !has(name, "sandstone")))
        return Material::Soft;
    return Material::Hard;
}

struct Surface {
    float bounce = 1.f;
    float friction = 1.f;
};

inline Surface surface(std::string_view name, float response = 1.f) {
    float bounce = 1.f, friction = 1.f;
    switch (classify(name)) {
    case Material::Slime:
        bounce = 1.9f;
        friction = 1.35f;
        break;
    case Material::Ice:
        bounce = .86f;
        friction = .12f;
        break;
    case Material::Wood:
        bounce = .78f;
        friction = .95f;
        break;
    case Material::Soft:
        if (has(name, "wool") || has(name, "carpet")) {
            bounce = .22f;
            friction = 1.55f;
        } else if (has(name, "mud") || has(name, "clay")) {
            bounce = .16f;
            friction = 1.7f;
        } else if ((has(name, "sand") && !has(name, "sandstone")) || has(name, "gravel")) {
            bounce = .28f;
            friction = 1.5f;
        } else {
            bounce = .42f;
            friction = 1.35f;
        }
        break;
    case Material::Hard:
        break;
    }
    float strength = std::clamp(response, 0.f, 2.f);
    return {std::clamp(1.f + (bounce - 1.f) * strength, .05f, 3.5f),
            std::clamp(1.f + (friction - 1.f) * strength, .05f, 2.5f)};
}

inline constexpr int axisOf(int face) { return face < 2 ? 1 : face < 4 ? 2 : 0; }
inline constexpr int signOf(int face) { return face % 2 ? 1 : -1; }

inline constexpr float component(Vec3 v, int axis) { return axis == 0 ? v.x : axis == 1 ? v.y : v.z; }
inline constexpr void setComponent(Vec3& v, int axis, float value) {
    if (axis == 0)
        v.x = value;
    else if (axis == 1)
        v.y = value;
    else
        v.z = value;
}

struct BounceState {
    float scale = 1.f;
    unsigned effective = 0;
};

struct Collision {
    Vec3 velocity;
    float impactSpeed = 0.f;
    bool bounced = false;
    bool grounded = false;
    bool resting = false;
};

inline Collision collide(Vec3 velocity, int face, Config const& rawConfig, Surface const& material,
                         BounceState& state, bool submerged = false) {
    Collision result{velocity};
    if (face < 0 || face > 5) return result;
    Config config = normalized(rawConfig);
    int axis = axisOf(face), sign = signOf(face);
    float inward = -component(velocity, axis) * float(sign);
    if (inward < -.00001f) return result;
    result.impactSpeed = std::max(0.f, inward);
    float base = submerged ? config.waterBounce : config.bounce;
    float coefficient = std::max(0.f, base) * material.bounce * std::max(0.f, state.scale);
    // High-bounce profiles must not multiply speed without bound between opposing walls.
    float rebound = std::min(6.f, std::max(0.f, inward) * coefficient);
    float minImpact = std::max(.02f, config.gravity * 1.25f);
    if (coefficient > .0001f && inward >= minImpact && rebound >= minBounceSpeed) {
        setComponent(result.velocity, axis, rebound * float(sign));
        state.scale *= config.bounceDecay;
        ++state.effective;
        result.bounced = true;
    } else {
        setComponent(result.velocity, axis, 0.f);
    }

    float tangent = 1.f - std::clamp(config.friction * material.friction, 0.f, .96f);
    for (int other = 0; other < 3; ++other)
        if (other != axis) setComponent(result.velocity, other, component(result.velocity, other) * tangent);

    result.grounded = face == 1 && !result.bounced;
    if (axis == 1 ? std::abs(result.velocity.x) + std::abs(result.velocity.z) < minSlideSpeed
                  : length(result.velocity) < minSlideSpeed) {
        if (axis == 1) {
            result.velocity.x = 0.f;
            result.velocity.z = 0.f;
        } else if (!result.bounced) {
            result.velocity = {};
        }
    }
    if (result.velocity.y == 0.f && horizontal(result.velocity) < minSlideSpeed) {
        result.velocity.x = 0.f;
        result.velocity.z = 0.f;
        if (result.grounded) result.resting = true;
    }
    return result;
}

inline void dampenWater(Config const& rawConfig, Vec3& velocity) {
    Config config = normalized(rawConfig);
    float wet = 1.f - config.waterDrag;
    velocity.x *= wet;
    velocity.z *= wet;
    if (velocity.y > 0.f) velocity.y *= wet;
    velocity.y = std::max(velocity.y, -waterSinkSpeed);
}

inline void integrate(Config const& rawConfig, Vec3& velocity, bool submerged) {
    Config config = normalized(rawConfig);
    velocity.y -= config.gravity;
    if (config.drag > 0.f) velocity = velocity * (1.f - config.drag);
    if (submerged) dampenWater(config, velocity);
}

inline bool settled(Vec3 const& velocity, bool grounded) {
    return grounded && velocity.y == 0.f && horizontal(velocity) < minSlideSpeed;
}

struct WaterHit {
    float t = 0.f;
    int x = 0, y = 0, z = 0;
    Vec3 point;
};

template <class WaterFn>
inline std::optional<WaterHit> firstWater(Vec3 from, Vec3 to, WaterFn&& water, float inset = .01f) {
    auto cell = [](Vec3 p) {
        return std::array<int, 3>{int(std::floor(p.x)), int(std::floor(p.y)), int(std::floor(p.z))};
    };
    auto start = cell(from);
    if (water(start[0], start[1], start[2])) return WaterHit{0.f, start[0], start[1], start[2], from};
    Vec3 delta = to - from;
    float distance = length(delta);
    if (distance < .00001f) return std::nullopt;

    int current[3]{start[0], start[1], start[2]};
    float p[3]{from.x, from.y, from.z}, d[3]{delta.x, delta.y, delta.z};
    int step[3]{}, next[3]{};
    float tMax[3]{}, tDelta[3]{};
    float infinity = std::numeric_limits<float>::infinity();
    for (int i = 0; i < 3; ++i) {
        if (d[i] > .00001f) {
            step[i] = 1;
            next[i] = current[i] + 1;
            tMax[i] = (float(next[i]) - p[i]) / d[i];
            tDelta[i] = 1.f / d[i];
        } else if (d[i] < -.00001f) {
            step[i] = -1;
            next[i] = current[i];
            tMax[i] = (float(next[i]) - p[i]) / d[i];
            tDelta[i] = -1.f / d[i];
        } else {
            tMax[i] = infinity;
            tDelta[i] = infinity;
        }
        if (tMax[i] < 0.f && tMax[i] > -1e-4f) tMax[i] = 0.f;
    }

    int maxSteps = int(std::ceil((std::abs(delta.x) + std::abs(delta.y) + std::abs(delta.z)) * 2.f)) + 8;
    for (int iteration = 0; iteration < std::min(maxSteps, 512); ++iteration) {
        int axis = 0;
        if (tMax[1] < tMax[axis]) axis = 1;
        if (tMax[2] < tMax[axis]) axis = 2;
        if (!std::isfinite(tMax[axis]) || tMax[axis] > 1.f + 1e-5f) break;
        current[axis] += step[axis];
        float t = std::clamp(tMax[axis], 0.f, 1.f);
        tMax[axis] += tDelta[axis];
        if (water(current[0], current[1], current[2])) {
            float enter = std::min(1.f, t + inset / distance);
            return WaterHit{t, current[0], current[1], current[2], from + delta * enter};
        }
    }
    auto finish = cell(to);
    if (water(finish[0], finish[1], finish[2])) return WaterHit{1.f, finish[0], finish[1], finish[2], to};
    return std::nullopt;
}
} // namespace bt::physics
