// SPDX-License-Identifier: GPL-3.0-only
#include "SmokeRender.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <utility>

namespace bt::smokeview {
namespace {
constexpr std::uint8_t faceThreshold = 24;
constexpr std::uint8_t thinThreshold = 128;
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
std::uint32_t spreadBits(std::uint32_t value) {
    value &= 0x3ffu;
    value = (value | (value << 16)) & 0x030000ffu;
    value = (value | (value << 8)) & 0x0300f00fu;
    value = (value | (value << 4)) & 0x030c30c3u;
    value = (value | (value << 2)) & 0x09249249u;
    return value;
}
std::uint32_t spatialOrder(bt::smoke::Voxel v, bt::smoke::Voxel origin) {
    std::uint32_t x = spreadBits(std::uint32_t(v.x - origin.x));
    std::uint32_t y = spreadBits(std::uint32_t(v.y - origin.y));
    std::uint32_t z = spreadBits(std::uint32_t(v.z - origin.z));
    return x | (y << 1) | (z << 2);
}
float unit(std::uint32_t value) { return float(value & 0xffffu) / 65535.f; }
float angle(std::uint32_t value) { return unit(value) * twoPi; }
float clampOffset(float value, float cell) { return std::clamp(value, -cell * .43f, cell * .43f); }
bt::smoke::Vec3f clampInsideCell(bt::smoke::Vec3f center, bt::smoke::Vec3f offset, float cell) {
    return {center.x + clampOffset(offset.x, cell), center.y + clampOffset(offset.y, cell),
            center.z + clampOffset(offset.z, cell)};
}

struct Candidate {
    bt::smoke::Vec3f at{};
    std::uint8_t density = 0;
    Form form = Form::Body;
    std::uint8_t cluster = 0;
    std::uint32_t order = 0;
};
struct Candidates {
    std::vector<Candidate> base, surface, crown, interior, vortex;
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
    float x = 0.f, z = 0.f, lift = .8f;
};
std::array<Lobe, 7> crownLobes(bt::smoke::Volume const& v) {
    // Seven uneven rings produce several large upper billows with visible
    // valleys between them instead of one circular cap.
    static constexpr std::array<float, 7> radii{.60f, .43f, .68f, .36f, .56f, .72f, .29f};
    static constexpr std::array<float, 7> lifts{.84f, .67f, .94f, .58f, 1.02f, .76f, .48f};
    std::array<Lobe, 7> lobes{};
    float rotation = float((v.id % 31u) * 19u) * .071f + float(v.age % 600u) * .004f;
    for (int i = 0; i < 7; ++i) {
        float theta = rotation + float(i) * twoPi / 7.f + .14f * std::sin(float(i * 5 + v.id) * 1.7f);
        float r = radii[size_t(i)];
        lobes[size_t(i)] = {std::cos(theta) * r, std::sin(theta) * r, lifts[size_t(i)]};
    }
    return lobes;
}
std::pair<std::uint8_t, float> crownCluster(bt::smoke::Vec3f center, bt::smoke::Volume const& v, float radius,
                                            std::array<Lobe, 7> const& lobes) {
    if (radius <= v.config.cellSize * 1.25f) return {0, 1.f};
    float dx = (center.x - v.source.x) / radius;
    float dz = (center.z - v.source.z) / radius;
    float best = -1.f;
    std::uint8_t cluster = 0;
    for (std::size_t i = 0; i < lobes.size(); ++i) {
        float score = 1.f - std::hypot(dx - lobes[i].x, dz - lobes[i].z) / .48f;
        if (score > best) {
            best = score;
            cluster = static_cast<std::uint8_t>(i);
        }
    }
    return {cluster, best};
}

} // namespace

float emissionChance(Sample const& sample) {
    if (sample.density <= faceThreshold) return 0.f;
    float n = std::clamp(float(sample.density - faceThreshold) / float(255 - faceThreshold), 0.f, 1.f);
    switch (sample.form) {
    case Form::Body: return .50f * std::pow(n, .72f);
    case Form::Root: return .56f * std::pow(n, .72f);
    case Form::Crown: return .36f * std::pow(n, .72f);
    case Form::Core: return .34f * std::pow(n, .72f);
    case Form::Wisp: return .14f * std::pow(n, .65f);
    case Form::Thin: return .44f * std::pow(n, .72f);
    case Form::Vortex: return .52f * (.25f + .75f * n);
    }
    return 0.f;
}

bool shouldEmit(Sample const& sample, std::uint32_t tick, std::uint32_t lane) {
    float chance = emissionChance(sample) * sample.coverage;
    if (chance >= .9995f) return true;
    if (chance <= 0.f) return false;
    std::uint32_t h = mix(sample.volumeId ^ (tick * 0x9e3779b9u));
    h = mix(h ^ (lane * 0x85ebca6bu));
    h = mix(h ^ (std::uint32_t(sample.form) * 0xc2b2ae35u));
    return unit(h) < chance;
}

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

