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
    std::uint16_t occlusionMilli = 1000;
    bool hideNames = true;
};

std::vector<VolumeRule> volumeRules(int dimension);
bool volumeRule(std::uint32_t volumeId, VolumeRule& out);
void bind(Level&, Dimension&);
void trigger(Level&, Dimension&, Vec3 const&, effects::Payload const&, std::uint32_t durationTicks,
             ActorUniqueID model);
void moveCarrier(ActorUniqueID, Vec3 const&);
void disperse(Level&, Dimension&, Vec3 const&, effects::Payload const&);
void tick(Level&, std::uint64_t now);
void clear();
std::size_t size();

float thickness(int dim, Vec3 const& from, Vec3 const& to);
bool active(int dim);
void carve(int dim, Vec3 const& from, Vec3 const& to, std::uint64_t source, std::uint64_t segment);
bool occludes(int dim, Vec3 const& from, Vec3 const& to, float minThickness = 1.f);
} // namespace bt::smoke