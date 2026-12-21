// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "protocol/Settings.h"
class Level;
class Player;
namespace bt::panel {
void enter(Level&);
void clear();
bool protectedTester(Player&);
void forget(uint32_t session);
void update(Player&, Change::Data const&);
void sync(Player&, uint32_t session, Reply result = Reply::State);
Rules const& current();
bool editor(Player&);
uint32_t sessionOf(Player&);
} // namespace bt::panel
