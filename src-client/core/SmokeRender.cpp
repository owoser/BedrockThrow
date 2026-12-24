// SPDX-License-Identifier: GPL-3.0-only
#include "SmokeRender.h"
#include <algorithm>
#include <array>
#include <cmath>

namespace bt::smokeview {
namespace {
constexpr std::uint8_t faceThreshold = 24;
constexpr std::uint8_t insideThreshold = 153;
constexpr float twoPi = 6.28318530718f;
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
float unit(std::uint32_t value) { return float(value & 0xffffu) / 65535.f; }
float angle(std::uint32_t value) { return unit(value) * twoPi; }
float clampOffset(float value, float cell) { return std::clamp(value, -cell * .43f, cell * .43f); }

struct Candidate {
    bt::smoke::Vec3f at{};
    std::uint8_t density = 0;
};
struct Candidates {
    std::vector<Candidate> base, surface, crown, interior;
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

struct Lobe {
    float x = 0.f, z = 0.f;
};
std::array<Lobe, 5> crownLobes(bt::smoke::Volume const& v) {
    std::array<Lobe, 5> lobes{};
    float rotation = float((v.id % 31u) * 19u) * .071f + float(v.age % 600u) * .004f;
    for (int i = 0; i < 5; ++i) {
        float theta = rotation + float(i) * twoPi / 5.f;
        lobes[size_t(i)] = {std::cos(theta) * .60f, std::sin(theta) * .60f};
    }
    return lobes;
}
float crownLobeScore(bt::smoke::Vec3f center, bt::smoke::Volume const& v, float radius,
                     std::array<Lobe, 5> const& lobes) {
    if (radius <= v.config.cellSize * 1.25f) return 1.f;
    float dx = (center.x - v.source.x) / radius;
    float dz = (center.z - v.source.z) / radius;
    float best = -1.f;
    for (auto const& lobe : lobes)
        best = std::max(best, 1.f - std::hypot(dx - lobe.x, dz - lobe.z) / .36f);
    return best;
}
} // namespace

std::vector<Sample> sample(std::span<bt::smoke::Volume const> volumes, std::int32_t dimension,
                           bt::smoke::Vec3f eye, SampleOptions const& options) {
    int quality = std::clamp(options.quality, 0, 2);
    std::uint32_t budget = std::clamp(options.budget, 16u, 384u);
    float view = std::max(8.f, options.viewDistance);
    float view2 = view * view;
    std::uint32_t phaseTick = options.tick % 4096u;
    std::vector<Candidates> all;
    all.reserve(volumes.size());

    for (auto const& volume : volumes) {
        // Custom pack particles own the visual layer. Keep their authoritative
        // voxels in Replica for thickness/occlusion, but never add a generic
        // white/colored cloud on top (or duplicate a nozzle stream).
        if (volume.dimension != dimension || !volume.active() || volume.customParticle ||
            !bt::smoke::finite(eye) || !inRange(eye, volume, view2))
            continue;

        auto box = bt::smoke::bounds(volume);
        float cell = volume.config.cellSize;
        float minY = float(box.min.y) * cell;
        float maxY = float(box.max.y + 1) * cell;
        float minX = float(box.min.x) * cell;
        float maxX = float(box.max.x + 1) * cell;
        float minZ = float(box.min.z) * cell;
        float maxZ = float(box.max.z + 1) * cell;
        float height = std::max(cell, maxY - minY);
        float radius = std::max(cell, .5f * std::max(maxX - minX, maxZ - minZ));
        auto lobes = crownLobes(volume);
        int densityStride = quality == 1 ? 4 : 2;

        Candidates list;
        list.id = volume.id;
        list.tint = volume.tint & 3u;
        std::vector<Candidate> crownFallback;

        for (auto const& cellRecord : volume.cells) {
            if (cellRecord.deleted()) continue;
            std::uint8_t density = bt::smoke::effectiveDensity(volume, cellRecord);
            if (density < faceThreshold) continue;
            auto center = bt::smoke::cellCenter(cellRecord.voxel, cell);
            auto toEye = eye - center;
            if (bt::smoke::dot(toEye, toEye) > view2) continue;

            std::uint32_t exposedMask = 0;
            int exposed = 0;
            for (int i = 0; i < 6; ++i) {
                if (bt::smoke::densityAt(volume, cellRecord.voxel + normals[size_t(i)]) < faceThreshold) {
                    exposedMask |= 1u << i;
                    ++exposed;
                }
            }
            float heightT = std::clamp((center.y - minY) / height, 0.f, 1.f);
            bool topExposed = (exposedMask & (1u << 2)) != 0;
            bool baseBand = heightT <= .38f;
            bool upper = topExposed || (heightT >= .58f && exposed >= 2);
            float lobe = upper ? crownLobeScore(center, volume, radius, lobes) : -1.f;
            bool clustered = radius <= cell * 1.25f || lobe >= .18f;
            bool gatedTop = topExposed && heightT >= .68f && !clustered;
            std::uint32_t seed = cellHash(cellRecord.voxel, volume.id, 0x7a51u);
            float phase = angle(seed);
            float swirl = phase + float(phaseTick) * .11f + heightT * 2.3f;

            if (exposed && !gatedTop) {
                int bestFace = -1;
                float bestScore = -1.e38f;
                for (int i = 0; i < 6; ++i) {
                    if (!(exposedMask & (1u << i))) continue;
                    auto const& n = normals[size_t(i)];
                    bt::smoke::Vec3f normal{float(n.x), float(n.y), float(n.z)};
                    float score = bt::smoke::dot(toEye, normal);
                    if (score > bestScore) {
                        bestScore = score;
                        bestFace = i;
                    }
                }
                auto const& face = normals[size_t(bestFace)];
                float faceReach = cell * (baseBand ? .18f : .24f);
                bt::smoke::Vec3f offset{
                    float(face.x) * faceReach + cell * (.11f * std::cos(swirl * .83f + phase)),
                    float(face.y) * faceReach + cell * (.09f * std::sin(swirl * 1.17f)),
                    float(face.z) * faceReach + cell * (.11f * std::sin(swirl * .91f + phase * .47f)),
                };
                if (topExposed) offset.y += cell * (.075f + .035f * std::sin(swirl * .71f));
                offset.x = clampOffset(offset.x, cell);
                offset.y = clampOffset(offset.y, cell);
                offset.z = clampOffset(offset.z, cell);
                Candidate bodyAnchor{{center.x + offset.x, center.y + offset.y, center.z + offset.z}, density};
                list.surface.push_back(bodyAnchor);
                if (baseBand) {
                    bt::smoke::Vec3f ground{
                        center.x + clampOffset(offset.x * .72f + cell * .07f * std::sin(swirl * 1.31f), cell),
                        center.y + clampOffset(offset.y * .55f - cell * .045f, cell),
                        center.z + clampOffset(offset.z * .72f + cell * .07f * std::cos(swirl * 1.09f), cell),
                    };
                    list.base.push_back({ground, density});
                }

                if (upper) {
                    float crownPhase = phase * 1.37f + float(phaseTick) * .16f + heightT * 3.1f;
                    bt::smoke::Vec3f crown{
                        center.x + clampOffset(cell * (.27f * std::cos(crownPhase) + .08f * std::sin(phase * .7f)), cell),
                        center.y + clampOffset(cell * (.10f + .33f * (0.5f + 0.5f * std::sin(crownPhase * 1.13f))), cell),
                        center.z + clampOffset(cell * (.27f * std::sin(crownPhase * .91f) + .08f * std::cos(phase * 1.1f)), cell),
                    };
                    Candidate billow{crown, density};
                    crownFallback.push_back(billow);
                    if (clustered) list.crown.push_back(billow);
                }
            } else if (quality > 0 && density >= insideThreshold) {
                std::uint32_t salt = cellHash(cellRecord.voxel, volume.id, 0x91a3u);
                if (salt % std::uint32_t(densityStride) != 0) continue;
                float innerPhase = angle(salt);
                float drift = innerPhase + float(phaseTick) * .075f + heightT * 1.7f;
                bt::smoke::Vec3f inside{
                    center.x + clampOffset(cell * .33f * std::sin(drift * .87f), cell),
                    center.y + clampOffset(cell * .28f * std::cos(drift * .73f + innerPhase), cell),
                    center.z + clampOffset(cell * .33f * std::cos(drift * 1.03f), cell),
                };
                list.interior.push_back({inside, density});
            }
        }
        if (list.crown.empty()) list.crown = std::move(crownFallback);
        if (!list.base.empty() || !list.surface.empty() || !list.crown.empty() || !list.interior.empty())
            all.push_back(std::move(list));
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
            std::uint64_t salt = std::uint64_t(phaseTick) * (shares[i] * 2u + 1u) +
                                 std::uint64_t(all[i].id) * 2654435761ull +
                                 std::uint64_t(unsigned(layer)) * 97531ull;
            auto start = std::size_t(salt % candidates.size());
            for (std::uint32_t j = 0; j < count && used < allowance; ++j) {
                auto offset = std::size_t((std::uint64_t(j) * candidates.size()) / count);
                auto const& candidate = candidates[(start + offset) % candidates.size()];
                out.push_back({candidate.at, candidate.density, all[i].tint, layer, all[i].id});
                ++used;
            }
        }
        return used;
    };

    std::uint32_t remaining = budget;
    std::uint32_t carry = 0;
    auto consume = [&](auto member, Layer layer, std::uint32_t target) {
        std::uint32_t want = target + carry;
        std::uint32_t used = takeLayer(member, layer, std::min(want, remaining));
        remaining -= used;
        carry = want - used;
    };

    if (quality == 0) {
        std::uint32_t groundTarget = budget * 55 / 100;
        consume(&Candidates::base, Layer::Surface, groundTarget);
        consume(&Candidates::surface, Layer::Surface, budget - groundTarget);
    } else {
        std::uint32_t groundTarget = budget * 29 / 100;
        std::uint32_t bodyTarget = budget * 19 / 100;
        std::uint32_t crownTarget = budget * 28 / 100;
        std::uint32_t innerTarget = budget - groundTarget - bodyTarget - crownTarget;
        consume(&Candidates::base, Layer::Surface, groundTarget);
        consume(&Candidates::surface, Layer::Surface, bodyTarget);
        consume(&Candidates::crown, Layer::Edge, crownTarget);
        consume(&Candidates::interior, Layer::Interior, innerTarget);
    }
    return out;
}
} // namespace bt::smokeview
