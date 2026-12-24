// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "config/Rules.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>

namespace bt::perception {
using Ticks = std::uint64_t;
inline constexpr Ticks tickPerSecond = 20;

enum Trait : std::uint16_t {
    None     = 0,
    Undead   = 1u << 0,
    Ranged   = 1u << 1,
    Caster   = 1u << 2,
    Spider   = 1u << 3,
    Creeper  = 1u << 4,
    Enderman = 1u << 5,
    Warden   = 1u << 6,
    Boss     = 1u << 7,
    Passive  = 1u << 8,
    Player   = 1u << 9,
    Melee    = 1u << 10,
};
using Traits = std::uint16_t;
constexpr Traits operator|(Trait a, Trait b) { return Traits(a) | Traits(b); }
constexpr Traits operator|(Traits a, Trait b) { return a | Traits(b); }
constexpr bool has(Traits value, Trait trait) { return (value & Traits(trait)) != 0; }
inline constexpr Traits MonsterMelee = Melee;
inline constexpr Traits UndeadMelee = Undead | Melee;
inline constexpr Traits UndeadRanged = Undead | Ranged;
inline constexpr Traits RangedMob = Ranged;
inline constexpr Traits CasterMob = Caster;
inline constexpr Traits SpiderMob = Spider | Melee;
inline constexpr Traits CreeperMob = Creeper | Melee;
inline constexpr Traits EndermanMob = Enderman | Melee;
inline constexpr Traits WardenTraits = Warden | Melee;
inline constexpr Traits BossMelee = Boss | Melee;

inline Ticks toTicks(float seconds, float lo, float hi) {
    if (!std::isfinite(seconds)) return 0;
    return static_cast<Ticks>(std::lround(std::clamp(seconds, lo, hi) * float(tickPerSecond)));
}

struct Policy {
    float minThickness = 1.f;
    float visionWeight = 1.f;
    float hearingWeight = 1.f;
    float contactRadius = 1.5f;
    Ticks memoryTicks = 60;
    Ticks recoveryTicks = 7;
    unsigned scanInterval = 4;
    float undeadScale = 1.f;
    float rangedScale = 1.f;
    float casterScale = 1.f;
    float spiderScale = 1.f;
    float creeperScale = 1.f;
    float endermanScale = 1.f;
    float wardenVision = 0.f;
    Ticks wardenCooldown = 240;
    Ticks wardenOverload = 30;
    float bossControlScale = 0.f;
    float passiveVision = 0.f;
    bool hidePvpNames = true;
    float flashBlindThreshold = .35f;
    float hearingMuteThreshold = .72f;

