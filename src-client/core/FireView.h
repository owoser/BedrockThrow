// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <cstdint>
#include <span>
class Level;
namespace bt::fireview {
struct Lamp {
    float x, y, z;
    int brightness;
};
void tick(Level&, uint32_t session, unsigned prefs, std::span<Lamp const> moving);
void clear();
} // namespace bt::fireview
