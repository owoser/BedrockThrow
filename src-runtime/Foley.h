// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "state/Audio.h"
#include <string>
#include <string_view>
class Level;
class Player;
class Vec3;
namespace bt::pack { struct Item; }
namespace bt::foley {
using audio::Cue;
std::string event(pack::Item const& item, Cue cue);
void send(Player& viewer, Vec3 const& pos, Cue cue, float gain = 1, float pitch = 1,
          std::string_view sound = {});
void emit(Level& level, int dim, Vec3 const& pos, Cue cue, float gain = 1, float pitch = 1,
          std::string_view sound = {});
void emit(Level& level, int dim, Vec3 const& pos, pack::Item const& item, Cue cue, float gain = 1, float pitch = 1,
          std::string_view sound = {});
} // namespace bt::foley