        for (auto const& cellRecord : volume.cells) {
            if (cellRecord.deleted()) continue;
            std::uint8_t density = bt::smoke::effectiveDensity(volume, cellRecord);
            if (density <= faceThreshold) continue;
            auto center = bt::smoke::cellCenter(cellRecord.voxel, cell);
            auto toEye = eye - center;
            if (bt::smoke::dot(toEye, toEye) > view2) continue;

            std::uint32_t exposedMask = 0;
            int exposed = 0;
            float awayX = 0.f, awayY = 0.f, awayZ = 0.f;
            int openings = 0;
            // Delayed growth and terrain boundaries are not projectile holes.
            // A partial wake has no empty cells. Use its actual density drop
            // to push the rim back, then release it as the replica refills.
            auto displaced = [](bt::smoke::Cell const& c) {
                return !c.detached() && (c.holdTicks ||
                    (c.regrowRemaining && int(c.density) * 5 < int(c.regrowTarget) * 4));
            };
            bool inWake = displaced(cellRecord);
            for (int i = 0; i < 6; ++i) {
                auto const& normal = normals[size_t(i)];
                auto const* neighbour = volume.findCell(cellRecord.voxel + normal);
                if (!neighbour || bt::smoke::effectiveDensity(volume, *neighbour) <= faceThreshold) {
                    ++exposed;
                    exposedMask |= 1u << i;
                }
                if (!neighbour || neighbour->deleted() || inWake || !displaced(*neighbour)) continue;
                awayX -= float(normal.x);
                awayY -= float(normal.y);
                awayZ -= float(normal.z);
                ++openings;
            }
            if (openings) {
                // A carved cell contributes nothing. The dense cell beside the
                // opening only emits a tiny rim curl pushed back into itself,
                // so a bullet or player-sized tunnel stays visibly open.
                std::uint32_t seed = cellHash(cellRecord.voxel, volume.id, 0x7a51u);
                float phase = angle(seed);
                float awayLen = std::sqrt(awayX * awayX + awayY * awayY + awayZ * awayZ);
                if (awayLen < .05f) {
                    awayX = std::cos(phase);
                    awayY = .15f;
                    awayZ = std::sin(phase);
                    awayLen = 1.05f;
                }
                float inv = 1.f / awayLen;
                bt::smoke::Vec3f offset{
                    cell * (awayX * inv * .22f + .025f * std::cos(phase)),
                    cell * (awayY * inv * .18f + .020f * std::sin(phase * 1.3f)),
                    cell * (awayZ * inv * .22f + .025f * std::sin(phase * .7f)),
                };
                list.vortex.push_back({clampInsideCell(center, offset, cell), density, Form::Vortex, 0,
                                       spatialOrder(cellRecord.voxel, box.min)});
                continue;
            }

            float heightT = std::clamp((center.y - minY) / height, 0.f, 1.f);
            bool topExposed = (exposedMask & (1u << 2)) != 0;
            bool baseBand = heightT <= .22f;
            bool disturbed = cellRecord.holdTicks || cellRecord.regrowRemaining || cellRecord.detached();
            bool thin = density < thinThreshold || disturbed;
            bool upper = topExposed || (heightT >= .58f && exposed >= 2);
            auto clusterResult = upper ? crownCluster(center, volume, radius, lobes)
                                       : std::pair<std::uint8_t, float>{0, -1.f};
            std::uint8_t cluster = clusterResult.first;
            float lobe = clusterResult.second;
            bool clustered = radius <= cell * 1.25f || lobe >= .15f;
            bool crownChosen = quality > 0 && upper && clustered;
            bool gatedTop = topExposed && heightT >= .68f && !clustered && exposed < 3;
            std::uint32_t seed = cellHash(cellRecord.voxel, volume.id, 0x7a51u);
            float phase = angle(seed);
            float swirl = phase + float(phaseTick) * .11f + heightT * 2.3f;
            std::uint32_t order = spatialOrder(cellRecord.voxel, box.min);

            if (inWake) {
                // A wake only displaces part of a cell's contents. Keep a
                // short trailing wisp instead of painting a full billboard.
                list.vortex.push_back({center, density, Form::Wisp, 0, order});
            } else if (exposed && !gatedTop) {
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
                float faceReach = cell * (baseBand ? .17f : .22f);
                bt::smoke::Vec3f offset{
                    float(face.x) * faceReach + cell * (.10f * std::cos(swirl * .83f + phase)),
                    float(face.y) * faceReach + cell * (.08f * std::sin(swirl * 1.17f)),
                    float(face.z) * faceReach + cell * (.10f * std::sin(swirl * .91f + phase * .47f)),
                };
                if (topExposed) offset.y += cell * (.06f + .03f * std::sin(swirl * .71f));
                bt::smoke::Vec3f body = clampInsideCell(center, offset, cell);
                if (baseBand) {
                    bt::smoke::Vec3f ground{
                        offset.x * .68f + cell * .06f * std::sin(swirl * 1.31f),
                        offset.y * .34f + cell * (.12f + .18f * std::sin(swirl)),
                        offset.z * .68f + cell * .06f * std::cos(swirl * 1.09f),
                    };
                    list.base.push_back({clampInsideCell(center, ground, cell), density,
                                         thin ? Form::Thin : Form::Root, cluster, order});
                } else if (crownChosen) {
                    // A cell belongs to one visual family. Producing both a body
                    // and a crown billboard at the same anchor created the old
                    // duplicated bright spots.
                    auto const& lobeCenter = lobes[cluster];
                    bt::smoke::Vec3f target{volume.source.x + lobeCenter.x * radius,
                                            minY + lobeCenter.lift * height,
                                            volume.source.z + lobeCenter.z * radius};
                    float crownPhase = phase * 1.37f + float(phaseTick) * .16f + heightT * 3.1f;
                    bt::smoke::Vec3f crownOffset{
                        (target.x - center.x) * .16f +
                            cell * (.18f * std::cos(crownPhase) + .06f * std::sin(phase * .7f)),
                        (target.y - center.y) * .10f +
                            cell * (.10f + .20f * (0.5f + 0.5f * std::sin(crownPhase * 1.13f))),
                        (target.z - center.z) * .16f +
                            cell * (.18f * std::sin(crownPhase * .91f) + .06f * std::cos(phase * 1.1f)),
                    };
                    list.crown.push_back(
                        {clampInsideCell(center, crownOffset, cell), density, thin ? Form::Thin : Form::Crown, cluster, order});
                } else {
                    list.surface.push_back({body, density, thin ? Form::Thin : Form::Body, cluster, order});
                }
            } else if (quality > 0 && !gatedTop) {
                std::uint32_t salt = cellHash(cellRecord.voxel, volume.id, 0x91a3u);
                if (salt % std::uint32_t(densityStride) != 0) continue;
                float innerPhase = angle(salt);
                float drift = innerPhase + float(phaseTick) * .075f + heightT * 1.7f;
                bt::smoke::Vec3f offset{
                    cell * .27f * std::sin(drift * .87f),
                    cell * .23f * std::cos(drift * .73f + innerPhase),
                    cell * .27f * std::cos(drift * 1.03f),
                };
                Form innerForm = (salt & 12u) == 0 ? Form::Wisp : Form::Core;
                list.interior.push_back(
                    {clampInsideCell(center, offset, cell), density, innerForm, 0, order});
            }
        }
        auto sortSpatial = [](std::vector<Candidate>& pool) {
            std::stable_sort(pool.begin(), pool.end(), [](Candidate const& a, Candidate const& b) {
                if (a.order != b.order) return a.order < b.order;
                if (a.form != b.form) return a.form < b.form;
                return a.cluster < b.cluster;
            });
        };
        sortSpatial(list.base);
        sortSpatial(list.surface);
        sortSpatial(list.crown);
        sortSpatial(list.interior);
        sortSpatial(list.vortex);
        if (!list.base.empty() || !list.surface.empty() || !list.crown.empty() || !list.interior.empty() ||
            !list.vortex.empty())
            all.push_back(std::move(list));
    }

    std::vector<Sample> out;
    out.reserve(budget);
    if (all.empty()) return out;

    auto hasLayer = [&](auto member) {
        std::size_t total = 0;
        for (auto const& list : all) total += (list.*member).size();
        return total;
    };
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
                // Share a fixed global cap. Use a larger fraction of lanes
                // when quality or multiple clouds reduce each cloud's budget.
                float coverage = std::clamp(144.f * float(all.size()) / float(budget), 1.f, 1.95f);
                out.push_back({candidate.at, candidate.density, all[i].tint, layer, all[i].id, candidate.form,
                               coverage});
                ++used;
            }
        }
        return used;
    };

    bool hasVortex = hasLayer(&Candidates::vortex) != 0;
    struct Pool {
        std::vector<Candidate> Candidates::*member;
        Layer layer;
        std::uint32_t weight;
        std::uint32_t capacity;
        std::uint32_t allowance = 0;
    };
    auto weight = [&](std::vector<Candidate> Candidates::*member, std::uint32_t baseWeight) {
        return hasLayer(member) ? baseWeight : 0u;
    };
    std::array<Pool, 5> pools{{
        {&Candidates::base, Layer::Surface,
         weight(&Candidates::base, quality == 0 ? 34u : (hasVortex ? 18u : 22u)),
         std::uint32_t(hasLayer(&Candidates::base)), 0},
        {&Candidates::surface, Layer::Surface,
         weight(&Candidates::surface, quality == 0 ? (hasVortex ? 52u : 66u) : (hasVortex ? 26u : 29u)),
         std::uint32_t(hasLayer(&Candidates::surface)), 0},
        {&Candidates::crown, Layer::Edge,
         weight(&Candidates::crown, quality == 0 ? 0u : (hasVortex ? 20u : 23u)),
         std::uint32_t(hasLayer(&Candidates::crown)), 0},
        {&Candidates::vortex, Layer::Surface,
         hasVortex ? 12u : 0u,
         std::uint32_t(hasLayer(&Candidates::vortex)), 0},
        {&Candidates::interior, Layer::Interior,
         quality == 0 ? 0u : weight(&Candidates::interior, hasVortex ? 24u : 26u),
         std::uint32_t(hasLayer(&Candidates::interior)), 0},
    }};
    // Allocate against only the layers that actually exist for this view. This
    // keeps a low-density cloud's thin surface visible instead of losing the
    // crown/interior budget when those forms were intentionally skipped.
    std::uint32_t unassigned = budget;
    while (unassigned) {
        int best = -1;
        for (int i = 0; i < int(pools.size()); ++i) {
            auto const& pool = pools[size_t(i)];
            if (!pool.weight || pool.allowance >= pool.capacity) continue;
            if (best < 0 || std::uint64_t(pool.allowance + 1) * pools[size_t(best)].weight <
                                std::uint64_t(pools[size_t(best)].allowance + 1) * pool.weight)
                best = i;
        }
        if (best < 0) break;
        ++pools[size_t(best)].allowance;
        --unassigned;
    }
    for (auto const& pool : pools)
        if (pool.allowance) (void)takeLayer(pool.member, pool.layer, pool.allowance);
    return out;
}
} // namespace bt::smokeview
