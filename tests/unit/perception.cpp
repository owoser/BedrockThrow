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
        assert(blocked.clearTarget && blocked.interruptAttack);
        assert(blocked.lastKnownValid && blocked.lastSeenAt == 10);
        assert(blocked.memoryRemaining == 59);

        in.now = 70;
        auto edge = evaluate(memory, in, p);
        assert(edge.lastKnownValid && edge.memoryRemaining == 0);
        in.now = 71;
        auto expired = evaluate(memory, in, p);
        assert(!expired.lastKnownValid && !(expired.flags & LastKnown));

        in.smokeThickness = 0.f;
        in.now = 80;
        auto recovering = evaluate(memory, in, p);
        assert((recovering.flags & RecoveryDelay) != 0 && recovering.recoveryRemaining == 7);
        assert(!recovering.sightAllowed && !recovering.targetVisible && recovering.clearTarget);
        in.now = 86;
        assert(!evaluate(memory, in, p).sightAllowed);
        in.now = 87;
        auto recovered = evaluate(memory, in, p);
        assert(recovered.sightAllowed && recovered.targetVisible && !recovered.clearTarget);
        assert(recovered.lastSeenAt == 87);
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
        assert(!br.clearTarget && !br.interruptAttack);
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
        in.targetId = 12;
        in.traits = WardenTraits;
        in.position = {0, 0, 0};
        in.target = {5, 0, 0};
        in.now = 10;
        in.deaf = 1.f;
        auto first = evaluate(memory, in, p);
        assert(first.wardenOverload && first.interruptAttack && first.clearTarget);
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
    }

    {
        Policy p;
        Memory memory{};
        Input in{};
        in.now = 1;
        in.targetId = 20;
        in.traits = Player;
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

    std::puts("PASS: perception channels, contact, recovery, memory and special species");
}