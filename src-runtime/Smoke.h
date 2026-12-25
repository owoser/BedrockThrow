// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "config/Rules.h"
#include "state/Action.h"
#include "state/Smoke.h"
#include "mc/deps/core/math/Vec3.h"
#include "mc/legacy/ActorUniqueID.h"
#include <cstddef>
#include <cstdint>
#include <vector>

class Level;
class Dimension;

namespace bt::effects {
struct Payload;
}

namespace bt::smoke {
struct VolumeRule {
    std::uint32_t volumeId = 0, revision = 0;
    Rules rules{};
    bool cover = true;
    std::uint8_t tint = 0;
    std::uint16_t occlusionMilli = 1000;
    bool hideNames = true;
};

struct SmokeInfluence {
    std::uint32_t volumeId = 0, revision = 0;
    float thickness = 0.f;
    Rules rules{};
    bool aiCover = true;
    std::uint8_t tint = 0;
    std::uint16_t occlusionMilli = 1000;
    bool hideNames = true;
};

struct SegmentInfluence {
    float thickness = 0.f;
    float coverThickness = 0.f;
    std::uint32_t primaryVolumeId = 0;
    std::vector<SmokeInfluence> volumes;
};

std::vector<VolumeRule> volumeRules(int dimension, std::uint64_t scopeId = 0);
bool volumeRule(std::uint32_t volumeId, VolumeRule& out, std::uint64_t scopeId = 0);
SegmentInfluence segmentInfluence(int dimension, Vec3 const& from, Vec3 const& to,
                                  std::uint64_t scopeId = 0);
void bind(Level&, Dimension&);
void trigger(Level&, Dimension&, Vec3 const&, effects::Payload const&, std::uint32_t durationTicks,
             ActorUniqueID model, std::uint64_t scopeId = 0);
void moveCarrier(ActorUniqueID, Vec3 const&, std::uint64_t scopeId = 0);
void disperse(Level&, Dimension&, Vec3 const&, effects::Payload const&, std::uint64_t scopeId = 0);
void tick(Level&, std::uint64_t now);
void clear();
std::size_t size();
std::size_t scopeSize(std::uint64_t scopeId, bool includeFollow = true);
bool reserve(std::uint64_t scopeId, int dimension, std::uint32_t capacity);
void release(std::uint64_t scopeId, int dimension);
std::size_t reserved(std::uint64_t scopeId, int dimension);
bool anyActive();

float thickness(int dim, Vec3 const& from, Vec3 const& to, std::uint64_t scopeId = 0);
float coverThickness(int dim, Vec3 const& from, Vec3 const& to, std::uint64_t scopeId = 0);
bool active(int dim, std::uint64_t scopeId = 0);
void carve(int dim, Vec3 const& from, Vec3 const& to, std::uint64_t source, std::uint64_t segment,
           std::uint64_t scopeId = 0);
bool occludes(int dim, Vec3 const& from, Vec3 const& to, float minThickness = 1.f,
              std::uint64_t scopeId = 0);
} // namespace bt::smoke