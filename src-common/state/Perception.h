// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "config/Rules.h"
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <string_view>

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
    Traits targetTraits = None;
    Point position{};
    Point eye{};
    Point target{};
    Point targetEye{};
    float smokeThickness = 0.f;
    // Optional normalized occlusion load from per-volume segment rules. Negative means derive from thickness.
    float smokeLoad = -1.f;
    float blind = 0.f;
    float deaf = 0.f;
    float concuss = 0.f;
    Ticks concussHoldRemaining = 0;
    Ticks concussAge = 0;
    // A smoke rule may own contact/occlusion while a different item owns visual flash.
    float flashVisualScale = -1.f;
    float concussBossScale = -1.f;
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

enum class FlashPhase { None, HardStun, VisualConfusion, Recovery };

struct Result {
    FlashPhase flashPhase = FlashPhase::None;
    bool sightAllowed = false;
    bool hearingAllowed = false;
    bool contactAllowed = false;
    bool targetVisible = false;
    // Drops the live engine target binding while the remembered target remains valid.
    bool suppressTarget = false;
    // Clears the remembered target only when it died or its memory expired.
    bool clearTarget = false;
    bool interruptAttack = false;
    bool lastKnownValid = false;
    bool wardenOverload = false;
    std::uint32_t flags = 0;
    float controlStrength = 1.f;
    float effectiveThickness = 0.f;
    float effectiveBlind = 0.f;
    float effectiveDeaf = 0.f;
    Ticks recoveryRemaining = 0;
    Ticks memoryRemaining = 0;
    Ticks lastSeenAt = 0;
    Point lastKnown{};
};

inline void resetTargetMemory(Memory& memory, std::uint64_t target = 0) {
    memory.lastTarget = target;
    memory.lastSeen = {};
    memory.lastSeenAt = 0;
    memory.lastSeenValid = false;
    memory.blocked = false;
    memory.reopening = false;
    memory.blockedAt = 0;
    memory.reopenedAt = 0;
}

inline float sanitize(float value, float fallback = 0.f) { return std::isfinite(value) ? std::max(0.f, value) : fallback; }
inline Ticks addTicks(Ticks base, Ticks amount) {
    constexpr auto limit = (std::numeric_limits<Ticks>::max)();
    return amount > limit - base ? limit : base + amount;
}
inline Ticks since(Ticks now, Ticks then) { return now >= then ? now - then : 0; }

inline bool interruptibleGoalName(std::string_view name) {
    static constexpr std::string_view tokens[] = {
        "ranged_attack", "charge_attack", "charge_held", "melee_box_attack", "melee_attack",
        "send_event",    "summon_actor",  "sonic_boom",  "wither_random_attack", "spell",
        "cast",          "throw_potion"};
    auto contains = [&](std::string_view token) {
        if (token.empty() || token.size() > name.size()) return false;
        for (std::size_t i = 0; i + token.size() <= name.size(); ++i) {
            bool match = true;
            for (std::size_t j = 0; j < token.size(); ++j) {
                char c = name[i + j];
                if (c >= 'A' && c <= 'Z') c = static_cast<char>(c + ('a' - 'A'));
                if (c != token[j]) {
                    match = false;
                    break;
                }
            }
            if (match) return true;
        }
        return false;
    };
    for (auto token : tokens)
        if (contains(token)) return true;
    return false;
}

// The smoke module reports the exact union thickness of all volumes on the ray plus each
// individual volume thickness. Overlapping volumes therefore share one geometric cap.
inline float smokeOverlapFactor(float unionThickness, float individualThickness) {
    float u = std::isfinite(unionThickness) ? std::max(0.f, unionThickness) : 0.f;
    float s = std::isfinite(individualThickness) ? std::max(0.f, individualThickness) : 0.f;
    return s > 0.f ? std::clamp(u / s, 0.f, 1.f) : 0.f;
}

inline float combinedSmokeThickness(float unionThickness, float individualThickness, float coverThickness) {
    float u = std::isfinite(unionThickness) ? std::max(0.f, unionThickness) : 0.f;
    float c = std::isfinite(coverThickness) ? std::max(0.f, coverThickness) : 0.f;
    return std::clamp(c * smokeOverlapFactor(u, individualThickness), 0.f, u);
}