    static Policy fromRules(Rules const& rules) {
        Policy p;
        p.minThickness = std::clamp(rules[rule::perceptionThickness], .05f, 8.f);
        p.visionWeight = std::clamp(rules[rule::perceptionVision] * .01f, 0.f, 2.f);
        p.hearingWeight = std::clamp(rules[rule::perceptionHearing] * .01f, 0.f, 2.f);
        p.contactRadius = std::clamp(rules[rule::perceptionContact], 0.f, 8.f);
        p.memoryTicks = toTicks(rules[rule::perceptionMemory], 0.f, 10.f);
        p.recoveryTicks = toTicks(rules[rule::perceptionRecovery], 0.f, 5.f);
        p.scanInterval = static_cast<unsigned>(std::clamp(std::lround(rules[rule::perceptionScan]), 1L, 20L));
        p.undeadScale = std::clamp(rules[rule::undeadSense] * .01f, 0.f, 2.f);
        p.rangedScale = std::clamp(rules[rule::rangedSense] * .01f, 0.f, 2.f);
        p.casterScale = std::clamp(rules[rule::casterSense] * .01f, 0.f, 2.f);
        p.spiderScale = std::clamp(rules[rule::spiderSense] * .01f, 0.f, 2.f);
        p.creeperScale = std::clamp(rules[rule::creeperSense] * .01f, 0.f, 2.f);
        p.endermanScale = std::clamp(rules[rule::endermanSense] * .01f, 0.f, 2.f);
        p.wardenVision = std::clamp(rules[rule::wardenVision] * .01f, 0.f, 1.f);
        p.wardenCooldown = toTicks(rules[rule::wardenCooldown], 0.f, 60.f);
        p.bossControlScale = std::clamp(rules[rule::bossStunScale] * .01f, 0.f, 1.f);
        p.passiveVision = std::clamp(rules[rule::passiveSense] * .01f, 0.f, 1.f);
        p.hidePvpNames = rules[rule::pvpHideName] >= .5f;
        return p;
    }
};

struct Point {
    float x = 0.f, y = 0.f, z = 0.f;
};

inline Point operator-(Point a, Point b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
inline float length(Point p) { return std::sqrt(p.x * p.x + p.y * p.y + p.z * p.z); }
inline float distanceBetween(Point a, Point b) { return length(a - b); }
inline bool finite(Point p) { return std::isfinite(p.x) && std::isfinite(p.y) && std::isfinite(p.z); }

struct Memory {
    std::uint64_t lastTarget = 0;
    Point lastSeen{};
    Ticks lastSeenAt = 0;
    bool lastSeenValid = false;
    bool blocked = false;
    bool reopening = false;
    Ticks blockedAt = 0;
    Ticks reopenedAt = 0;
    bool deafHigh = false;
    Ticks wardenOverloadUntil = 0;
    Ticks wardenCooldownUntil = 0;
};

inline void reset(Memory& memory) { memory = Memory{}; }

struct Input {
    Ticks now = 0;
    std::uint64_t targetId = 0;
    Traits traits = None;
    Point position{};
    Point eye{};
    Point target{};
    Point targetEye{};
    float smokeThickness = 0.f;
    float blind = 0.f;
    float deaf = 0.f;
    float concuss = 0.f;
    bool targetAlive = true;
};

enum Flag : std::uint32_t {
    SmokeOccluded  = 1u << 0,
    VisualBlinded  = 1u << 1,
    HearingDeaf    = 1u << 2,
    ContactSense   = 1u << 3,
    RecoveryDelay  = 1u << 4,
    LastKnown      = 1u << 5,
    WardenOverload = 1u << 6,
    ControlBlocked = 1u << 7,
    NameTagHidden  = 1u << 8,
};

struct Visibility {
    bool smokeOccluded = false;
    bool visualBlinded = false;
    bool sightOpen = false;
    bool contactAllowed = false;
    float effectiveThickness = 0.f;
    float effectiveBlind = 0.f;
    float effectiveDeaf = 0.f;
    bool immuneSmoke = false;
    bool immuneBlind = false;
};

struct Result {
    bool sightAllowed = false;
    bool hearingAllowed = false;
    bool contactAllowed = false;
    bool targetVisible = false;
    bool clearTarget = false;
    bool interruptAttack = false;
    bool lastKnownValid = false;
    bool wardenOverload = false;
    std::uint32_t flags = 0;
    float effectiveThickness = 0.f;
    float effectiveBlind = 0.f;
    float effectiveDeaf = 0.f;
    Ticks recoveryRemaining = 0;
    Ticks memoryRemaining = 0;
    Ticks lastSeenAt = 0;
    Point lastKnown{};
};

inline float sanitize(float value, float fallback = 0.f) { return std::isfinite(value) ? std::max(0.f, value) : fallback; }
inline Ticks addTicks(Ticks base, Ticks amount) {
    constexpr auto limit = (std::numeric_limits<Ticks>::max)();
    return amount > limit - base ? limit : base + amount;
}
inline Ticks since(Ticks now, Ticks then) { return now >= then ? now - then : 0; }

inline float visualScale(Traits traits, Policy const& p) {
    float value = std::clamp(p.visionWeight, 0.f, 2.f);
    if (has(traits, Warden)) return value * std::clamp(p.wardenVision, 0.f, 1.f);
    if (has(traits, Passive)) return value * std::clamp(p.passiveVision, 0.f, 1.f);
    if (has(traits, Undead)) value *= std::clamp(p.undeadScale, 0.f, 2.f);
    if (has(traits, Ranged)) value *= std::clamp(p.rangedScale, 0.f, 2.f);
    if (has(traits, Caster)) value *= std::clamp(p.casterScale, 0.f, 2.f);
    if (has(traits, Spider)) value *= std::clamp(p.spiderScale, 0.f, 2.f);
    if (has(traits, Creeper)) value *= std::clamp(p.creeperScale, 0.f, 2.f);
    if (has(traits, Enderman)) value *= std::clamp(p.endermanScale, 0.f, 2.f);
    return value;
}

inline Visibility visibility(Input const& input, Policy const& policy) {
    Visibility out;
    Traits traits = input.traits;
    float scale = visualScale(traits, policy);
    out.immuneSmoke = has(traits, Warden) || has(traits, Passive) || scale <= .0001f;
    out.immuneBlind = has(traits, Warden) || has(traits, Passive);
    float thickness = sanitize(input.smokeThickness, std::numeric_limits<float>::infinity());
    if (!std::isfinite(thickness)) thickness = 0.f;
    out.effectiveThickness = thickness * scale;
    float blind = std::clamp(sanitize(input.blind), 0.f, 1.f);
    out.effectiveBlind = out.immuneBlind ? 0.f : blind * std::clamp(policy.visionWeight, 0.f, 2.f);
    out.effectiveDeaf = std::clamp(sanitize(input.deaf), 0.f, 1.f) * std::clamp(policy.hearingWeight, 0.f, 2.f);
    out.smokeOccluded = !out.immuneSmoke && out.effectiveThickness >= std::max(.05f, policy.minThickness);
    out.visualBlinded = !out.immuneBlind && out.effectiveBlind >= std::max(0.f, policy.flashBlindThreshold);
    out.sightOpen = !out.smokeOccluded && !out.visualBlinded;
    float distance = finite(input.position) && finite(input.target) ? distanceBetween(input.position, input.target)
                                                                   : std::numeric_limits<float>::infinity();
    out.contactAllowed = input.targetAlive && has(traits, Melee) &&
                         !has(traits, Boss) && !has(traits, Passive) && !has(traits, Player) &&
                         distance <= std::max(0.f, policy.contactRadius);
    return out;
}

inline Result evaluate(Memory& memory, Input const& raw, Policy const& policy) {
    Input input = raw;
    if (!finite(input.position)) input.position = {};
    if (!finite(input.target)) input.target = input.position;
    Visibility view = visibility(input, policy);
    Result result;
    result.effectiveThickness = view.effectiveThickness;
    result.effectiveBlind = view.effectiveBlind;
    result.effectiveDeaf = view.effectiveDeaf;
    result.contactAllowed = view.contactAllowed;
    result.flags |= view.smokeOccluded ? SmokeOccluded : 0;
    result.flags |= view.visualBlinded ? VisualBlinded : 0;
    result.flags |= view.contactAllowed ? ContactSense : 0;

    Ticks now = input.now;
    bool recovering = false;
    if (!view.sightOpen) {
        memory.blocked = true;
        memory.blockedAt = now;
        memory.reopening = false;
        memory.reopenedAt = 0;
    } else if (memory.blocked) {
        if (!memory.reopening) {
            memory.reopening = true;
            memory.reopenedAt = now;
        }
        Ticks elapsed = since(now, memory.reopenedAt);
        if (elapsed < policy.recoveryTicks) {
            recovering = true;
            result.recoveryRemaining = policy.recoveryTicks - elapsed;
        } else {
            memory.blocked = false;
            memory.reopening = false;
            memory.reopenedAt = 0;
        }
    } else {
        memory.reopening = false;
        memory.reopenedAt = 0;
    }
    result.flags |= recovering ? RecoveryDelay : 0;
    result.sightAllowed = view.sightOpen && !recovering && input.targetAlive;
    result.targetVisible = result.sightAllowed || view.contactAllowed;

    bool protectedControl = has(input.traits, Player) || has(input.traits, Passive) || has(input.traits, Boss);
    bool warden = has(input.traits, Warden);
    bool deafHigh = std::clamp(sanitize(input.deaf), 0.f, 1.f) >= policy.hearingMuteThreshold;
    if (warden && deafHigh && !memory.deafHigh && now >= memory.wardenCooldownUntil) {
        memory.wardenOverloadUntil = addTicks(now, policy.wardenOverload);
        memory.wardenCooldownUntil = addTicks(now, policy.wardenCooldown);
    }
    memory.deafHigh = deafHigh;
    bool overload = warden && now < memory.wardenOverloadUntil;
    result.wardenOverload = overload;
    result.flags |= overload ? WardenOverload : 0;

    if (overload) {
        result.hearingAllowed = false;
    } else if (warden || has(input.traits, Passive)) {
        result.hearingAllowed = true;
    } else {
        result.hearingAllowed = view.effectiveDeaf < policy.hearingMuteThreshold;
    }
    if (!result.hearingAllowed) result.flags |= HearingDeaf;

    if (input.targetId != 0) {
        if (memory.lastTarget != input.targetId) {
            memory.lastTarget = input.targetId;
            memory.lastSeenValid = false;
            memory.lastSeenAt = 0;
        }
        if (result.sightAllowed && input.targetAlive) {
            memory.lastSeen = input.target;
            memory.lastSeenAt = now;
            memory.lastSeenValid = true;
        }
        result.lastSeenAt = memory.lastSeenAt;
        result.lastKnown = memory.lastSeen;
        result.lastKnownValid = memory.lastSeenValid && since(now, memory.lastSeenAt) <= policy.memoryTicks;
        if (result.lastKnownValid) {
            result.memoryRemaining = policy.memoryTicks - since(now, memory.lastSeenAt);
            result.flags |= LastKnown;
        }
    }

    if (!input.targetAlive && input.targetId != 0) {
        result.targetVisible = false;
        memory.lastSeenValid = false;
        result.lastKnownValid = false;
        result.memoryRemaining = 0;
        result.interruptAttack = true;
        result.clearTarget = !protectedControl;
    } else if (overload && input.targetId != 0) {
        result.interruptAttack = true;
        result.clearTarget = true;
    } else if (!result.targetVisible && input.targetId != 0 &&
               !(has(input.traits, Player) || has(input.traits, Passive) || has(input.traits, Boss) || warden)) {
        result.interruptAttack = true;
        result.clearTarget = true;
    }

    if (has(input.traits, Player) && policy.hidePvpNames && view.smokeOccluded) result.flags |= NameTagHidden;
    if (has(input.traits, Boss) && policy.bossControlScale < 1.f) result.flags |= ControlBlocked;
    return result;
}
} // namespace bt::perception