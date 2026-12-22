// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <string_view>
namespace bt::audio {
enum Channel { Master, Gear, Mechanism, Throw, Contact, Blast, Smoke, Fire, Motion, FlyBy, Materials, Count };
using Mix = std::array<int, Count>;
constexpr Mix defaults{100, 20, 20, 20, 20, 100, 65, 60, 20, 1, 1};
enum class Cue : uint32_t {
    DrawFrag,
    DrawSmoke,
    DrawFlash,
    DrawBottle,
    StowFrag,
    StowSmoke,
    StowFlash,
    StowBottle,
    Pull,
    Insert,
    Lever,
    Tink,
    Jingle,
    Slosh,
    Sleeve,
    Toss,
    Swing,
    Pass,
    Stone,
    Metal,
    Wood,
    Soft,
    Bounce,
    Roll,
    Splash,
    Blast,
    Distant,
    Bang,
    Ring,
    Vent,
    Hiss,
    Glass,
    Pour,
    Spread,
    Fire,
    Out,
    Blow,
    Open,
    Strike,
    Spark,
    Ignite,
    Close,
    Crackle,
    Count
};
struct Entry {
    char const* name;
    Channel category;
};
inline constexpr Entry bank[] = {
    {"draw_frag", Gear},   {"draw_smoke", Gear},  {"draw_flash", Gear},  {"draw_bottle", Gear},
    {"stow_frag", Gear},   {"stow_smoke", Gear},  {"stow_flash", Gear},  {"stow_bottle", Gear},
    {"pull", Mechanism},   {"insert", Mechanism}, {"lever", Mechanism},  {"tink", Mechanism},
    {"jingle", Motion},    {"slosh", Motion},     {"sleeve", Throw},     {"toss", Throw},
    {"swing", Throw},      {"pass", Throw},       {"stone", Contact},    {"metal", Contact},
    {"wood", Contact},     {"soft", Contact},     {"bounce", Contact},   {"roll", Contact},
    {"splash", Contact},   {"blast", Blast},      {"distant", Blast},    {"bang", Blast},
    {"ring", Blast},       {"vent", Smoke},       {"hiss", Smoke},       {"glass", Contact},
    {"pour", Contact},     {"spread", Fire},      {"fire", Fire},        {"out", Fire},
    {"blow", Fire},        {"open", Mechanism},   {"strike", Mechanism}, {"spark", Mechanism},
    {"ignite", Mechanism}, {"close", Mechanism},  {"crackle", Fire}};
static_assert(std::size(bank) == unsigned(Cue::Count));
inline Cue surface(std::string_view block) {
    auto has = [&](std::string_view key) { return block.find(key) != std::string_view::npos; };
    if (has("iron") || has("copper") || has("gold") || has("anvil") || has("rail") || has("chain"))
        return Cue::Metal;
    if (has("leaves") || has("sapling")) return Cue::Soft;
    if (has("planks") || has("wood") || has("log") || has("stem") || has("bamboo") || has("oak") || has("chest") ||
        has("barrel"))
        return Cue::Wood;
    if (has("dirt") || has("grass") || has("wool") || has("mud") || has("snow") || has("carpet") ||
        (has("sand") && !has("stone")) || has("moss"))
        return Cue::Soft;
    return Cue::Stone;
}
inline float gain(Mix const& mix, Cue cue) {
    if (cue >= Cue::Count || (cue == Cue::Pass && !mix[FlyBy])) return 0;
    return mix[Master] * mix[bank[unsigned(cue)].category] * .0001f;
}
} // namespace bt::audio
