// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "config/Rules.h"
#include <nlohmann/json.hpp>
#include <string>
#include "pack/Registry.h"
#include "state/Action.h"
#include "mc/legacy/ActorUniqueID.h"
#include "mc/deps/core/math/Vec3.h"
class Level;
class Dimension;
class BlockSource;
namespace bt::effects {
struct Payload {
    pack::Item def;
    Rules rules;
    ActorUniqueID owner;
    bool debug = false;
    bool inHand = false;
    std::uint64_t scopeId = 0;
};
bool damageItem(std::int64_t target, std::int64_t owner, char* out, std::size_t capacity);
bool installMessages();
void uninstallMessages();
void trigger(Level&, Dimension&, Payload const&, Vec3 const&, ActorUniqueID visual, Tick, int face);
void marker(Level&, Payload const&, int dim, Vec3 const&);
void flight(Level&, Dimension&, Payload const&, Vec3 const&, bool resting, Tick now);
bool quenched(Payload const&, BlockSource&, Vec3 const&);
std::string quenchParticle(Payload const&);
bool wet(BlockSource&, Vec3 const&);
void moveSmoke(ActorUniqueID model, Vec3 const& pos, std::uint64_t scopeId = 0);
void tick(Level&, Tick);
size_t size();
size_t scopeSize(std::uint64_t scopeId);
void clear();
} // namespace bt::effects