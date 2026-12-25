// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <vector>

namespace bt::visibility {
struct Point {
    float x = 0.f, y = 0.f, z = 0.f;
};

inline bool finite(Point p) noexcept {
    return std::isfinite(p.x) && std::isfinite(p.y) && std::isfinite(p.z);
}

struct Box {
    Point min{}, max{};
};

using Boxes = std::vector<Box>;

inline bool valid(Box const& box) noexcept {
    return finite(box.min) && finite(box.max) && box.min.x <= box.max.x && box.min.y <= box.max.y &&
           box.min.z <= box.max.z;
}

// Eight AABB corners followed by the center. A target counts as fully hidden
// only when every sample is occluded, so an exposed corner or face stays visible.
inline std::array<Point, 9> samplePoints(Box const& box) noexcept {
    Point const min = box.min;
    Point const max = box.max;
    return {{
        {min.x, min.y, min.z},
        {max.x, min.y, min.z},
        {min.x, max.y, min.z},
        {max.x, max.y, min.z},
        {min.x, min.y, max.z},
        {max.x, min.y, max.z},
        {min.x, max.y, max.z},
        {max.x, max.y, max.z},
        {(min.x + max.x) * .5f, (min.y + max.y) * .5f, (min.z + max.z) * .5f},
    }};
}

// Slab test for the closed segment [from, to] against an optionally expanded box.
inline bool segmentIntersectsBox(Point from, Point to, Box const& box, float epsilon = 1.e-4f) noexcept {
    if (!valid(box) || !finite(from) || !finite(to)) return false;
    float const origin[3] = {from.x, from.y, from.z};
    float const delta[3] = {to.x - from.x, to.y - from.y, to.z - from.z};
    float const low[3] = {box.min.x - epsilon, box.min.y - epsilon, box.min.z - epsilon};
    float const high[3] = {box.max.x + epsilon, box.max.y + epsilon, box.max.z + epsilon};
    float tMin = 0.f, tMax = 1.f;
    for (int axis = 0; axis < 3; ++axis) {
        if (std::abs(delta[axis]) <= 1.e-9f) {
            if (origin[axis] < low[axis] || origin[axis] > high[axis]) return false;
            continue;
        }
        float t0 = (low[axis] - origin[axis]) / delta[axis];
        float t1 = (high[axis] - origin[axis]) / delta[axis];
        if (t0 > t1) std::swap(t0, t1);
        tMin = std::max(tMin, t0);
        tMax = std::min(tMax, t1);
        if (tMin > tMax) return false;
    }
    return true;
}

// Per-volume occlusion threshold matches the smoke perception selector.
inline float occlusionThreshold(std::uint16_t occlusionMilli) noexcept {
    if (occlusionMilli >= 250 && occlusionMilli <= 8000)
        return std::clamp(static_cast<float>(occlusionMilli) * .001f, .25f, 8.f);
    return 1.f;
}

// Mirrors the perception overlap ratio for cover volumes: the union thickness
// caps the summed per-volume load so overlapping clouds cannot exceed 1.
inline float smokeCoverLoad(float unionThickness, float coverThicknessSum, float normalizedSum) noexcept {
    if (!(unionThickness > 0.f) || !(coverThicknessSum > 0.f) || !(normalizedSum > 0.f)) return 0.f;
    if (!std::isfinite(unionThickness) || !std::isfinite(coverThicknessSum) || !std::isfinite(normalizedSum))
        return 0.f;
    float const overlap = std::clamp(unionThickness / coverThicknessSum, 0.f, 1.f);
    return std::clamp(normalizedSum * overlap, 0.f, 1.f);
}

template <class RayOccluded>
bool fullyOccluded(Box const& target, Point eye, RayOccluded&& rayOccluded) {
    if (!valid(target) || !finite(eye)) return false;
    for (auto const& sample : samplePoints(target)) {
        if (!rayOccluded(eye, sample)) return false;
    }
    return true;
}
} // namespace bt::visibility