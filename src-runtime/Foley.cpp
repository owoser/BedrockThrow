// SPDX-License-Identifier: GPL-3.0-only
#include "Foley.h"
#include "Panel.h"
#include "protocol/SoundEvent.h"
#include "mc/world/level/Level.h"
#include "mc/world/actor/player/Player.h"
namespace bt::foley {
void send(Player& viewer, Vec3 const& pos, Cue cue, float gain, float pitch) {
    auto id = panel::sessionOf(viewer);
    if (!id || gain <= 0) return;
    SoundEvent event;
    event.data = {id, int(viewer.getDimensionId()), cue, pos.x, pos.y, pos.z, gain, pitch};
    event.sendTo(viewer);
}
void emit(Level& level, int dim, Vec3 const& pos, Cue cue, float gain, float pitch) {
    float radius = cue == Cue::Blast ? 64.f : cue == Cue::Bang ? 32.f : 16.f;
    level.forEachPlayer([&](Player& p) {
        if (int(p.getDimensionId()) != dim) return true;
        auto d = pos - p.getEyePos();
        auto distance2 = d.x * d.x + d.y * d.y + d.z * d.z;
        if (distance2 < radius * radius)
            send(p, pos, cue == Cue::Blast && distance2 >= 12 * 12 ? Cue::Distant : cue, gain, pitch);
        return true;
    });
}
} // namespace bt::foley
