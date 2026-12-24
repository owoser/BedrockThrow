// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "config/Rules.h"
#include "state/Action.h"
#include "state/FlashRules.h"
#include "state/Perception.h"
#include "mc/deps/core/math/Vec3.h"
#include "mc/legacy/ActorUniqueID.h"
#include <cstddef>
#include <cstdint>
#include <span>

class Level;
class Dimension;

namespace bt::effects {
struct Payload;
}

namespace bt::flash {
struct Status {
    ActorUniqueID actor{};
    int dimension = 0;
    std::uint32_t revision = 0;
    Sample sample{};
    // Last applied item for diagnostics. Independently merged channels can have different owners.
    Rules rules{};
    std::array<perception::Policy, ChannelCount> policies{};
    Ticks concussAge = 0;
};

Options normalize(effects::Payload const&);
bool trigger(Level&, Dimension&, Vec3 const& origin, ActorUniqueID owner, Rules const&, Options const&, Tick now);
bool trigger(Level&, Dimension&, effects::Payload const&, Vec3 const& origin, ActorUniqueID model, Tick now,
             int face = -1);
void tick(Level&, Tick now);
void clear();
bool forget(ActorUniqueID);
bool query(ActorUniqueID, Status&, Tick now);
// Rotating window over the living non-player IDs already checked by the last authoritative flash tick.
std::size_t affectedMobs(std::span<ActorUniqueID> out);
bool installMessages();
void uninstallMessages();
std::size_t size();
} // namespace bt::flash
