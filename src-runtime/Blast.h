// SPDX-License-Identifier: GPL-3.0-only
#pragma once
class Level;
class Dimension;
class Vec3;
namespace bt::blast {
// Visual-only event: no damage, block edit, fire, knockback, or actor mutation.
void emit(Level& level, Dimension& dim, Vec3 const& pos);
} // namespace bt::blast
