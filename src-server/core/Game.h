// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "protocol/Input.h"
#include "state/Action.h"
class Level;
class Player;
namespace bt {
struct TimedInput {
    Input input;
    uint64_t received;
};
namespace game {
void input(Player&, uint32_t session, Tick, std::vector<TimedInput> const&);
void leave(uint32_t session);
void step(Level&, Tick);
void clear();
} // namespace game
} // namespace bt
