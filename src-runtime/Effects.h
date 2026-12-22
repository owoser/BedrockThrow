// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "config/Rules.h"
#include "state/Action.h"
#include "mc/legacy/ActorUniqueID.h"
#include "mc/deps/core/math/Vec3.h"
class Level;
class Dimension;
class BlockSource;
namespace bt::effects {
struct Payload {
    Kind kind;
    Rules rules;
    ActorUniqueID owner;
    bool debug;
    bool inHand = false;
};
bool installMessages();
void uninstallMessages();
void trigger(Level&, Dimension&, Payload const&, Vec3 const&, ActorUniqueID visual, Tick, int face);
void marker(Level&, Payload const&, int dim, Vec3 const&);
bool wet(BlockSource&, Vec3 const&);
void tick(Level&, Tick);
size_t size();
void clear();
} // namespace bt::effects
