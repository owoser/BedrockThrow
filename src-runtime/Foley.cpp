// SPDX-License-Identifier: GPL-3.0-only
#include "Foley.h"
#include <nlohmann/json.hpp>
#include "Panel.h"
#include "pack/Registry.h"
#include "protocol/SoundEvent.h"
#include "mc/world/level/Level.h"
#include "mc/world/actor/player/Player.h"
#include <algorithm>
#include <initializer_list>
namespace bt::foley {
namespace {
std::string lookup(pack::Item const& item, std::initializer_list<std::string_view> keys) {
    for (auto key : keys) {
        if (auto it = item.sounds.find(std::string(key)); it != item.sounds.end() && !it->second.empty())
            return it->second;
    }
    return {};
}
} // namespace
std::string event(pack::Item const& item, Cue cue) {
    if (cue >= Cue::Count) return {};
    auto exact = std::string_view(audio::bank[unsigned(cue)].name);
    switch (cue) {
    case Cue::DrawFrag:
    case Cue::DrawSmoke:
    case Cue::DrawFlash:
    case Cue::DrawBottle:
        return lookup(item, {"equip", "draw", exact});
    case Cue::StowFrag:
    case Cue::StowSmoke:
    case Cue::StowFlash:
    case Cue::StowBottle:
        return lookup(item, {"stow", "unequip", exact});
    case Cue::Sleeve:
        return lookup(item, {"sleeve", "equip", exact});
    case Cue::Toss:
    case Cue::Swing:
        return lookup(item, {"throw", exact, "swing", "toss"});
    case Cue::Pass:
        return lookup(item, {"pass", "flyby", exact});
    case Cue::Blast:
    case Cue::Distant:
        return lookup(item, {"explosion", "explode", "blast", exact});
    case Cue::Bang:
        return lookup(item, {"flash", "bang", exact});
    case Cue::Ring:
        return lookup(item, {"tinnitus", "ring", exact});
    case Cue::Vent:
        return lookup(item, {"vent", "smoke", exact});
    case Cue::Hiss:
        return lookup(item, {"hiss", "smoke", exact});
    case Cue::Glass:
        return lookup(item, {"glass", "impact", exact});
    case Cue::Pour:
        return lookup(item, {"pour", exact});
    case Cue::Spread:
    case Cue::Fire:
    case Cue::Crackle:
        return lookup(item, {"fire", "spread", exact});
    case Cue::Out:
        return lookup(item, {"out", "extinguish", exact});
    case Cue::Spark:
        return lookup(item, {"spark", "ignite", exact});
    case Cue::Stone:
    case Cue::Metal:
    case Cue::Wood:
    case Cue::Soft:
        return lookup(item, {exact, "impact", "bounce"});
    case Cue::Bounce:
        return lookup(item, {"bounce", "impact", exact});
    default:
        return lookup(item, {exact});
    }
}
void send(Player& viewer, Vec3 const& pos, Cue cue, float gain, float pitch, std::string_view sound) {
    auto id = panel::sessionOf(viewer);
    if (!id || gain <= 0 || cue >= Cue::Count) return;
    SoundEvent event;
    event.data.session = id;
    event.data.dimension = int(viewer.getDimensionId());
    event.data.cue = cue;
    event.data.x = pos.x;
    event.data.y = pos.y;
    event.data.z = pos.z;
    event.data.gain = std::clamp(gain, 0.f, 4.f);
    event.data.pitch = std::clamp(pitch, .1f, 4.f);
    if (!sound.empty() && sound.size() <= SoundEvent::MaxSoundId) event.data.setSound(sound);
    if (!event.data.valid()) return;
    event.sendTo(viewer);
}
void emit(Level& level, int dim, Vec3 const& pos, Cue cue, float gain, float pitch, std::string_view sound) {
    float radius = cue == Cue::Blast || cue == Cue::Distant ? 64.f : cue == Cue::Bang ? 32.f : 16.f;
    level.forEachPlayer([&](Player& p) {
        if (int(p.getDimensionId()) != dim) return true;
        auto d = pos - p.getEyePos();
        auto distance2 = d.x * d.x + d.y * d.y + d.z * d.z;
        if (distance2 < radius * radius)
            send(p, pos, cue == Cue::Blast && distance2 >= 12 * 12 ? Cue::Distant : cue, gain, pitch, sound);
        return true;
    });
}
void emit(Level& level, int dim, Vec3 const& pos, pack::Item const& item, Cue cue, float gain, float pitch,
          std::string_view sound) {
    float radius = cue == Cue::Blast || cue == Cue::Distant ? 64.f : cue == Cue::Bang ? 32.f : 16.f;
    level.forEachPlayer([&](Player& p) {
        if (int(p.getDimensionId()) != dim) return true;
        auto d = pos - p.getEyePos();
        auto distance2 = d.x * d.x + d.y * d.y + d.z * d.z;
        if (distance2 >= radius * radius) return true;
        bool distant = cue == Cue::Blast && distance2 >= 12 * 12;
        auto actual = distant ? Cue::Distant : cue;
        auto selected = sound.empty() ? event(item, actual) : std::string(sound);
        send(p, pos, actual, gain, pitch, selected);
        return true;
    });
}
} // namespace bt::foley