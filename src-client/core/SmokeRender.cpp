// SPDX-License-Identifier: GPL-3.0-only
#include "SmokeRender.h"
#include <algorithm>
#include <array>
#include <cmath>

namespace bt::smokeview {
namespace {
constexpr std::uint8_t faceThreshold = 24;
constexpr std::uint8_t insideThreshold = 153;
constexpr std::array<bt::smoke::Voxel, 6> normals{{{1, 0, 0}, {-1, 0, 0}, {0, 1, 0},
                                                   {0, -1, 0}, {0, 0, 1}, {0, 0, -1}}};

std::uint32_t mix(std::uint32_t x) {
    x ^= x >> 16;
    x *= 0x7feb352du;
    x ^= x >> 15;
    x *= 0x846ca68bu;
    x ^= x >> 16;
    return x;
}
std::uint32_t cellHash(bt::smoke::Voxel v, std::uint32_t volume, std::uint32_t salt) {
    std::uint32_t h = mix(std::uint32_t(v.x) ^ salt);
    h = mix(h ^ std::uint32_t(v.y));
    h = mix(h ^ std::uint32_t(v.z));
    return mix(h ^ volume);
}
struct Candidate {
    bt::smoke::Vec3f at{};
    std::uint8_t density = 0;
};
struct Candidates {
    std::vector<Candidate> surface, edge, interior;
    std::uint32_t id = 0;
    std::uint8_t tint = 0;
};

bool inRange(bt::smoke::Vec3f eye, bt::smoke::Volume const& v, float view2) {
    auto box = bt::smoke::bounds(v);
    float size = v.config.cellSize;
    float minX = float(box.min.x) * size, maxX = float(box.max.x + 1) * size;
    float minY = float(box.min.y) * size, maxY = float(box.max.y + 1) * size;
    float minZ = float(box.min.z) * size, maxZ = float(box.max.z + 1) * size;
    bt::smoke::Vec3f near{std::clamp(eye.x, minX, maxX), std::clamp(eye.y, minY, maxY),
                          std::clamp(eye.z, minZ, maxZ)};
    return bt::smoke::dot(near - eye, near - eye) <= view2;
}
} // namespace

std::vector<Sample> sample(std::span<bt::smoke::Volume const> volumes, std::int32_t dimension,
                           bt::smoke::Vec3f eye, SampleOptions const& options) {
    int quality = std::clamp(options.quality, 0, 2);
    std::uint32_t budget = std::clamp(options.budget, 16u, 384u);
    float view = std::max(8.f, options.viewDistance);
    float view2 = view * view;
    std::vector<Candidates> all;
    all.reserve(volumes.size());
    for (auto const& volume : volumes) {
        // Custom pack particles own the visual layer. Keep their authoritative
        // voxels in Replica for thickness/occlusion, but never add a generic
        // white/colored cloud on top (or duplicate a nozzle stream).
        if (volume.dimension != dimension || !volume.active() || volume.customParticle ||
            !bt::smoke::finite(eye) || !inRange(eye, volume, view2))
            continue;
        Candidates list;
        list.id = volume.id;
        list.tint = volume.tint & 3u;
        int densityStride = quality == 1 ? 5 : 3;
        for (auto const& cell : volume.cells) {
            if (cell.deleted()) continue;
            std::uint8_t density = bt::smoke::effectiveDensity(volume, cell);
            if (density < faceThreshold) continue;
            auto center = bt::smoke::cellCenter(cell.voxel, volume.config.cellSize);
            auto toEye = eye - center;
            if (bt::smoke::dot(toEye, toEye) > view2) continue;
            int exposed = 0;
            int best = -1;
            float bestScore = -1.e38f;
            for (int i = 0; i < 6; ++i) {
                auto const& n = normals[i];
                if (bt::smoke::densityAt(volume, cell.voxel + n) >= faceThreshold) continue;
                ++exposed;
                bt::smoke::Vec3f normal{float(n.x), float(n.y), float(n.z)};
                float score = bt::smoke::dot(toEye, normal);
                if (score > bestScore) {
                    bestScore = score;
                    best = i;
                }
            }
            std::uint32_t hash = cellHash(cell.voxel, volume.id, 0x7a51u);
            if (exposed) {
                // Low quality thins the visual samples; every remaining sample
                // still stays inside a real occupied face.
                if (quality == 0 && (hash & 1u)) continue;
                auto const& n = normals[best];
                float reach = volume.config.cellSize * .46f;
                bt::smoke::Vec3f face{center.x + n.x * reach, center.y + n.y * reach, center.z + n.z * reach};
                list.surface.push_back({face, density});
                if (quality > 0 && exposed >= 2) {
                    float inner = volume.config.cellSize * .36f;
                    bt::smoke::Vec3f edge{center.x + n.x * inner, center.y + n.y * inner, center.z + n.z * inner};
                    list.edge.push_back({edge, density});
                }
            } else if (quality > 0 && density >= insideThreshold) {
                std::uint32_t salt = cellHash(cell.voxel, volume.id, 0x91a3u);
                if (salt % std::uint32_t(densityStride) != 0) continue;
                float j = volume.config.cellSize * .07f;
                bt::smoke::Vec3f inside{center.x + (int(salt & 7u) - 4) * j,
                                       center.y + (int((salt >> 3) & 7u) - 4) * j,
                                       center.z + (int((salt >> 6) & 7u) - 4) * j};
                list.interior.push_back({inside, density});
            }
        }
        if (!list.surface.empty() || !list.edge.empty() || !list.interior.empty()) all.push_back(std::move(list));
    }
    std::vector<Sample> out;
    out.reserve(budget);
    if (all.empty()) return out;

    auto takeLayer = [&](auto member, Layer layer, std::uint32_t allowance) -> std::uint32_t {
        std::size_t total = 0;
        for (auto const& list : all) total += (list.*member).size();
        if (!total || !allowance) return 0;
        std::vector<std::uint32_t> shares(all.size(), 0);
        std::uint32_t assigned = 0;
        for (std::size_t i = 0; i < all.size(); ++i) {
            auto n = (all[i].*member).size();
            auto share = std::uint64_t(allowance) * std::uint64_t(n) / std::uint64_t(total);
            shares[i] = std::uint32_t(std::min<std::uint64_t>(share, n));
            assigned += shares[i];
        }
        std::uint32_t left = allowance - std::min(allowance, assigned);
        for (std::size_t round = 0; left && round < all.size() * 4; ++round) {
            bool progressed = false;
            for (std::size_t i = 0; i < all.size() && left; ++i) {
                auto n = (all[i].*member).size();
                if (shares[i] < n) {
                    ++shares[i];
                    --left;
                    progressed = true;
                }
            }
            if (!progressed) break;
        }
        std::uint32_t used = 0;
        for (std::size_t i = 0; i < all.size() && used < allowance; ++i) {
            auto const& candidates = all[i].*member;
            if (candidates.empty() || !shares[i]) continue;
            auto count = std::min<std::uint32_t>(shares[i], std::uint32_t(candidates.size()));
            std::uint64_t salt = std::uint64_t(options.tick) * shares[i] +
                                 std::uint64_t(all[i].id) * 2654435761ull +
                                 std::uint64_t(unsigned(layer)) * 97531ull;
            auto start = std::size_t(salt % candidates.size());
            for (std::uint32_t j = 0; j < count && used < allowance; ++j) {
                auto const& c = candidates[(start + j) % candidates.size()];
                out.push_back({c.at, c.density, all[i].tint, layer, all[i].id});
                ++used;
            }
        }
        return used;
    };

    std::uint32_t remaining = budget;
    std::uint32_t surfaceTarget = quality == 0 ? budget : budget * 60 / 100;
    std::uint32_t edgeTarget = quality == 0 ? 0 : budget * 16 / 100;
    std::uint32_t innerTarget = quality == 0 ? 0 : budget - surfaceTarget - edgeTarget;
    std::uint32_t carry = 0;
    auto want = surfaceTarget + carry;
    auto used = takeLayer(&Candidates::surface, Layer::Surface, std::min(want, remaining));
    remaining -= used;
    carry = want - used;
    if (quality > 0) {
        want = edgeTarget + carry;
        used = takeLayer(&Candidates::edge, Layer::Edge, std::min(want, remaining));
        remaining -= used;
        carry = want - used;
        want = innerTarget + carry;
        used = takeLayer(&Candidates::interior, Layer::Interior, std::min(want, remaining));
        remaining -= used;
    }
    return out;
}
} // namespace bt::smokeview