inline float combinedSmokeLoad(float unionThickness, float individualThickness, float normalizedSum) {
    float n = std::isfinite(normalizedSum) ? std::max(0.f, normalizedSum) : 0.f;
    return std::clamp(n * smokeOverlapFactor(unionThickness, individualThickness), 0.f, 1.f);
}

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
    float blindScale = input.flashVisualScale >= 0.f ? input.flashVisualScale : scale;
    out.immuneBlind = has(traits, Warden) || has(traits, Passive) || blindScale <= .0001f;
    float thickness = sanitize(input.smokeThickness, std::numeric_limits<float>::infinity());
    if (!std::isfinite(thickness)) thickness = 0.f;
    out.effectiveThickness = thickness * scale;
    float blind = std::clamp(sanitize(input.blind), 0.f, 1.f);
    out.effectiveBlind = out.immuneBlind ? 0.f : blind * blindScale;
    out.effectiveDeaf = std::clamp(sanitize(input.deaf), 0.f, 1.f) * std::clamp(policy.hearingWeight, 0.f, 2.f);
    if (input.smokeLoad >= 0.f) {
        out.smokeOccluded = !std::isnan(input.smokeLoad) && input.smokeLoad >= 1.f;
        out.immuneSmoke = !std::isnan(input.smokeLoad) && input.smokeLoad <= 0.f;
    } else {
        out.smokeOccluded = !out.immuneSmoke && out.effectiveThickness >= std::max(.05f, policy.minThickness);
    }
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
    result.controlStrength = has(input.traits, Boss) ? std::clamp(policy.bossControlScale, 0.f, 1.f) : 1.f;
    result.flags |= view.smokeOccluded ? SmokeOccluded : 0;
    result.flags |= view.visualBlinded ? VisualBlinded : 0;
    result.flags |= view.contactAllowed ? ContactSense : 0;

    if (input.targetId != 0 && memory.lastTarget != input.targetId) resetTargetMemory(memory, input.targetId);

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

    bool warden = has(input.traits, Warden);
    bool deafHigh = warden && view.effectiveDeaf >= policy.hearingMuteThreshold;
    if (now >= memory.wardenOverloadUntil) memory.wardenOverloadUntil = 0;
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

    if (input.targetId != 0 && result.sightAllowed && input.targetAlive) {
        memory.lastSeen = input.target;
        memory.lastSeenAt = now;
        memory.lastSeenValid = true;
    }
    if (memory.lastTarget != 0) {
        result.lastSeenAt = memory.lastSeenAt;
        result.lastKnown = memory.lastSeen;
        result.lastKnownValid = memory.lastSeenValid && since(now, memory.lastSeenAt) <= policy.memoryTicks;
        if (result.lastKnownValid) {
            result.memoryRemaining = policy.memoryTicks - since(now, memory.lastSeenAt);
            result.flags |= LastKnown;
        }
    }

    bool observerImmune = has(input.traits, Player) || has(input.traits, Passive);
    bool bossExempt = has(input.traits, Boss) && result.controlStrength <= 0.f;
    bool wardenExempt = warden && !overload;
    // Use the real channel clock, never the first AI scan. At default hold=1s a
    // qualifying impact interrupts for 0.5–1s. Custom holds are capped at 1.5s.
    bool concussExempt = has(input.traits, Boss) &&
                         (input.concussBossScale >= 0.f ? input.concussBossScale <= 0.f : bossExempt);
    bool concussInterrupt = sanitize(input.concuss) >= .5f && input.concussHoldRemaining > 0 &&
                            input.concussAge < 30 && !observerImmune && !concussExempt;
    if (concussInterrupt)
        result.flashPhase = FlashPhase::HardStun;
    else if (view.visualBlinded)
        result.flashPhase = FlashPhase::VisualConfusion;
    else if (input.concuss > 0.f || input.blind > 0.f)
        result.flashPhase = FlashPhase::Recovery;

    if (!input.targetAlive && input.targetId != 0) {
        resetTargetMemory(memory);
        result.targetVisible = false;
        result.lastKnownValid = false;
        result.lastKnown = {};
        result.lastSeenAt = 0;
        result.memoryRemaining = 0;
        result.suppressTarget = true;
        result.clearTarget = true;
        result.interruptAttack = false;
    } else if (overload && input.targetId != 0) {
        result.interruptAttack = true;
        result.suppressTarget = true;
        result.clearTarget = !result.lastKnownValid;
    } else if (input.targetId != 0 && input.targetAlive && !result.targetVisible && !observerImmune && !wardenExempt &&
               !bossExempt) {
        result.suppressTarget = true;
        result.interruptAttack = !bossExempt;
        result.clearTarget = !result.lastKnownValid;
    }
    if (concussInterrupt && input.targetId != 0 && input.targetAlive) result.interruptAttack = true;

    if (has(input.targetTraits, Player) && policy.hidePvpNames && view.smokeOccluded)
        result.flags |= NameTagHidden;
    if (has(input.traits, Boss) && result.controlStrength < 1.f) result.flags |= ControlBlocked;
    return result;
}
} // namespace bt::perception