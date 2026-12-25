// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <cstdint>
class Level;
class Dimension;
class Vec3;
namespace bt::blast {
// Visual-only event: no damage, block edit, fire, knockback, or actor mutation.
void emit(Level& level, Dimension& dim, Vec3 const& pos, std::uint64_t scopeId);
} // namespace bt::blast
