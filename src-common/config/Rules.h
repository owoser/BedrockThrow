// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <string_view>
namespace bt {
enum Kind : int { Frag, Smoke, Flash, Bottle, Unknown };
inline constexpr std::array ids{"bedrock_throw:m67_frag", "bedrock_throw:m18_smoke", "bedrock_throw:m84_flash",
                                "bedrock_throw:molotov"};
inline constexpr std::array actors{"bedrock_throw:m67_flight", "bedrock_throw:m18_flight",
                                   "bedrock_throw:m84_flight", "bedrock_throw:molotov_flight"};
inline Kind identify(std::string_view id) { return Kind(std::find(ids.begin(), ids.end(), id) - ids.begin()); }
namespace rule {
// The editor, disk format and network snapshot use this single field table.
// Seconds use 0.05 s units at the simulation boundary.
enum Page { General, M67, M18, M84, Molotov, Debug, Physics, Perception };
// clang-format off
#define BT_FIELDS(X) \
 X(enabled,General,"启用投掷物",1,0,1,1) \
 X(survival,General,"生存消耗",1,0,1,1) \
 X(creative,General,"创造消耗",0,0,1,1) \
 X(self,General,"影响投掷者本人",1,0,1,1) \
 X(affectCreative,General,"影响创造模式玩家",1,0,1,1) \
 X(team,General,"友军伤害",1,0,1,1) \
 X(players,General,"影响玩家",1,0,1,1) \
 X(mobs,General,"影响生物",1,0,1,1) \
 X(blocks,General,"允许破坏方块",0,0,1,1) \
 X(fire,General,"允许真实火焰（可能蔓延）",0,0,1,1) \
 X(cooldown,General,"冷却（秒）",.5,0,10,.05) \
 X(limit,General,"同时存在上限",96,1,192,1) \
 X(maxDamage,M67,"最大伤害",30,0,200,1) \
 X(minDamage,M67,"边缘伤害",2,0,200,1) \
 X(radius,M67,"爆炸半径（格）",8,1,32,.5) \
 X(fuse,M67,"引信（秒）",3.5,.5,10,.05) \
 X(cook,M67,"允许温雷",1,0,1,1) \
 X(kill,M67,"启用近距离必杀",1,0,1,1) \
 X(killRadius,M67,"必杀半径（格）",2,0,32,.5) \
 X(pierce,M67,"必杀无视护甲",1,0,1,1) \
 X(curve,M67,"距离衰减",0,0,2,1) \
 X(armor,M67,"护甲减伤",1,0,1,1) \
 X(cover,M67,"墙体遮挡",1,0,1,1) \
 X(push,M67,"击退倍率",0,0,4,.1) \
 X(breakBlocks,M67,"破坏方块",0,0,1,1) \
 X(breakRadius,M67,"破坏强度（原版爆炸半径参数）",3,.5,8,.5) \
 X(selfFrag,M67,"影响投掷者本人",1,0,1,1) \
 X(creativeFrag,M67,"影响创造模式玩家",1,0,1,1) \
 X(smokeFuse,M18,"引信（秒）",1.5,.5,10,.05) \
 X(smokeCook,M18,"允许温雷",1,0,1,1) \
 X(early,M18,"停稳提前启烟",0,0,1,1) \
 X(smokeRadius,M18,"烟雾半径（格）",6,1,12,.5) \
 X(smokeLife,M18,"总时长（秒）",20,1,60,.5) \
 X(grow,M18,"扩散（秒）",2,0,10,.5) \
 X(fade,M18,"消散（秒）",3,0,10,.5) \
 X(density,M18,"浓度（%）",100,10,100,5) \
 X(tint,M18,"烟雾颜色",0,0,3,1) \
 X(aiCover,M18,"向宿主提供烟雾遮挡",1,0,1,1) \
 X(selfSmoke,M18,"影响投掷者本人",1,0,1,1) \
 X(creativeSmoke,M18,"影响创造模式玩家",1,0,1,1) \
 X(flashFuse,M84,"引信（秒）",1.5,.5,10,.05) \
 X(flashCook,M84,"允许温雷",1,0,1,1) \
 X(flashRadius,M84,"生效半径（格）",16,1,40,.5) \
 X(blind,M84,"致盲（秒）",4,0,10,.1) \
 X(ringing,M84,"耳鸣（秒）",6,0,10,.1) \
 X(back,M84,"背对强度（%）",12,0,100,1) \
 X(distance,M84,"距离衰减",1,0,1,1) \
 X(facing,M84,"朝向判定",1,0,1,1) \
 X(walls,M84,"墙体遮挡",1,0,1,1) \
 X(selfFlash,M84,"影响投掷者本人",1,0,1,1) \
 X(creativeFlash,M84,"影响创造模式玩家",1,0,1,1) \
 X(impact,Molotov,"撞击伤害",4,0,50,1) \
 X(burnRadius,Molotov,"燃烧半径（格）",4,1,8,.5) \
 X(splashUp,Molotov,"向上飞溅（格）",2,0,6,1) \
 X(flowDown,Molotov,"向下流淌（格）",8,0,16,1) \
 X(wallFire,Molotov,"墙面附着燃烧",1,0,1,1) \
 X(drip,Molotov,"燃液滴落",1,0,1,1) \
 X(bottlePush,Molotov,"撞击击退",0,0,1,1) \
 X(burnLife,Molotov,"区域时间（秒）",10,1,45,.5) \
 X(burnDamage,Molotov,"每次伤害",2,0,40,1) \
 X(interval,Molotov,"伤害间隔（秒）",.5,.1,5,.05) \
 X(ignitePlayer,Molotov,"点燃玩家",1,0,1,1) \
 X(igniteMob,Molotov,"点燃生物",1,0,1,1) \
 X(afterburn,Molotov,"离开后燃烧（秒）",3,0,15,1) \
 X(igniteBlocks,Molotov,"点燃方块（遵循世界火焰蔓延规则）",0,0,1,1) \
 X(destroy,Molotov,"破坏方块",0,0,1,1) \
 X(water,Molotov,"遇水熄灭",1,0,1,1) \
 X(selfBottle,Molotov,"影响投掷者本人",1,0,1,1) \
 X(creativeBottle,Molotov,"影响创造模式玩家",1,0,1,1) \
 X(unlimited,Debug,"无限投掷",0,0,1,1) \
 X(noCooldown,Debug,"免冷却",0,0,1,1) \
 X(trail,Debug,"轨迹标记",0,0,1,1) \
 X(range,Debug,"范围标记",0,0,1,1) \
 X(testShield,Debug,"测试免伤（仅自己，本次连接）",0,0,1,1) \
 X(numbers,Debug,"实际扣血提示",0,0,1,1) \
 X(bounce,Physics,"反弹系数",0.24,0,2,0.01) \
 X(friction,Physics,"表面摩擦",0.38,0,1,0.01) \
 X(waterDrag,Physics,"水中阻力",0.35,0,1,0.01) \
 X(waterBounce,Physics,"水下反弹系数",0,0,2,0.01) \
 X(materialResponse,Physics,"材质影响倍率",1,0,2,0.01) \
 X(bounceDecay,Physics,"连续反弹保留比例",0.65,0,1,0.01) \
 X(smokeFollow,M18,"烟雾释放模式",0,0,1,1) \
 X(smokeEmitter,M18,"喷口烟流",1,0,1,1) \
 X(smokeRetain,M18,"放烟结束后保留弹体",1,0,1,1) \
 X(smokeResidual,M18,"弹体残留时间（秒）",3,0,15,0.5) \
 X(ceilingFire,Molotov,"方块底面燃烧",1,0,1,1) \
 X(ceilingRadius,Molotov,"底面扩散半径（格）",2,0,4,1) \
 X(ceilingLife,Molotov,"底面燃烧时间（秒）",4,0.5,45,0.5) \
 X(ceilingLight,Molotov,"底面火光",1,0,1,1) \
 X(smokeVoxelSize,M18,"体素边长（格）",0.5,0.25,1,0.25) \
 X(smokeHeight,M18,"烟雾有效高度（格）",5,0.5,12,0.5) \
 X(smokeVoxels,M18,"单烟团体素预算",4096,256,4096,256) \
 X(smokeActive,M18,"每作用域活跃烟团上限",32,1,32,1) \
 X(smokeCarveRadius,M18,"射线挖洞半径（格）",0.5,0.25,2,0.05) \
 X(smokeCarveHold,M18,"射线挖洞保持（秒）",0.6,0,5,0.1) \
 X(smokeCarveRefill,M18,"射线挖洞回填（秒）",0.4,0,5,0.1) \
 X(smokeWalkRadius,M18,"穿行扰动半径（格）",0.75,0.25,2,0.05) \
 X(smokeWalkStrength,M18,"穿行降浓（%）",35,0,100,5) \
 X(smokeWalkRefill,M18,"穿行回填（秒）",0.5,0,5,0.1) \
 X(dispelRadius,M67,"烟雾驱散半径（格）",3.5,0,12,0.5) \
 X(dispelStrength,M67,"烟雾驱散强度（%）",100,0,100,5) \
 X(dispelHold,M67,"烟雾驱散保持（秒）",2.5,0,10,0.5) \
 X(dispelRefill,M67,"烟雾驱散回填（秒）",0.8,0,10,0.1) \
 X(flashFullRadius,M84,"满效半径（格）",4,0,40,0.5) \
 X(flashConcussRadius,M84,"震荡半径（格）",6.5,0,40,0.5) \
 X(blindHold,M84,"视觉满压保持（秒）",1.8,0,10,0.1) \
 X(blindFade,M84,"视觉渐退（秒）",2,0,10,0.1) \
 X(blindCap,M84,"视觉连续上限（秒）",4.5,0,15,0.1) \
 X(deafHold,M84,"听觉满压保持（秒）",2,0,10,0.1) \
 X(deafRecover,M84,"听觉恢复（秒）",3.5,0,10,0.1) \
 X(deafCap,M84,"听觉连续上限（秒）",6.5,0,15,0.1) \
 X(concussHold,M84,"震荡保持（秒）",1,0,10,0.1) \
 X(concussRecover,M84,"震荡恢复（秒）",2,0,10,0.1) \
 X(concussSlow,M84,"震荡最大减速（%）",40,0,100,5) \
 X(glassVision,M84,"玻璃视觉透射（%）",85,0,100,5) \
 X(glassHearing,M84,"玻璃听觉透射（%）",95,0,100,5) \
 X(glassConcuss,M84,"玻璃震荡透射（%）",90,0,100,5) \
 X(smokeFlashScale,M84,"烟雾视觉透射（%）",35,0,100,5) \
 X(playerControlScale,M84,"玩家控制强度（%）",100,0,100,5) \
 X(allyControlScale,M84,"友军控制强度（%）",100,0,100,5) \
 X(perceptionThickness,Perception,"遮挡参考厚度（格）",1,0.25,8,0.05) \
 X(perceptionVision,Perception,"视觉权重（%）",100,0,200,5) \
 X(perceptionHearing,Perception,"听觉权重（%）",100,0,200,5) \
 X(perceptionContact,Perception,"近战接触反制半径（格）",1.5,0,8,0.1) \
 X(perceptionMemory,Perception,"最后目击记忆（秒）",3,0,10,0.1) \
 X(perceptionRecovery,Perception,"重新发现延迟（秒）",0.35,0,5,0.05) \
 X(perceptionScan,Perception,"AI 扫描间隔（刻）",4,1,20,1) \
 X(undeadSense,Perception,"亡灵类感知缩放（%）",100,0,200,5) \
 X(rangedSense,Perception,"远程类感知缩放（%）",100,0,200,5) \
 X(casterSense,Perception,"施法类感知缩放（%）",100,0,200,5) \
 X(spiderSense,Perception,"蜘蛛感知缩放（%）",100,0,200,5) \
 X(creeperSense,Perception,"苦力怕感知缩放（%）",100,0,200,5) \
 X(endermanSense,Perception,"末影人感知缩放（%）",100,0,200,5) \
 X(wardenVision,Perception,"监守者烟雾视觉（%）",0,0,100,5) \
 X(wardenCooldown,Perception,"监守者声波冷却（秒）",12,0,60,1) \
 X(bossStunScale,Perception,"Boss 控制缩放（%）",0,0,100,5) \
 X(passiveSense,Perception,"被动生物烟雾视觉（%）",0,0,100,5) \
 X(pvpHideName,Perception,"遮挡烟外 PvP 名牌",1,0,1,1) \
 X(smokeHidePlayers,General,"烟雾中隐藏玩家（已停用）",0,0,1,1) \
 X(smokeHideMobs,General,"烟雾中隐藏生物（已停用）",0,0,1,1) \
 X(smokeHideOutlines,General,"烟雾中隐藏轮廓",1,0,1,1)

// clang-format on
#define BT_ENUM(key, ...) key,
enum Key { BT_FIELDS(BT_ENUM) count };
#undef BT_ENUM
struct Field {
    Key key;
    char const* name;
    Page page;
    char const* title;
    float initial, lo, hi, step;
    bool toggle() const { return hi == 1 && lo == 0 && step == 1; }
};
#define BT_DESC(k, p, t, d, a, b, s) Field{k, #k, p, t, float(d), float(a), float(b), float(s)},
inline constexpr std::array fields{BT_FIELDS(BT_DESC)};
#undef BT_DESC
#undef BT_FIELDS
inline constexpr bool visibleInGeneralMenu(Key key) {
    return key != smokeHidePlayers && key != smokeHideMobs;
}
inline constexpr bool introducedInV2(Key k) {
    return k == affectCreative || k == selfFrag || k == creativeFrag || k == selfSmoke || k == creativeSmoke ||
           k == creativeFlash || k == selfBottle || k == creativeBottle || k == testShield;
}
inline constexpr bool introducedInV4(Key k) { return k >= smokeVoxelSize && k <= pvpHideName; }
// Legacy durations migrate in integer tenths of a second. Positive halves
// round up, then the hold ratio is applied as exact rational arithmetic so
// C++ and Python produce identical tenths for every old pack value.
inline int legacyTenths(float total) {
    if (!(total > 0.f) || !std::isfinite(total)) return 0;
    return static_cast<int>(std::floor(double(total) * 10.0 + .5));
}
inline int legacyRatioTenths(int tenths, int numerator, int denominator) {
    if (tenths <= 0 || numerator <= 0 || denominator <= 0) return 0;
    auto const top = 2LL * tenths * numerator + denominator;
    return static_cast<int>(top / (2LL * denominator));
}
inline int legacyBlindHoldTenths(int tenths) { return legacyRatioTenths(tenths, 9, 20); }
inline int legacyDeafHoldTenths(int tenths) { return legacyRatioTenths(tenths, 4, 11); }
inline float legacyBlindHold(float total) { return float(legacyBlindHoldTenths(legacyTenths(total))) / 10.f; }
inline float legacyBlindFade(float total) {
    int const tenths = legacyTenths(total);
    return float(std::max(0, tenths - legacyBlindHoldTenths(tenths))) / 10.f;
}
inline float legacyDeafHold(float total) { return float(legacyDeafHoldTenths(legacyTenths(total))) / 10.f; }
inline float legacyDeafRecover(float total) {
    int const tenths = legacyTenths(total);
    return float(std::max(0, tenths - legacyDeafHoldTenths(tenths))) / 10.f;
}
struct Rules {
    std::array<float, count> value{};
    Rules() {
        for (auto f : fields)
            value[f.key] = f.initial;
    }
    float& operator[](Key k) { return value[k]; }
    float operator[](Key k) const { return value[k]; }
    unsigned ticks(Key k) const { return unsigned(std::lround(value[k] * 20)); }
    void deriveLegacyCurves() {
        value[blindHold] = legacyBlindHold(value[blind]);
        value[blindFade] = legacyBlindFade(value[blind]);
        value[deafHold] = legacyDeafHold(value[ringing]);
        value[deafRecover] = legacyDeafRecover(value[ringing]);
    }
    void clampLegacyFlashRadii() {
        auto radius = value[flashRadius];
        auto const& spec = fields[flashRadius];
        if (!std::isfinite(radius) || radius < spec.lo || radius > spec.hi) return;
        value[flashFullRadius] = std::min(value[flashFullRadius], radius);
        value[flashConcussRadius] = std::min(value[flashConcussRadius], radius);
    }
    void disableLegacySmokeEntityVisibility() {
        value[smokeHidePlayers] = 0.f;
        value[smokeHideMobs] = 0.f;
    }
    unsigned fuseFor(Kind k) const {
        return k == Bottle ? 100 : ticks(k == Smoke ? smokeFuse : k == Flash ? flashFuse : fuse);
    }
    bool canCook(Kind k) const {
        return k != Bottle && value[k == Flash ? flashCook : k == Smoke ? smokeCook : cook];
    }
    bool affects(Kind k, bool owner, bool isCreative, bool spectator) const {
        constexpr std::array own{selfFrag, selfSmoke, selfFlash, selfBottle};
        constexpr std::array creativeTargets{creativeFrag, creativeSmoke, creativeFlash, creativeBottle};
        if (k < Frag || k >= Unknown || spectator || !value[players]) return false;
        if (owner && (!value[self] || !value[own[k]])) return false;
        return !isCreative || (value[affectCreative] && value[creativeTargets[k]]);
    }
    char const* error() const {
        for (auto f : fields) {
            auto x = value[f.key];
            if (!std::isfinite(x) || x < f.lo || x > f.hi ||
                (f.page != Physics && std::abs(x / f.step - std::round(x / f.step)) > .001f))
                return f.title;
        }
        if (value[minDamage] > value[maxDamage]) return "边缘伤害不能高于最大伤害";
        if (value[kill] && value[killRadius] > value[radius]) return "必杀半径不能大于爆炸半径";
        if (value[grow] + value[fade] > value[smokeLife]) return "扩散和消散时间之和超过烟雾总时长";
        if (value[flashFullRadius] > value[flashRadius]) return "满效半径不能大于闪光生效半径";
        if (value[flashConcussRadius] > value[flashRadius]) return "震荡半径不能大于闪光生效半径";
        return nullptr;
    }
    float damage(float d) const {
        if (d > value[radius]) return 0;
        float t = 1 - std::clamp(d / value[radius], 0.f, 1.f);
        if (value[curve] == 1) t *= t;
        if (value[curve] == 2) t = 1;
        return value[minDamage] + t * (value[maxDamage] - value[minDamage]);
    }
    float flashPower(float d, float dot) const {
        if (d > value[flashRadius]) return 0;
        float t = value[distance] ? 1 - d / value[flashRadius] : 1;
        return t * (value[facing] ? std::lerp(value[back] * .01f, 1.f, std::clamp((dot + 1) * .5f, 0.f, 1.f)) : 1);
    }
    float smokeScale(float age) const {
        float remaining = value[smokeLife] - age;
        if (remaining <= 0 || age < 0) return 0;
        return std::min({1.f, value[grow] ? age / value[grow] : 1.f, value[fade] ? remaining / value[fade] : 1.f});
    }
};
inline bool validateLoadedRules(Rules& rules, int schema) {
    if (schema < 7) rules.clampLegacyFlashRadii();
    rules.disableLegacySmokeEntityVisibility();
    return rules.error() == nullptr;
}
inline Rules preset(int i) {
    Rules r;
    if (i == 1) {
        r[team] = 0;
        r[smokeLife] = 25;
        r[blind] = 5;
        r[radius] = 6;
    }
    if (i == 2) {
        r[maxDamage] = 60;
        r[killRadius] = 4;
        r[burnDamage] = 4;
    }
    if (i == 3) {
        r[kill] = 0;
        r[maxDamage] = 6;
        r[minDamage] = 1;
        r[cooldown] = .15f;
        r[burnDamage] = 1;
        r[impact] = 1;
    }
    return r;
}
} // namespace rule
using rule::Rules;
} // namespace bt
