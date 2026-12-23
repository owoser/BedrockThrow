// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "state/Audio.h"
#include <string_view>
class Vec3;
class Player;
namespace bt::audio {
void apply(Mix const& mix);
Mix current();
void tick(Player& player, uint32_t session, bool debug);
void play(Cue cue, Vec3 const& pos, float volume = 1, float pitch = 1, std::string_view event = {});
void clear();
} // namespace bt::audio