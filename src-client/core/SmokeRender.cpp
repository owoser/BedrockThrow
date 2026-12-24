// SPDX-License-Identifier: GPL-3.0-only
#include "SmokeRender.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <utility>

namespace bt::smokeview {
namespace {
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
    float gain = 1.f;
};

struct Clearance {
    float weight = 0.f;
    float x = 0.f, y = 0.f, z = 0.f;
};

struct ClearanceNeighbor {
    std::int8_t x, y, z;
    float falloff;
    float nx, ny, nz;
};

// Precomputed offsets inside the 2.3-cell clearance radius. Values combine the
// distance falloff and normalized push direction so per-tick work is only a
// compact lookup/accumulate pass with no sqrt or temporary hash inserts.
constexpr std::array<ClearanceNeighbor, 56> clearanceNeighbors{{
    {-2, -1, 0, .12262f, -.10968f, -.05484f, .00000f},
    {-2, 0, -1, .12262f, -.10968f, .00000f, -.05484f},
    {-2, 0, 0, .28000f, -.28000f, .00000f, .00000f},
    {-2, 0, 1, .12262f, -.10968f, .00000f, .05484f},
    {-2, 1, 0, .12262f, -.10968f, .05484f, .00000f},
    {-1, -2, 0, .12262f, -.05484f, -.10968f, .00000f},
    {-1, -1, -1, .47292f, -.27304f, -.27304f, -.27304f},
    {-1, -1, 0, .69338f, -.49029f, -.49029f, .00000f},
    {-1, -1, 1, .47292f, -.27304f, -.27304f, .27304f},
    {-1, 0, -2, .12262f, -.05484f, .00000f, -.10968f},
    {-1, 0, -1, .69338f, -.49029f, .00000f, -.49029f},
    {-1, 0, 0, 1.00000f, -1.00000f, .00000f, .00000f},
    {-1, 0, 1, .69338f, -.49029f, .00000f, .49029f},
    {-1, 0, 2, .12262f, -.05484f, .00000f, .10968f},
    {-1, 1, -1, .47292f, -.27304f, .27304f, -.27304f},
    {-1, 1, 0, .69338f, -.49029f, .49029f, .00000f},
    {-1, 1, 1, .47292f, -.27304f, .27304f, .27304f},
    {-1, 2, 0, .12262f, -.05484f, .10968f, .00000f},
    {0, -2, -1, .12262f, .00000f, -.10968f, -.05484f},
    {0, -2, 0, .28000f, .00000f, -.28000f, .00000f},
    {0, -2, 1, .12262f, .00000f, -.10968f, .05484f},
    {0, -1, -2, .12262f, .00000f, -.05484f, -.10968f},
    {0, -1, -1, .69338f, .00000f, -.49029f, -.49029f},
    {0, -1, 0, 1.00000f, .00000f, -1.00000f, .00000f},
    {0, -1, 1, .69338f, .00000f, -.49029f, .49029f},
    {0, -1, 2, .12262f, .00000f, -.05484f, .10968f},
    {0, 0, -2, .28000f, .00000f, .00000f, -.28000f},
    {0, 0, -1, 1.00000f, .00000f, .00000f, -1.00000f},
    {0, 0, 1, 1.00000f, .00000f, .00000f, 1.00000f},
    {0, 0, 2, .28000f, .00000f, .00000f, .28000f},
    {0, 1, -2, .12262f, .00000f, .05484f, -.10968f},
    {0, 1, -1, .69338f, .00000f, .49029f, -.49029f},
    {0, 1, 0, 1.00000f, .00000f, 1.00000f, .00000f},
    {0, 1, 1, .69338f, .00000f, .49029f, .49029f},
    {0, 1, 2, .12262f, .00000f, .05484f, .10968f},
    {0, 2, -1, .12262f, .00000f, .10968f, -.05484f},
    {0, 2, 0, .28000f, .00000f, .28000f, .00000f},
    {0, 2, 1, .12262f, .00000f, .10968f, .05484f},
    {1, -2, 0, .12262f, .05484f, -.10968f, .00000f},
    {1, -1, -1, .47292f, .27304f, -.27304f, -.27304f},
    {1, -1, 0, .69338f, .49029f, -.49029f, .00000f},
    {1, -1, 1, .47292f, .27304f, -.27304f, .27304f},
    {1, 0, -2, .12262f, .05484f, .00000f, -.10968f},
    {1, 0, -1, .69338f, .49029f, .00000f, -.49029f},
    {1, 0, 0, 1.00000f, 1.00000f, .00000f, .00000f},
    {1, 0, 1, .69338f, .49029f, .00000f, .49029f},
    {1, 0, 2, .12262f, .05484f, .00000f, .10968f},
    {1, 1, -1, .47292f, .27304f, .27304f, -.27304f},
    {1, 1, 0, .69338f, .49029f, .49029f, .00000f},
    {1, 1, 1, .47292f, .27304f, .27304f, .27304f},
    {1, 2, 0, .12262f, .05484f, .10968f, .00000f},
    {2, -1, 0, .12262f, .10968f, -.05484f, .00000f},
    {2, 0, -1, .12262f, .10968f, .00000f, -.05484f},
    {2, 0, 0, .28000f, .28000f, .00000f, .00000f},
    {2, 0, 1, .12262f, .10968f, .00000f, .05484f},
    {2, 1, 0, .12262f, .10968f, .05484f, .00000f},
}};

float firstSmooth(float value) { return value * value * (3.f - 2.f * value); }

float openingStrength(bt::smoke::Cell const& cell) {
    if (cell.deleted() || cell.detached()) return 0.f;
    std::uint8_t const target = cell.regrowTarget;
    if (!target) return 0.f;
    // regrowStart == 0 is a legal full carve, not an absent field. Do not
    // substitute the current (interpolating) density here.
    std::uint8_t const start = std::min(cell.regrowStart, target);
    if (start >= target) return 0.f;
    float const deficit = float(target - start) / float(target);
    float const severity = std::clamp(deficit / .28f, 0.f, 1.f);
    if (cell.holdTicks) return severity;
    if (!cell.regrowRemaining || !cell.regrowTotal) return 0.f;
    float const remaining = float(cell.regrowRemaining) / float(cell.regrowTotal);
    float const progress = std::clamp(1.f - remaining, 0.f, 1.f);
    // Keep the opening clear through the first part of refill, then ease back
    // to normal coverage instead of dropping and popping at the final tick.
    float const fade = 1.f - firstSmooth(std::clamp((progress - .48f) / .52f, 0.f, 1.f));
    return severity * fade;
}

struct ClearanceField {
    std::vector<Clearance> byCell;
    std::vector<std::uint8_t> grid;
    bt::smoke::Voxel origin{};
    int sizeX = 0, sizeY = 0, sizeZ = 0;

