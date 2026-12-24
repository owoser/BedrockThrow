// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <cstddef>
#include <cstdint>

class Level;
class Player;

namespace bt::smokeview {
struct Status {
    bool enabled = false;
    bool active = false;
    bool fallback = true;
    bool particlesOnly = false;
    bool hideNames = true;
    float nameplateThickness = 1.f;
    int quality = 2;
    std::uint32_t session = 0;
    std::int32_t dimension = -1;
    std::size_t volumes = 0;
    std::size_t cells = 0;
    std::size_t samples = 0;
};

// Required integration surface. tick() consumes the shared bt::smoke::Replica,
// advances local timers, samples visual layers and refreshes nameplate targets.
bool enable();
void disable();
void clear();
void tick(Level& level, Player& player, std::uint32_t session);
void prefs(int quality, bool particlesOnly);
void rules(bool hideNames, float nameplateThickness);
Status status();
} // namespace bt::smokeview

