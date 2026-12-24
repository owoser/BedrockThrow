// SPDX-License-Identifier: GPL-3.0-only
#pragma once

class Vec3 {
  public:
    float x = 0.f, y = 0.f, z = 0.f;
    Vec3() = default;
    Vec3(float xValue, float yValue, float zValue) : x(xValue), y(yValue), z(zValue) {}
};
