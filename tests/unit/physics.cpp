// SPDX-License-Identifier: GPL-3.0-only
#include "config/Rules.h"
#include "state/FlightPhysics.h"
#include <cassert>
#include <cmath>
#include <cstdio>

using namespace bt::physics;

static bool near(float a, float b, float eps = .0002f) { return std::abs(a - b) <= eps; }

static int slideTicks(Config config, Surface const& surface) {
    BounceState bounce;
    Vec3 velocity{1.f, 0.f, 0.f};
    for (int tick = 0; tick < 400; ++tick) {
        velocity.y -= config.gravity;
        auto hit = collide(velocity, 1, config, surface, bounce, false);
        velocity = hit.velocity;
        if (hit.resting && velocity.x == 0.f && velocity.y == 0.f && velocity.z == 0.f) return tick + 1;
    }
    return 400;
}

int main() {
    Config defaults;
    assert(near(defaults.bounce, .24f));
    assert(near(defaults.friction, .38f));
    assert(near(defaults.waterDrag, .35f));
    assert(defaults.waterBounce == 0.f);
    assert(near(defaults.materialResponse, 1.f));
    assert(near(defaults.bounceDecay, .65f));

    bt::Rules configured;
    assert(near(configured[bt::rule::bounce], .24f));
    assert(near(configured[bt::rule::friction], .38f));
    assert(near(configured[bt::rule::waterDrag], .35f));
    assert(configured[bt::rule::waterBounce] == 0.f);
    assert(near(configured[bt::rule::materialResponse], 1.f));
    assert(near(configured[bt::rule::bounceDecay], .65f));
    configured[bt::rule::smokeLife] = 20.f;
    configured[bt::rule::smokeResidual] = 3.f;
    assert(configured[bt::rule::smokeFollow] >= 0.f);
    assert(configured.ticks(bt::rule::smokeLife) == 400u);
    assert(configured.ticks(bt::rule::smokeResidual) == 60u);

    assert(classify("minecraft:dirt") == Material::Soft);
    assert(classify("minecraft:sand") == Material::Soft);
    assert(classify("minecraft:sandstone") == Material::Hard);
    assert(classify("minecraft:mud") == Material::Soft);
    assert(classify("minecraft:white_wool") == Material::Soft);
    assert(classify("minecraft:oak_planks") == Material::Wood);
    assert(classify("minecraft:packed_ice") == Material::Ice);
    assert(classify("minecraft:slime_block") == Material::Slime);
    assert(classify("minecraft:stone") == Material::Hard);

    auto dirt = surface("minecraft:dirt");
    auto sand = surface("minecraft:sand");
    auto mud = surface("minecraft:mud");
    auto wool = surface("minecraft:white_wool");
    auto wood = surface("minecraft:oak_planks");
    auto hard = surface("minecraft:stone");
    auto ice = surface("minecraft:packed_ice");
    auto slime = surface("minecraft:slime_block");
    assert(mud.bounce < wool.bounce && wool.bounce < sand.bounce && sand.bounce < dirt.bounce);
    assert(dirt.bounce < wood.bounce && wood.bounce < hard.bounce && hard.bounce < slime.bounce);
    assert(mud.friction > wool.friction && wool.friction > sand.friction && sand.friction > dirt.friction);
    assert(ice.friction < wood.friction && wood.friction < hard.friction);
    assert(ice.bounce < hard.bounce && hard.bounce < slime.bounce);
    assert(near(hard.bounce, 1.f) && near(hard.friction, 1.f));
    auto neutral = surface("minecraft:slime_block", 0.f);
    assert(near(neutral.bounce, 1.f) && near(neutral.friction, 1.f));
    auto strong = surface("minecraft:slime_block", 2.f);
    assert(strong.bounce > slime.bounce && strong.friction > slime.friction);

    Config fresh;
    BounceState hardState;
    auto hardHit = collide({0.f, -1.f, 0.f}, 1, fresh, hard, hardState);
    assert(hardHit.bounced && near(hardHit.velocity.y, .24f) && near(hardHit.impactSpeed, 1.f));
    BounceState fragState;
    auto first = collide({0.f, -1.f, 0.f}, 1, fresh, hard, fragState);
    auto second = collide({0.f, -1.f, 0.f}, 1, fresh, hard, fragState);
    auto third = collide({0.f, -1.f, 0.f}, 1, fresh, hard, fragState);
    assert(first.bounced && second.bounced && third.bounced);
    assert(first.velocity.y > second.velocity.y && second.velocity.y > third.velocity.y &&
           third.velocity.y > .038f);
    assert(fragState.effective == 3);
    assert(near(fragState.scale, .65f * .65f * .65f));
    auto stopped = collide({0.f, -.1f, 0.f}, 1, fresh, hard, fragState);
    assert(!stopped.bounced && stopped.velocity.y == 0.f && stopped.grounded);
    assert(fragState.effective == 3);

    Config smoke{};
    smoke.bounce = .12f;
    smoke.friction = .48f;
    Config flash{};
    flash.bounce = .18f;
    flash.friction = .42f;
    BounceState a, b, c;
    auto fa = collide({0.f, -1.f, 0.f}, 1, fresh, hard, a);
    auto fb = collide({0.f, -1.f, 0.f}, 1, smoke, hard, b);
    auto fc = collide({0.f, -1.f, 0.f}, 1, flash, hard, c);
    assert(fa.velocity.y > fc.velocity.y && fc.velocity.y > fb.velocity.y);
    BounceState softState, slimeState;
    auto softHit = collide({0.f, -1.f, 0.f}, 1, fresh, mud, softState);
    auto slimeHit = collide({0.f, -1.f, 0.f}, 1, fresh, slime, slimeState);
    assert(softHit.velocity.y < first.velocity.y && slimeHit.velocity.y > first.velocity.y);

    Config trampoline{};
    trampoline.bounce = 2.f;
    trampoline.bounceDecay = 1.f;
    BounceState restState;
    auto restContact = collide({0.f, -trampoline.gravity, 0.f}, 1, trampoline, slime, restState);
    assert(!restContact.bounced && restContact.resting && restState.effective == 0);

    Config zero{};
    zero.waterBounce = 0.f;
    zero.bounce = .8f;
    BounceState zeroState;
    auto bottom = collide({.01f, -.8f, .01f}, 1, zero, hard, zeroState, true);
    assert(!bottom.bounced && bottom.velocity.y == 0.f && bottom.grounded && bottom.resting);
    assert(bottom.velocity.x == 0.f && bottom.velocity.z == 0.f);
    Config wetBounce = zero;
    wetBounce.waterBounce = .3f;
    BounceState wetState;
    auto wetBottom = collide({0.f, -.8f, 0.f}, 1, wetBounce, hard, wetState, true);
    assert(wetBottom.bounced && near(wetBottom.velocity.y, .24f) && wetState.effective == 1);

    int hardTicks = slideTicks(fresh, hard);
    int iceTicks = slideTicks(fresh, ice);
    int dirtTicks = slideTicks(fresh, dirt);
    int mudTicks = slideTicks(fresh, mud);
    assert(iceTicks > hardTicks && hardTicks > dirtTicks && dirtTicks > mudTicks);
    assert(iceTicks > 40 && mudTicks < 12);

    Config motion = fresh;
    Vec3 corner{1.2f, -.3f, 1.2f};
    BounceState cornerState;
    auto hitX = collide(corner, 4, motion, hard, cornerState);
    auto hitZ = collide(hitX.velocity, 2, motion, hard, cornerState);
    assert(hitZ.velocity.x <= 0.f && hitZ.velocity.z <= 0.f);
    float previous = length(hitZ.velocity);
    for (int i = 0; i < 40; ++i) {
        auto floor = collide({hitZ.velocity.x, -.045f, hitZ.velocity.z}, 1, motion, hard, cornerState);
        hitZ.velocity = floor.velocity;
        assert(hitZ.velocity.y == 0.f);
        assert(length(hitZ.velocity) <= previous + .0001f);
        previous = length(hitZ.velocity);
        if (floor.resting) break;
    }
    assert(hitZ.velocity.x == 0.f && hitZ.velocity.z == 0.f);
    assert(hitZ.velocity.y == 0.f);

    Vec3 air{1.f, .2f, 0.f};
    integrate(fresh, air, false);
    assert(near(air.x, 1.f) && near(air.y, .155f));
    Vec3 water{1.f, .2f, 0.f};
    integrate(fresh, water, true);
    assert(near(water.x, .65f) && near(water.z, 0.f));
    assert(water.y > 0.f && near(water.y, .155f * .65f));
    for (int i = 0; i < 60; ++i)
        integrate(fresh, water, true);
    assert(water.y < 0.f && water.y >= -waterSinkSpeed - .00001f);
    assert(water.x < .001f);

    auto submerged = firstWater(Vec3{2.5f, 3.5f, 4.5f}, Vec3{8.5f, 3.5f, 4.5f},
                                [](int x, int y, int z) { return x == 2 && y == 3 && z == 4; });
    assert(submerged && submerged->t == 0.f && submerged->x == 2);
    auto fast = firstWater(Vec3{-2.f, 10.5f, .5f}, Vec3{4.f, 10.5f, .5f},
                           [](int x, int y, int z) { return x == 0 && y == 10 && z == 0; });
    assert(fast && near(fast->t, 2.f / 6.f, .0005f) && fast->x == 0);
    assert(fast->point.x > 0.f && fast->point.x < .1f);
    auto shallow =
        firstWater(Vec3{-3.5f, 10.9f, .5f}, Vec3{4.5f, 1.1f, .5f}, [](int, int y, int) { return y == 5; });
    assert(shallow && near(shallow->t, .5f, .01f) && shallow->y == 5);
    auto diagonal = firstWater(Vec3{0.2f, 0.2f, 0.2f}, Vec3{3.8f, 3.8f, 3.8f},
                               [](int x, int y, int z) { return x == 2 && y == 2 && z == 2; });
    assert(diagonal && diagonal->x == 2 && diagonal->y == 2 && diagonal->z == 2);
    auto dry = firstWater(Vec3{0.2f, 0.2f, 0.2f}, Vec3{3.8f, 3.8f, 0.6f}, [](int, int y, int) { return y < 0; });
    assert(!dry);

    Config high;
    high.bounce = 2;
    high.materialResponse = 2;
    high.bounceDecay = 1;
    BounceState amplified;
    auto fastHit = collide({0, -5, 0}, 1, high, surface("minecraft:slime", 2), amplified);
    assert(fastHit.velocity.y == 6.f);
    Config wild{-3.f, 4.f, 4.f, 3.f, 0.f, 4.f, 4.f, 7.f, 4.f};
    auto clean = normalized(wild);
    assert(clean.gravity == 0.f && clean.drag == 1.f && clean.bounce == 2.f && clean.friction == 1.f);
    assert(clean.speed == .1f && clean.waterDrag == 1.f && clean.waterBounce == 2.f);
    assert(clean.materialResponse == 2.f && clean.bounceDecay == 1.f);

    std::puts("PASS: material responses, decaying bounces, friction sliding, corner settling, "
              "continuous water paths and water drag");
}
