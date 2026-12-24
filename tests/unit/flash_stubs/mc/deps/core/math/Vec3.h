// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <cmath>

struct Vec3 {
    float x = 0.f, y = 0.f, z = 0.f;
    constexpr Vec3() = default;
    constexpr Vec3(float xValue, float yValue, float zValue) : x(xValue), y(yValue), z(zValue) {}
    Vec3 operator+(Vec3 const& other) const { return {x + other.x, y + other.y, z + other.z}; }
    Vec3 operator-(Vec3 const& other) const { return {x - other.x, y - other.y, z - other.z}; }
    Vec3 operator*(float scale) const { return {x * scale, y * scale, z * scale}; }
    float length() const { return std::sqrt(x * x + y * y + z * z); }
};
