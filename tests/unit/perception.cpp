// SPDX-License-Identifier: GPL-3.0-only
#include "../../src-common/state/Perception.h"
#include <cassert>
#include <cmath>
#include <cstdio>
#include <limits>

int main() {
    using namespace bt;
    using namespace bt::perception;

    {
        Policy p = Policy::fromRules(Rules{});
        assert(p.minThickness == 1.f && p.visionWeight == 1.f && p.hearingWeight == 1.f);
        assert(p.contactRadius == 1.5f && p.memoryTicks == 60 && p.recoveryTicks == 7 && p.scanInterval == 4);
        assert(p.undeadScale == 1.f && p.rangedScale == 1.f && p.casterScale == 1.f);
        assert(p.wardenVision == 0.f && p.wardenCooldown == 240 && p.bossControlScale == 0.f);
        assert(p.passiveVision == 0.f && p.hidePvpNames);
    }

    {
        Policy p;
        Memory memory{};
        Input in{};
        in.now = 10;
        in.targetId = 7;
        in.traits = MonsterMelee;
        in.position = {0, 0, 0};
        in.target = {5, 0, 0};
        in.smokeThickness = 0.f;
        auto r = evaluate(memory, in, p);
        assert(r.sightAllowed && r.targetVisible && !r.clearTarget && !r.interruptAttack);
        assert(r.lastKnownValid && r.lastSeenAt == 10);
    }

    {
        Policy p;
        Memory memory{};
        Input in{};
        in.targetId = 11;
        in.traits = MonsterMelee;
        in.position = {0, 0, 0};
        in.target = {5, 0, 0};

        in.now = 10;
        assert(evaluate(memory, in, p).sightAllowed);
        in.now = 11;
        in.smokeThickness = 1.f;
        auto blocked = evaluate(memory, in, p);
        assert((blocked.flags & SmokeOccluded) != 0);
        assert(!blocked.sightAllowed && !blocked.targetVisible);
        assert(blocked.suppressTarget && blocked.interruptAttack && !blocked.clearTarget);
        assert(blocked.lastKnownValid && blocked.lastSeenAt == 10);
        assert(blocked.memoryRemaining == 59);

        in.now = 70;
        auto edge = evaluate(memory, in, p);
        assert(edge.lastKnownValid && edge.memoryRemaining == 0 && !edge.clearTarget);
        in.now = 71;
        auto expired = evaluate(memory, in, p);
        assert(!expired.lastKnownValid && expired.clearTarget && !(expired.flags & LastKnown));
    }

    {
        Policy p;
        Memory memory{};
        Input in{};
        in.targetId = 12;
        in.traits = MonsterMelee;
        in.position = {0, 0, 0};
        in.target = {5, 0, 0};
        in.now = 10;
        assert(evaluate(memory, in, p).sightAllowed);
        in.now = 11;
        in.smokeThickness = 1.f;
        assert(evaluate(memory, in, p).interruptAttack);
        in.now = 12;
        in.smokeThickness = 0.f;
        auto recovering = evaluate(memory, in, p);
        assert((recovering.flags & RecoveryDelay) != 0 && recovering.recoveryRemaining == 7);
        assert(recovering.suppressTarget && !recovering.sightAllowed && !recovering.targetVisible);
        assert(!recovering.clearTarget && recovering.lastKnownValid);
        in.now = 18;
        assert(!evaluate(memory, in, p).sightAllowed);
        in.now = 19;
        auto recovered = evaluate(memory, in, p);
        assert(recovered.sightAllowed && recovered.targetVisible && !recovered.clearTarget);
        assert(!recovered.suppressTarget && recovered.lastSeenAt == 19);
    }

    {
        Policy p;
        Memory memory{};
        Input in{};
        in.targetId = 3;
        in.traits = MonsterMelee;
        in.position = {0, 0, 0};
        in.target = {1.4f, 0, 0};
        in.smokeThickness = 2.f;
        auto contact = evaluate(memory, in, p);
        assert(contact.contactAllowed && !contact.sightAllowed && contact.targetVisible);
        assert(!contact.clearTarget && (contact.flags & ContactSense) != 0);
        Memory hookMemory{};
        in.targetId = 0;
        auto hookContact = evaluate(hookMemory, in, p);
        assert(hookContact.contactAllowed && hookContact.targetVisible);
        in.targetId = 3;

        in.traits = UndeadRanged;
        auto ranged = evaluate(memory, in, p);
        assert(!ranged.contactAllowed && !ranged.sightAllowed && !ranged.targetVisible);
        assert(ranged.clearTarget && ranged.interruptAttack);
    }

    {
        Policy p;
        const Traits ordinary[] = {UndeadMelee, UndeadRanged, RangedMob, CasterMob, SpiderMob, CreeperMob,
                                   EndermanMob};
        for (auto traits : ordinary) {
            Memory memory{};
            Input in{};
            in.now = 20;
            in.targetId = 40 + traits;
            in.traits = traits;
            in.position = {0, 0, 0};
            in.target = {5, 0, 0};
            in.smokeThickness = 1.1f;
            auto r = evaluate(memory, in, p);
            assert((r.flags & SmokeOccluded) != 0);
            assert(r.clearTarget && r.interruptAttack);
            assert(!r.sightAllowed && !r.targetVisible);
        }
    }

    {
        Rules rules;
        rules[rule::perceptionMemory] = 2.f;
        assert(Policy::fromRules(rules).memoryTicks == 40);
        rules[rule::perceptionMemory] = 4.f;
        assert(Policy::fromRules(rules).memoryTicks == 80);
        rules[rule::perceptionRecovery] = .5f;
        assert(Policy::fromRules(rules).recoveryTicks == 10);
        rules[rule::perceptionScan] = 7.f;
        assert(Policy::fromRules(rules).scanInterval == 7);
    }
    {
        Policy p;
        Input base{};
        base.now = 100;
        base.targetId = 4;
        base.position = {0, 0, 0};
        base.target = {8, 0, 0};
        base.smokeThickness = 1.f;

        Memory wardenMemory{};
        auto warden = base;
        warden.traits = WardenTraits;
        auto wr = evaluate(wardenMemory, warden, p);
        assert(!wr.sightAllowed || wr.effectiveThickness == 0.f);
        assert(wr.effectiveThickness == 0.f && !(wr.flags & SmokeOccluded));
        assert(!wr.clearTarget && !wr.interruptAttack);

        Memory passiveMemory{};
        auto passive = base;
        passive.traits = Passive;
        auto pr = evaluate(passiveMemory, passive, p);
        assert(pr.sightAllowed && !pr.clearTarget);

        Memory bossMemory{};
        auto boss = base;
        boss.traits = BossMelee;
        auto br = evaluate(bossMemory, boss, p);
        assert(!br.sightAllowed && (br.flags & ControlBlocked) != 0);
        assert(!br.suppressTarget && !br.interruptAttack && !br.clearTarget);

        Policy half = p;
        half.bossControlScale = .5f;
        Memory halfMemory{};
        auto seen = boss;
        seen.now = 1;
        seen.smokeThickness = 0.f;
        assert(evaluate(halfMemory, seen, half).sightAllowed);
        seen.now = 2;
        seen.smokeThickness = 1.f;
        auto halfBlocked = evaluate(halfMemory, seen, half);
        assert(halfBlocked.suppressTarget && halfBlocked.interruptAttack);
        assert(halfBlocked.controlStrength == .5f);
        assert(halfBlocked.lastKnownValid && halfBlocked.memoryRemaining == 59);
        seen.now = 62;
        auto halfExpired = evaluate(halfMemory, seen, half);
        assert(!halfExpired.lastKnownValid && halfExpired.clearTarget);

        Policy full = p;
        full.bossControlScale = 1.f;
        Memory fullMemory{};
        seen.now = 1;
        seen.smokeThickness = 0.f;
        evaluate(fullMemory, seen, full);
        seen.now = 2;
        seen.smokeThickness = 1.f;
        auto fullBlocked = evaluate(fullMemory, seen, full);
        assert(fullBlocked.lastKnownValid && fullBlocked.memoryRemaining == 59);

        Memory switchMemory{};
        Input first{};
        first.now = 1;
        first.targetId = 200;
        first.traits = MonsterMelee;
        first.position = {0, 0, 0};
        first.target = {5, 0, 0};
        evaluate(switchMemory, first, p);
        first.now = 2;
        first.smokeThickness = 1.f;
        assert(evaluate(switchMemory, first, p).suppressTarget);
        Input second = first;
        second.now = 3;
        second.targetId = 201;
        second.smokeThickness = 0.f;
        auto switched = evaluate(switchMemory, second, p);
        assert(switched.sightAllowed && !switched.suppressTarget);
        assert(switchMemory.lastTarget == 201 && !switchMemory.blocked);
    }

    {
        Policy p;
        Memory memory{};
        Input in{};
        in.now = 10;
        in.targetId = 9;
        in.traits = MonsterMelee;
        in.position = {0, 0, 0};
        in.target = {6, 0, 0};
        in.blind = 1.f;
        auto blindOnly = evaluate(memory, in, p);
        assert(!blindOnly.sightAllowed && blindOnly.hearingAllowed);
        assert((blindOnly.flags & VisualBlinded) != 0 && !(blindOnly.flags & HearingDeaf));

        Memory deafMemory{};
        in.blind = 0.f;
        in.deaf = 1.f;
        auto deafOnly = evaluate(deafMemory, in, p);
        assert(deafOnly.sightAllowed && !deafOnly.hearingAllowed);
        assert((deafOnly.flags & HearingDeaf) != 0 && !(deafOnly.flags & VisualBlinded));
    }

    {
        Policy p;
        Memory memory{};
        Input in{};
        in.now = 10;
        in.targetId = 91;
        in.traits = RangedMob;
        in.position = {0, 0, 0};
        in.target = {6, 0, 0};
        auto calm = evaluate(memory, in, p);
        assert(calm.sightAllowed && !calm.interruptAttack);
        in.now = 11;
        in.concuss = .6f;
        in.concussHoldRemaining = 12;
        auto shaken = evaluate(memory, in, p);
        assert(shaken.sightAllowed && shaken.targetVisible && shaken.interruptAttack);
        assert(!shaken.suppressTarget && !shaken.clearTarget);
        assert(shaken.flashPhase == FlashPhase::HardStun);
        Input tail = in;
        tail.concussHoldRemaining = 0;
        auto fading = evaluate(memory, tail, p);
        assert(!fading.interruptAttack && fading.flashPhase == FlashPhase::Recovery);
        tail.blind = .8f;
        auto confused = evaluate(memory, tail, p);
        assert(confused.suppressTarget && confused.flashPhase == FlashPhase::VisualConfusion);
        tail = in;
        tail.concussAge = 30;
        Memory fresh{};
        assert(!evaluate(fresh, tail, p).interruptAttack);
        tail.concussAge = 0;
        tail.concuss = .49f;
        assert(!evaluate(fresh, tail, p).interruptAttack);

        Policy bossZero = p;
        Memory bossMemory{};
        auto boss = in;
        boss.traits = BossMelee;
        boss.targetId = 92;
        auto exempt = evaluate(bossMemory, boss, bossZero);
        assert(!exempt.suppressTarget && !exempt.interruptAttack && !exempt.clearTarget);

        Memory passiveMemory{};
        auto passive = in;
        passive.traits = Passive;
        passive.targetId = 93;
        auto passiveResult = evaluate(passiveMemory, passive, p);
        assert(passiveResult.sightAllowed && !passiveResult.interruptAttack);
    }

    {
        assert(std::fabs(smokeOverlapFactor(.5f, 1.f) - .5f) < 1e-6f);
        assert(std::fabs(combinedSmokeThickness(.5f, 1.f, 1.f) - .5f) < 1e-6f);
        assert(std::fabs(combinedSmokeLoad(.5f, 1.f, 1.f) - .5f) < 1e-6f);
        assert(std::fabs(combinedSmokeThickness(1.f, 1.f, 1.f) - 1.f) < 1e-6f);
        assert(combinedSmokeLoad(1.f, 1.f, 1.f) == 1.f);
        assert(std::fabs(combinedSmokeThickness(.375f, .5f, .5f) - .375f) < 1e-6f);
        assert(std::fabs(combinedSmokeThickness(.5f, 1.f, .5f) - .25f) < 1e-6f);
        assert(combinedSmokeThickness(0.f, 1.f, 1.f) == 0.f);
        assert(combinedSmokeLoad(1.f, 1.f, std::numeric_limits<float>::quiet_NaN()) == 0.f);
        Input overlap{};
        overlap.traits = MonsterMelee;
        overlap.smokeThickness = .5f;
        overlap.smokeLoad = .5f;
        assert(!visibility(overlap, Policy{}).smokeOccluded);
        Input separated{};
        separated.traits = MonsterMelee;
        separated.smokeThickness = 1.f;
        separated.smokeLoad = 1.f;
        assert(visibility(separated, Policy{}).smokeOccluded);
    }

    {
        Policy p;
        Memory memory{};
        Input in{};
        in.targetId = 12;
        in.traits = WardenTraits;
        in.position = {0, 0, 0};
        in.target = {5, 0, 0};
        in.now = 10;
        in.deaf = 1.f;
        auto first = evaluate(memory, in, p);
        assert(first.wardenOverload && first.interruptAttack && first.suppressTarget && !first.clearTarget);
        assert(!first.hearingAllowed);
        in.now = 11;
        assert(evaluate(memory, in, p).wardenOverload);
        in.now = 40;
        assert(!evaluate(memory, in, p).wardenOverload);
        in.deaf = 0.f;
        in.now = 41;
        evaluate(memory, in, p);
        in.deaf = 1.f;
        in.now = 100;
        assert(!evaluate(memory, in, p).wardenOverload);
        in.deaf = 0.f;
        in.now = 101;
        evaluate(memory, in, p);
        in.deaf = 1.f;
        in.now = 250;
        assert(evaluate(memory, in, p).wardenOverload);
    }

    {
        Rules rules;
        rules[rule::perceptionVision] = 200.f;
        rules[rule::undeadSense] = 50.f;
        Policy p = Policy::fromRules(rules);
        Input in{};
        in.traits = UndeadRanged;
        in.smokeThickness = .6f;
        auto v = visibility(in, p);
        assert(std::fabs(v.effectiveThickness - .6f * 2.f * .5f * 1.f) < 1e-5f);
        in.smokeThickness = 1.f;
        assert(visibility(in, p).smokeOccluded);

        rules[rule::perceptionVision] = 0.f;
        p = Policy::fromRules(rules);
        in.smokeThickness = 8.f;
        auto immune = visibility(in, p);
        assert(immune.immuneSmoke && !immune.smokeOccluded);

        Rules blindRules;
        blindRules[rule::undeadSense] = 200.f;
        Policy blindPolicy = Policy::fromRules(blindRules);
        Input blindInput{};
        blindInput.traits = UndeadMelee;
        blindInput.blind = .20f;
        auto blindView = visibility(blindInput, blindPolicy);
        assert(std::fabs(blindView.effectiveBlind - .40f) < 1e-6f && blindView.visualBlinded);
    }

    {
        Policy p;
        Input in{};
        in.traits = MonsterMelee;
        in.smokeThickness = 2.f;
        in.smokeLoad = .99f;
        assert(!visibility(in, p).smokeOccluded);
        in.smokeLoad = 1.f;
        assert(visibility(in, p).smokeOccluded);
        in.smokeLoad = 0.f;
        assert(visibility(in, p).immuneSmoke && !visibility(in, p).smokeOccluded);
    }

    {
        Policy p;
        Memory memory{};
        Input in{};
        in.now = 1;
        in.targetId = 20;
        in.traits = MonsterMelee;
        in.targetTraits = Player;
        in.position = {0, 0, 0};
        in.target = {4, 0, 0};
        in.smokeThickness = 1.f;
        auto hidden = evaluate(memory, in, p);
        assert((hidden.flags & NameTagHidden) != 0);
        p.hidePvpNames = false;
        auto shown = evaluate(memory, in, p);
        assert(!(shown.flags & NameTagHidden));
    }

    {
        Policy p;
        Memory memory{};
        Input in{};
        in.now = 5;
        in.targetId = 30;
        in.traits = MonsterMelee;
        in.position = {0, 0, 0};
        in.target = {4, 0, 0};
        in.smokeThickness = std::numeric_limits<float>::quiet_NaN();
        auto r = evaluate(memory, in, p);
        assert(std::isfinite(r.effectiveThickness) && std::isfinite(r.effectiveBlind));
        assert(r.sightAllowed);

        in.targetId = 30;
        in.targetAlive = false;
        in.smokeThickness = 0.f;
        auto dead = evaluate(memory, in, p);
        assert(!dead.targetVisible && !dead.contactAllowed && dead.clearTarget && !dead.lastKnownValid);
        in.targetAlive = true;
        in.smokeThickness = 1.f;
        in.targetId = 31;
        in.smokeThickness = 1.f;
        auto switched = evaluate(memory, in, p);
        assert(switched.clearTarget && !switched.lastKnownValid);
    }

    {
        Policy p;
        Memory memory{};
        Input in{};
        in.now = 10;
        in.targetId = 77;
        in.traits = MonsterMelee;
        in.position = {0, 0, 0};
        in.target = {5, 0, 0};
        assert(evaluate(memory, in, p).sightAllowed);
        in.now = 11;
        in.smokeThickness = 1.f;
        assert(evaluate(memory, in, p).suppressTarget);
        in.now = 12;
        in.targetId = 0;
        in.smokeThickness = 0.f;
        auto recovering = evaluate(memory, in, p);
        assert((recovering.flags & RecoveryDelay) != 0);
        assert(recovering.lastKnownValid && !recovering.clearTarget);
        in.now = 19;
        auto recovered = evaluate(memory, in, p);
        assert(recovered.sightAllowed && recovered.lastSeenAt == 10);
        in.targetAlive = false;
        in.targetId = 77;
        in.now = 20;
        auto dead = evaluate(memory, in, p);
        assert(dead.clearTarget && !memory.blocked && memory.lastTarget == 0);
    }
    {
        Policy p;
        Memory negativeId{};
        Input in{};
        in.now = 5;
        in.targetId = static_cast<std::uint64_t>(static_cast<std::int64_t>(-1234567));
        in.traits = UndeadMelee;
        in.position = {0, 0, 0};
        in.target = {4, 0, 0};
        assert(evaluate(negativeId, in, p).sightAllowed);
        in.now = 6;
        in.smokeThickness = 1.f;
        auto blocked = evaluate(negativeId, in, p);
        assert(blocked.suppressTarget && blocked.lastKnownValid && !blocked.clearTarget);
    }

    {
        Policy p;
        Memory memory{};
        Input warden{};
        warden.targetId = 33;
        warden.traits = WardenTraits;
        warden.position = {0, 0, 0};
        warden.target = {5, 0, 0};
        warden.now = 10;
        warden.deaf = 1.f;
        assert(evaluate(memory, warden, p).wardenOverload);
        Input next = warden;
        next.targetId = 34;
        next.now = 11;
        next.deaf = 0.f;
        evaluate(memory, next, p);
        next.now = 50;
        next.deaf = 1.f;
        assert(!evaluate(memory, next, p).wardenOverload);
        next.now = 249;
        next.deaf = 0.f;
        evaluate(memory, next, p);
        next.now = 250;
        next.deaf = 1.f;
        assert(evaluate(memory, next, p).wardenOverload);
    }
    {
        assert(interruptibleGoalName("minecraft:behavior.ranged_attack"));
        assert(interruptibleGoalName("Minecraft:Behavior.Send_Event"));
        assert(interruptibleGoalName("minecraft:behavior.charge_held_item"));
        assert(interruptibleGoalName("minecraft:behavior.sonic_boom"));
        assert(interruptibleGoalName("minecraft:behavior.evoker_spell"));
        assert(!interruptibleGoalName("minecraft:behavior.random_stroll"));
        assert(!interruptibleGoalName(""));
    }
    std::puts("PASS: perception overlap, concuss, exemptions, suppression, memory and special species");
}