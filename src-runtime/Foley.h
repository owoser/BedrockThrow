// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "state/Audio.h"
class Level;
class Player;
class Vec3;
namespace bt::foley {
using audio::Cue;
void send(Player& viewer, Vec3 const& pos, Cue cue, float gain = 1, float pitch = 1);
void emit(Level& level, int dim, Vec3 const& pos, Cue cue, float gain = 1, float pitch = 1);
} // namespace bt::foley