    bool empty() const { return byCell.empty() && grid.empty(); }

    Clearance at(bt::smoke::Voxel voxel, std::size_t cellIndex) const {
        if (grid.empty()) return byCell.empty() ? Clearance{} : byCell[cellIndex];
        Clearance out;
        int const lx = voxel.x - origin.x;
        int const ly = voxel.y - origin.y;
        int const lz = voxel.z - origin.z;
        for (auto const& offset : clearanceNeighbors) {
            // Search for an opening at (cell - offset), so +offset is the
            // direction from that opening back towards this cell.
            int const x = lx - offset.x;
            int const y = ly - offset.y;
            int const z = lz - offset.z;
            if (x < 0 || y < 0 || z < 0 || x >= sizeX || y >= sizeY || z >= sizeZ) continue;
            auto const encoded = grid[std::size_t(x) + std::size_t(sizeX) * (std::size_t(y) +
                                                                              std::size_t(sizeY) * std::size_t(z))];
            if (!encoded) continue;
            float const strength = float(encoded) * (1.f / 255.f);
            float const weight = strength * offset.falloff;
            out.weight = std::max(out.weight, weight);
            out.x += strength * offset.nx;
            out.y += strength * offset.ny;
            out.z += strength * offset.nz;
        }
        return out;
    }
};

// Sparse openings scatter into their existing neighbouring cells through the
// precomputed table above. Dense refill uses one compact byte grid per volume
// for direct neighbour reads instead of issuing tens of thousands of hashmap
// lookups. No per-opening sqrt or temporary hash insertion is used.
ClearanceField buildClearance(bt::smoke::Volume const& volume) {
    struct Opening {
        bt::smoke::Voxel voxel{};
        float strength = 0.f;
    };
    std::vector<Opening> openings;
    openings.reserve(std::min<std::size_t>(volume.cells.size(), 256u));
    std::size_t occupied = 0;
    for (auto const& cell : volume.cells) {
        if (!cell.deleted() && bt::smoke::effectiveDensity(volume, cell)) ++occupied;
        float const strength = openingStrength(cell);
        if (strength >= .25f) openings.push_back({cell.voxel, strength});
    }
    ClearanceField out;
    if (openings.empty() || !occupied) return out;
    auto const box = bt::smoke::bounds(volume);
    std::uint64_t const sx = std::uint64_t(box.max.x - box.min.x) + 1;
    std::uint64_t const sy = std::uint64_t(box.max.y - box.min.y) + 1;
    std::uint64_t const sz = std::uint64_t(box.max.z - box.min.z) + 1;
    constexpr std::uint64_t maxDenseCells = 262144;
    std::uint64_t const denseCells = sx * sy * sz;
    bool const useGrid = openings.size() * 2 >= occupied && denseCells > 0 && denseCells <= maxDenseCells;
    if (useGrid) {
        out.origin = box.min;
        out.sizeX = int(sx);
        out.sizeY = int(sy);
        out.sizeZ = int(sz);
        out.grid.assign(std::size_t(denseCells), 0);
        for (auto const& opening : openings) {
            int const x = opening.voxel.x - box.min.x;
            int const y = opening.voxel.y - box.min.y;
            int const z = opening.voxel.z - box.min.z;
            std::size_t const index = std::size_t(x) + std::size_t(sx) *
                                                          (std::size_t(y) + std::size_t(sy) * std::size_t(z));
            auto const encoded = std::uint8_t(std::clamp<int>(int(opening.strength * 255.f + .5f), 1, 255));
            out.grid[index] = std::max(out.grid[index], encoded);
        }
        return out;
    }
    out.byCell.resize(volume.cells.size());
    for (auto const& opening : openings) {
        for (auto const& offset : clearanceNeighbors) {
            auto const neighbor = opening.voxel + bt::smoke::Voxel{offset.x, offset.y, offset.z};
            auto const index = volume.findIndex(neighbor);
            if (index == bt::smoke::InvalidIndex) continue;
            auto const& target = volume.cells[index];
            if (target.deleted()) continue;
            float const weight = opening.strength * offset.falloff;
            auto& field = out.byCell[index];
            field.weight = std::max(field.weight, weight);
            field.x += opening.strength * offset.nx;
            field.y += opening.strength * offset.ny;
            field.z += opening.strength * offset.nz;
        }
    }
    return out;
}
struct Candidates {
    std::vector<Candidate> base, surface, crown, interior, vortex, recovering;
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
    // No density cliff during the final fade. A 10% cloud uses about a
    // fifth of the lanes of a full cloud, with gentler translucent artwork.
    float n = std::pow(float(sample.density) / 255.f, .68f);
    switch (sample.form) {
    case Form::Body: return .78f * n;
    case Form::Root: return .80f * n;
    case Form::Crown: return .65f * n;
    case Form::Core: return .57f * n;
    case Form::Wisp: return .29f * n;
    case Form::Thin: return .72f * n;
    case Form::Vortex: return .86f * n;
    }
    return 0.f;
}

bool shouldEmit(Sample const& sample, std::uint32_t tick, std::uint32_t lane) {
    float chance = emissionChance(sample) * sample.coverage;
    if (chance >= 1.f) return true;
    if (chance <= 0.f) return false;
    // Rotate a low-discrepancy sequence over the spatially distributed lanes.
    // Independent Bernoulli draws made small / low-quality clouds blink out.
    auto phase = mix(sample.volumeId ^ (tick * 0x85ebca6bu));
    return float((phase + lane * 0x9e3779b9u) >> 8) * (1.f / 16777216.f) < chance;
}

float cameraCoverageScale(bt::smoke::Vec3f eye, bt::smoke::Vec3f at) {
    auto const delta = at - eye;
    float const distance2 = bt::smoke::dot(delta, delta);
    constexpr float minimum = .06f;
    constexpr float clear = .55f;
    constexpr float full = 1.45f;
    if (!std::isfinite(distance2) || distance2 >= full * full) return 1.f;
    if (distance2 <= clear * clear) return minimum;
    float const t = std::clamp((std::sqrt(distance2) - clear) / (full - clear), 0.f, 1.f);
    return minimum + (1.f - minimum) * firstSmooth(t);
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
        auto clearance = buildClearance(volume);

        Candidates list;
        list.id = volume.id;
        list.tint = volume.tint & 3u;

        for (std::size_t cellIndex = 0; cellIndex < volume.cells.size(); ++cellIndex) {
            auto const& cellRecord = volume.cells[cellIndex];
            if (cellRecord.deleted()) continue;
            std::uint8_t density = bt::smoke::effectiveDensity(volume, cellRecord);
            if (!density) continue;
            auto center = bt::smoke::cellCenter(cellRecord.voxel, cell);
            auto toEye = eye - center;
            if (bt::smoke::dot(toEye, toEye) > view2) continue;

            std::uint32_t exposedMask = 0;
            int exposed = 0;
            bool recovering = cellRecord.regrowRemaining && !cellRecord.detached();
            auto seed = cellHash(cellRecord.voxel, volume.id, 0x7a51u);
            auto order = spatialOrder(cellRecord.voxel, box.min);
            if (recovering) {
                // Both players and mobs leave nonzero residual density. Sample
                // those *interior* cells even on low. A fully carved opening
                // instead admits progressively denser mist as it refills.
                float remaining = float(cellRecord.regrowRemaining) / float(cellRecord.regrowTotal);
                float phase = angle(seed) + float(phaseTick) * .42f;
                bool partial = cellRecord.regrowStart != 0;
                // Use actual fill against the authoritative target. A full
                // carve starts at zero and ramps in; a partial wake retains
                // its residual visibility in proportion to the real density
                // change instead of vanishing on the first tick.
                float const fill = cellRecord.regrowTarget
                                       ? float(density) / float(cellRecord.regrowTarget)
                                       : 1.f;
                float const gain = std::clamp(fill, 0.f, 1.f);
                bt::smoke::Vec3f offset{cell * .30f * std::cos(phase), cell * (.25f - .5f * remaining),
                                        cell * .30f * std::sin(phase)};
                list.recovering.push_back({clampInsideCell(center, offset, cell), density,
                                           partial ? Form::Vortex : Form::Thin, 0, order, gain});
                continue;
            }
            if (auto const field = clearance.at(cellRecord.voxel, cellIndex); field.weight >= .25f) {
                float phase = angle(seed) + float(phaseTick) * .07f;
                float len = std::sqrt(field.x * field.x + field.y * field.y + field.z * field.z);
                float ax = field.x, ay = field.y, az = field.z;
                if (len < .05f) {
                    ax = std::cos(phase);
                    ay = .18f;
                    az = std::sin(phase);
                    len = std::sqrt(ax * ax + ay * ay + az * az);
                }
                float const inv = 1.f / len;
                float const weight = std::clamp(field.weight, 0.f, 1.f);
                float const push = cell * (.12f + .30f * weight);
                bt::smoke::Vec3f offset{
                    inv * ax * push + cell * .045f * std::cos(phase * 1.7f),
                    inv * ay * push + cell * .040f * std::sin(phase * 1.3f),
                    inv * az * push + cell * .045f * std::sin(phase * .9f),
                };
                float const gain = std::clamp(1.f - .68f * weight, .28f, 1.f);
                list.vortex.push_back({clampInsideCell(center, offset, cell), density, Form::Vortex,
                                       0, order, gain});
                continue;
            }
            // One local pass. A missing neighbour is a terrain or exterior
            // face. Authoritative openings were handled by the clearance field
            // above so their large neighbouring billboards cannot refill them.
            for (int i = 0; i < 6; ++i) {
                auto const& normal = normals[size_t(i)];
                auto const* neighbour = volume.findCell(cellRecord.voxel + normal);
                if (!neighbour || !bt::smoke::effectiveDensity(volume, *neighbour)) {
                    ++exposed;
                    exposedMask |= 1u << i;
                }
            }

            float heightT = std::clamp((center.y - minY) / height, 0.f, 1.f);
            bool topExposed = (exposedMask & (1u << 2)) != 0;
            // The local underside follows stair treads and ledges even when
            // the lowest cell of the volume is several blocks below this one.
            bool baseBand = (exposedMask & (1u << 3)) || heightT <= .22f;
            bool thin = cellRecord.detached() || density < 76u + (seed % 96u);
            bool upper = !baseBand && (topExposed || (heightT >= .58f && exposed >= 2));
            auto clusterResult = upper ? crownCluster(center, volume, radius, lobes)
                                       : std::pair<std::uint8_t, float>{0, -1.f};
            std::uint8_t cluster = clusterResult.first;
            float lobe = clusterResult.second;
            bool clustered = radius <= cell * 1.25f || lobe >= .15f;
            bool crownChosen = quality > 0 && upper && clustered;
            bool gatedTop = !baseBand && topExposed && heightT >= .68f && !clustered && exposed < 3;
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
        sortSpatial(list.recovering);
        if (!list.base.empty() || !list.surface.empty() || !list.crown.empty() || !list.interior.empty() ||
            !list.vortex.empty() || !list.recovering.empty())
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
    auto takeLayer = [&](auto member, Layer layer, std::uint32_t allowance) {
        // Apportion by effective smoke mass before sampling. The thin cloud
        // spends its smaller share at a higher rate, avoiding empty lanes
        // that would otherwise come out of the dense cloud's share.
        struct Share {
            float mass = 0.f;
            std::uint32_t count = 0;
        };
        std::vector<Share> shares(all.size());
        for (std::size_t i = 0; i < all.size(); ++i) {
            auto const& candidates = all[i].*member;
            if (candidates.empty()) continue;
            std::uint32_t sum = 0;
            for (auto const& c : candidates) sum += c.density;
            float size = float(candidates.size());
            shares[i].mass = size * std::pow(float(sum) / (size * 255.f), .78f);
        }
        for (std::uint32_t slot = 0; slot < allowance; ++slot) {
            std::size_t best = all.size();
            float highest = 0.f;
            for (std::size_t i = 0; i < all.size(); ++i) {
                if (shares[i].count >= (all[i].*member).size()) continue;
                float score = shares[i].mass / (shares[i].count + 1);
                if (score > highest) {
                    highest = score;
                    best = i;
                }
            }
            if (best == all.size()) break;
            ++shares[best].count;
        }
        for (std::size_t i = 0; i < all.size(); ++i) {
            auto const& candidates = all[i].*member;
            auto count = shares[i].count;
            if (!count) continue;
            float qualityGain = quality == 0 ? 1.15f : quality == 1 ? 1.10f : 1.f;
            float coverage = qualityGain * std::min(5.f, float(allowance) / float(count));
            // A fractional turn per tick avoids repeating the same patch
            // when the pool size is a multiple of the requested share.
            std::uint32_t salt = phaseTick * 0x9e3779b9u + mix(all[i].id ^ (unsigned(layer) * 97531u));
            auto start = std::size_t((std::uint64_t(salt) * candidates.size()) >> 32);
            for (std::uint32_t j = 0; j < count; ++j) {
                auto offset = std::size_t((std::uint64_t(j) * candidates.size()) / count);
                auto const& candidate = candidates[(start + offset) % candidates.size()];
                out.push_back({candidate.at, candidate.density, all[i].tint, layer, all[i].id,
                               candidate.form, candidate.gain * coverage});
            }
        }
    };

    struct Pool {
        std::vector<Candidate> Candidates::*member;
        Layer layer;
        std::uint32_t weight;
        std::uint32_t capacity = 0;
        std::uint32_t allowance = 0;
    };
    std::array<Pool, 6> pools{{
        {&Candidates::base, Layer::Surface, quality == 0 ? 32u : 22u},
        {&Candidates::surface, Layer::Surface, quality == 0 ? 68u : 29u},
        {&Candidates::crown, Layer::Edge, 23u},
        {&Candidates::vortex, Layer::Surface, 12u},
        {&Candidates::recovering, Layer::Surface, 8u},
        {&Candidates::interior, Layer::Interior, 26u},
    }};
    for (auto& pool : pools) pool.capacity = std::uint32_t(hasLayer(pool.member));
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
        if (pool.allowance) takeLayer(pool.member, pool.layer, pool.allowance);
    return out;
}
} // namespace bt::smokeview
