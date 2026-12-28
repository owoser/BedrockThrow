# SPDX-License-Identifier: GPL-3.0-only
"""Schema constants, normalization, and validation for throw-pack item definitions.

The runtime data is embedded here so packaged tools and public schema consumers do not
need the C++ source tree. tests/test_fields.py keeps this table synchronized with
src-common/config/Rules.h.
"""
from __future__ import annotations

from copy import deepcopy
from fractions import Fraction
import math
from pathlib import Path
import re
from typing import Any, Iterable, Mapping, Sequence

FORMAT_VERSION = 1
RULES_SOURCE = "src-common/config/Rules.h"
MAX_MENU_FIELDS = 256
MAX_LABEL = 128

# (key, page, title, initial, min, max, step) -- generated from Rules.h.
RULES: tuple[tuple[str, str, str, float, float, float, float], ...] = (
    ('enabled', 'General', '启用投掷物', 1.0, 0.0, 1.0, 1.0),
    ('survival', 'General', '生存消耗', 1.0, 0.0, 1.0, 1.0),
    ('creative', 'General', '创造消耗', 0.0, 0.0, 1.0, 1.0),
    ('self', 'General', '影响投掷者本人', 1.0, 0.0, 1.0, 1.0),
    ('affectCreative', 'General', '影响创造模式玩家', 1.0, 0.0, 1.0, 1.0),
    ('team', 'General', '友军伤害', 1.0, 0.0, 1.0, 1.0),
    ('players', 'General', '影响玩家', 1.0, 0.0, 1.0, 1.0),
    ('mobs', 'General', '影响生物', 1.0, 0.0, 1.0, 1.0),
    ('blocks', 'General', '允许破坏方块', 0.0, 0.0, 1.0, 1.0),
    ('fire', 'General', '允许真实火焰（可能蔓延）', 0.0, 0.0, 1.0, 1.0),
    ('cooldown', 'General', '冷却（秒）', 0.5, 0.0, 10.0, 0.05),
    ('limit', 'General', '同时存在上限', 96.0, 1.0, 192.0, 1.0),
    ('maxDamage', 'M67', '最大伤害', 30.0, 0.0, 200.0, 1.0),
    ('minDamage', 'M67', '边缘伤害', 2.0, 0.0, 200.0, 1.0),
    ('radius', 'M67', '爆炸半径（格）', 8.0, 1.0, 32.0, 0.5),
    ('fuse', 'M67', '引信（秒）', 3.5, 0.5, 10.0, 0.05),
    ('cook', 'M67', '允许温雷', 1.0, 0.0, 1.0, 1.0),
    ('kill', 'M67', '启用近距离必杀', 1.0, 0.0, 1.0, 1.0),
    ('killRadius', 'M67', '必杀半径（格）', 2.0, 0.0, 32.0, 0.5),
    ('pierce', 'M67', '必杀无视护甲', 1.0, 0.0, 1.0, 1.0),
    ('curve', 'M67', '距离衰减', 0.0, 0.0, 2.0, 1.0),
    ('armor', 'M67', '护甲减伤', 1.0, 0.0, 1.0, 1.0),
    ('cover', 'M67', '墙体遮挡', 1.0, 0.0, 1.0, 1.0),
    ('push', 'M67', '击退倍率', 0.0, 0.0, 4.0, 0.1),
    ('breakBlocks', 'M67', '破坏方块', 0.0, 0.0, 1.0, 1.0),
    ('breakRadius', 'M67', '破坏强度（原版爆炸半径参数）', 3.0, 0.5, 8.0, 0.5),
    ('selfFrag', 'M67', '影响投掷者本人', 1.0, 0.0, 1.0, 1.0),
    ('creativeFrag', 'M67', '影响创造模式玩家', 1.0, 0.0, 1.0, 1.0),
    ('smokeFuse', 'M18', '引信（秒）', 1.5, 0.5, 10.0, 0.05),
    ('smokeCook', 'M18', '允许温雷', 1.0, 0.0, 1.0, 1.0),
    ('early', 'M18', '停稳提前启烟', 0.0, 0.0, 1.0, 1.0),
    ('smokeRadius', 'M18', '烟雾半径（格）', 6.0, 1.0, 12.0, 0.5),
    ('smokeLife', 'M18', '总时长（秒）', 20.0, 1.0, 60.0, 0.5),
    ('grow', 'M18', '扩散（秒）', 2.0, 0.0, 10.0, 0.5),
    ('fade', 'M18', '消散（秒）', 3.0, 0.0, 10.0, 0.5),
    ('density', 'M18', '浓度（%）', 100.0, 10.0, 100.0, 5.0),
    ('tint', 'M18', '烟雾颜色', 0.0, 0.0, 3.0, 1.0),
    ('aiCover', 'M18', '向宿主提供烟雾遮挡', 1.0, 0.0, 1.0, 1.0),
    ('selfSmoke', 'M18', '影响投掷者本人', 1.0, 0.0, 1.0, 1.0),
    ('creativeSmoke', 'M18', '影响创造模式玩家', 1.0, 0.0, 1.0, 1.0),
    ('flashFuse', 'M84', '引信（秒）', 1.5, 0.5, 10.0, 0.05),
    ('flashCook', 'M84', '允许温雷', 1.0, 0.0, 1.0, 1.0),
    ('flashRadius', 'M84', '生效半径（格）', 16.0, 1.0, 40.0, 0.5),
    ('blind', 'M84', '致盲（秒）', 4.0, 0.0, 10.0, 0.1),
    ('ringing', 'M84', '耳鸣（秒）', 6.0, 0.0, 10.0, 0.1),
    ('back', 'M84', '背对强度（%）', 12.0, 0.0, 100.0, 1.0),
    ('distance', 'M84', '距离衰减', 1.0, 0.0, 1.0, 1.0),
    ('facing', 'M84', '朝向判定', 1.0, 0.0, 1.0, 1.0),
    ('walls', 'M84', '墙体遮挡', 1.0, 0.0, 1.0, 1.0),
    ('selfFlash', 'M84', '影响投掷者本人', 1.0, 0.0, 1.0, 1.0),
    ('creativeFlash', 'M84', '影响创造模式玩家', 1.0, 0.0, 1.0, 1.0),
    ('impact', 'Molotov', '撞击伤害', 4.0, 0.0, 50.0, 1.0),
    ('burnRadius', 'Molotov', '燃烧半径（格）', 4.0, 1.0, 8.0, 0.5),
    ('splashUp', 'Molotov', '向上飞溅（格）', 2.0, 0.0, 6.0, 1.0),
    ('flowDown', 'Molotov', '向下流淌（格）', 8.0, 0.0, 16.0, 1.0),
    ('wallFire', 'Molotov', '墙面附着燃烧', 1.0, 0.0, 1.0, 1.0),
    ('drip', 'Molotov', '燃液滴落', 1.0, 0.0, 1.0, 1.0),
    ('bottlePush', 'Molotov', '撞击击退', 0.0, 0.0, 1.0, 1.0),
    ('burnLife', 'Molotov', '区域时间（秒）', 10.0, 1.0, 45.0, 0.5),
    ('burnDamage', 'Molotov', '每次伤害', 2.0, 0.0, 40.0, 1.0),
    ('interval', 'Molotov', '伤害间隔（秒）', 0.5, 0.1, 5.0, 0.05),
    ('ignitePlayer', 'Molotov', '点燃玩家', 1.0, 0.0, 1.0, 1.0),
    ('igniteMob', 'Molotov', '点燃生物', 1.0, 0.0, 1.0, 1.0),
    ('afterburn', 'Molotov', '离开后燃烧（秒）', 3.0, 0.0, 15.0, 1.0),
    ('igniteBlocks', 'Molotov', '点燃方块（遵循世界火焰蔓延规则）', 0.0, 0.0, 1.0, 1.0),
    ('destroy', 'Molotov', '破坏方块', 0.0, 0.0, 1.0, 1.0),
    ('water', 'Molotov', '遇水熄灭', 1.0, 0.0, 1.0, 1.0),
    ('selfBottle', 'Molotov', '影响投掷者本人', 1.0, 0.0, 1.0, 1.0),
    ('creativeBottle', 'Molotov', '影响创造模式玩家', 1.0, 0.0, 1.0, 1.0),
    ('unlimited', 'Debug', '无限投掷', 0.0, 0.0, 1.0, 1.0),
    ('noCooldown', 'Debug', '免冷却', 0.0, 0.0, 1.0, 1.0),
    ('trail', 'Debug', '轨迹标记', 0.0, 0.0, 1.0, 1.0),
    ('range', 'Debug', '范围标记', 0.0, 0.0, 1.0, 1.0),
    ('testShield', 'Debug', '测试免伤（仅自己，本次连接）', 0.0, 0.0, 1.0, 1.0),
    ('numbers', 'Debug', '实际扣血提示', 0.0, 0.0, 1.0, 1.0),
    ('bounce', 'Physics', '反弹系数', 0.24, 0.0, 2.0, 0.01),
    ('friction', 'Physics', '表面摩擦', 0.38, 0.0, 1.0, 0.01),
    ('waterDrag', 'Physics', '水中阻力', 0.35, 0.0, 1.0, 0.01),
    ('waterBounce', 'Physics', '水下反弹系数', 0.0, 0.0, 2.0, 0.01),
    ('materialResponse', 'Physics', '材质影响倍率', 1.0, 0.0, 2.0, 0.01),
    ('bounceDecay', 'Physics', '连续反弹保留比例', 0.65, 0.0, 1.0, 0.01),
    ('smokeFollow', 'M18', '烟雾释放模式', 0.0, 0.0, 1.0, 1.0),
    ('smokeEmitter', 'M18', '喷口烟流', 1.0, 0.0, 1.0, 1.0),
    ('smokeRetain', 'M18', '放烟结束后保留弹体', 1.0, 0.0, 1.0, 1.0),
    ('smokeResidual', 'M18', '弹体残留时间（秒）', 3.0, 0.0, 15.0, 0.5),
    ('ceilingFire', 'Molotov', '方块底面燃烧', 1.0, 0.0, 1.0, 1.0),
    ('ceilingRadius', 'Molotov', '底面扩散半径（格）', 2.0, 0.0, 4.0, 1.0),
    ('ceilingLife', 'Molotov', '底面燃烧时间（秒）', 4.0, 0.5, 45.0, 0.5),
    ('ceilingLight', 'Molotov', '底面火光', 1.0, 0.0, 1.0, 1.0),
    ('smokeVoxelSize', 'M18', '体素边长（格）', 0.5, 0.25, 1.0, 0.25),
    ('smokeHeight', 'M18', '烟雾有效高度（格）', 5.0, 0.5, 12.0, 0.5),
    ('smokeVoxels', 'M18', '单烟团体素预算', 4096.0, 256.0, 4096.0, 256.0),
    ('smokeActive', 'M18', '每作用域活跃烟团上限', 32.0, 1.0, 32.0, 1.0),
    ('smokeCarveRadius', 'M18', '射线挖洞半径（格）', 0.5, 0.25, 2.0, 0.05),
    ('smokeCarveHold', 'M18', '射线挖洞保持（秒）', 0.6, 0.0, 5.0, 0.1),
    ('smokeCarveRefill', 'M18', '射线挖洞回填（秒）', 0.4, 0.0, 5.0, 0.1),
    ('smokeWalkRadius', 'M18', '穿行扰动半径（格）', 0.75, 0.25, 2.0, 0.05),
    ('smokeWalkStrength', 'M18', '穿行降浓（%）', 35.0, 0.0, 100.0, 5.0),
    ('smokeWalkRefill', 'M18', '穿行回填（秒）', 0.5, 0.0, 5.0, 0.1),
    ('dispelRadius', 'M67', '烟雾驱散半径（格）', 3.5, 0.0, 12.0, 0.5),
    ('dispelStrength', 'M67', '烟雾驱散强度（%）', 100.0, 0.0, 100.0, 5.0),
    ('dispelHold', 'M67', '烟雾驱散保持（秒）', 2.5, 0.0, 10.0, 0.5),
    ('dispelRefill', 'M67', '烟雾驱散回填（秒）', 0.8, 0.0, 10.0, 0.1),
    ('flashFullRadius', 'M84', '满效半径（格）', 4.0, 0.0, 40.0, 0.5),
    ('flashConcussRadius', 'M84', '震荡半径（格）', 6.5, 0.0, 40.0, 0.5),
    ('blindHold', 'M84', '视觉满压保持（秒）', 1.8, 0.0, 10.0, 0.1),
    ('blindFade', 'M84', '视觉渐退（秒）', 2.0, 0.0, 10.0, 0.1),
    ('blindCap', 'M84', '视觉连续上限（秒）', 4.5, 0.0, 15.0, 0.1),
    ('deafHold', 'M84', '听觉满压保持（秒）', 2.0, 0.0, 10.0, 0.1),
    ('deafRecover', 'M84', '听觉恢复（秒）', 3.5, 0.0, 10.0, 0.1),
    ('deafCap', 'M84', '听觉连续上限（秒）', 6.5, 0.0, 15.0, 0.1),
    ('concussHold', 'M84', '震荡保持（秒）', 1.0, 0.0, 10.0, 0.1),
    ('concussRecover', 'M84', '震荡恢复（秒）', 2.0, 0.0, 10.0, 0.1),
    ('concussSlow', 'M84', '震荡最大减速（%）', 40.0, 0.0, 100.0, 5.0),
    ('glassVision', 'M84', '玻璃视觉透射（%）', 85.0, 0.0, 100.0, 5.0),
    ('glassHearing', 'M84', '玻璃听觉透射（%）', 95.0, 0.0, 100.0, 5.0),
    ('glassConcuss', 'M84', '玻璃震荡透射（%）', 90.0, 0.0, 100.0, 5.0),
    ('smokeFlashScale', 'M84', '烟雾视觉透射（%）', 35.0, 0.0, 100.0, 5.0),
    ('playerControlScale', 'M84', '玩家控制强度（%）', 100.0, 0.0, 100.0, 5.0),
    ('allyControlScale', 'M84', '友军控制强度（%）', 100.0, 0.0, 100.0, 5.0),
    ('perceptionThickness', 'Perception', '遮挡参考厚度（格）', 1.0, 0.25, 8.0, 0.05),
    ('perceptionVision', 'Perception', '视觉权重（%）', 100.0, 0.0, 200.0, 5.0),
    ('perceptionHearing', 'Perception', '听觉权重（%）', 100.0, 0.0, 200.0, 5.0),
    ('perceptionContact', 'Perception', '近战接触反制半径（格）', 1.5, 0.0, 8.0, 0.1),
    ('perceptionMemory', 'Perception', '最后目击记忆（秒）', 3.0, 0.0, 10.0, 0.1),
    ('perceptionRecovery', 'Perception', '重新发现延迟（秒）', 0.35, 0.0, 5.0, 0.05),
    ('perceptionScan', 'Perception', 'AI 扫描间隔（刻）', 4.0, 1.0, 20.0, 1.0),
    ('undeadSense', 'Perception', '亡灵类感知缩放（%）', 100.0, 0.0, 200.0, 5.0),
    ('rangedSense', 'Perception', '远程类感知缩放（%）', 100.0, 0.0, 200.0, 5.0),
    ('casterSense', 'Perception', '施法类感知缩放（%）', 100.0, 0.0, 200.0, 5.0),
    ('spiderSense', 'Perception', '蜘蛛感知缩放（%）', 100.0, 0.0, 200.0, 5.0),
    ('creeperSense', 'Perception', '苦力怕感知缩放（%）', 100.0, 0.0, 200.0, 5.0),
    ('endermanSense', 'Perception', '末影人感知缩放（%）', 100.0, 0.0, 200.0, 5.0),
    ('wardenVision', 'Perception', '监守者烟雾视觉（%）', 0.0, 0.0, 100.0, 5.0),
    ('wardenCooldown', 'Perception', '监守者声波冷却（秒）', 12.0, 0.0, 60.0, 1.0),
    ('bossStunScale', 'Perception', 'Boss 控制缩放（%）', 0.0, 0.0, 100.0, 5.0),
    ('passiveSense', 'Perception', '被动生物烟雾视觉（%）', 0.0, 0.0, 100.0, 5.0),
    ('pvpHideName', 'Perception', '遮挡烟外 PvP 名牌', 1.0, 0.0, 1.0, 1.0),
    ('smokeHidePlayers', 'General', '烟雾中隐藏玩家（已停用）', 0.0, 0.0, 1.0, 1.0),
    ('smokeHideMobs', 'General', '烟雾中隐藏生物（已停用）', 0.0, 0.0, 1.0, 1.0),
    ('smokeHideOutlines', 'General', '烟雾中隐藏轮廓', 1.0, 0.0, 1.0, 1.0),
)

RULE_KEYS: tuple[str, ...] = tuple(row[0] for row in RULES)
RULES_BY_KEY: dict[str, tuple[str, str, str, float, float, float, float]] = {row[0]: row for row in RULES}
KINDS: tuple[str, ...] = ("frag", "smoke", "flash", "bottle")
PAGE_BY_KIND = {"frag": "M67", "smoke": "M18", "flash": "M84", "bottle": "Molotov"}
KIND_BY_PAGE = {value: key for key, value in PAGE_BY_KIND.items()}
DEFAULT_RULES: dict[str, int | float] = {}
for _key, _page, _title, _initial, _lo, _hi, _step in RULES:
    DEFAULT_RULES[_key] = int(_initial) if float(_initial).is_integer() else float(_initial)

ITEM_ID_RE = re.compile(r"^[a-z][a-z0-9_]*:[a-z][a-z0-9_]*$")
PACK_ID_RE = re.compile(r"^[a-z][a-z0-9_]{0,31}$")
IDENT_RE = re.compile(r"^[A-Za-z0-9_.:/\-]+$")
COLOR_RE = re.compile(r"^#(?:[0-9a-fA-F]{3}|[0-9a-fA-F]{6}|[0-9a-fA-F]{8})$")
CONTROL_RE = re.compile(r"^[a-z][a-z0-9_\-]{0,31}$")
CATEGORY_RE = re.compile(r"^[a-z][a-z0-9_\-]{0,31}$")

LEGACY_FLIGHTS = {
    "bedrock_throw:m67_frag": "bedrock_throw:m67_flight",
    "bedrock_throw:m18_smoke": "bedrock_throw:m18_flight",
    "bedrock_throw:m84_flash": "bedrock_throw:m84_flight",
    "bedrock_throw:molotov": "bedrock_throw:molotov_flight",
}

EFFECT_ORDER: tuple[str, ...] = (
    "damage", "explosion", "smoke", "flash", "tinnitus", "fire_area",
    "status_effect", "particle", "sound", "light", "knockback",
)


def _preset(*enabled: str) -> dict[str, Any]:
    return {name: (name in enabled) for name in EFFECT_ORDER}


DEFAULT_EFFECTS: dict[str, dict[str, Any]] = {
    "frag": _preset("damage", "explosion", "knockback", "particle", "sound"),
    "smoke": _preset("smoke", "particle", "sound"),
    "flash": _preset("flash", "tinnitus", "particle", "sound"),
    "bottle": _preset("damage", "explosion", "fire_area", "particle", "sound", "light"),
}

DEFAULT_PHYSICS: dict[str, dict[str, float]] = {
    "frag": {"gravity": .045, "drag": 0.0, "bounce": 0.24, "friction": 0.38, "speed": 1.0},
    "smoke": {"gravity": .045, "drag": 0.0, "bounce": 0.12, "friction": 0.48, "speed": 1.0},
    "flash": {"gravity": .045, "drag": 0.0, "bounce": 0.18, "friction": 0.42, "speed": 1.0},
    "bottle": {"gravity": .045, "drag": 0.0, "bounce": .45, "friction": .25, "speed": 1.0},
}

PHYSICS_RULES = tuple(key for key, page, *_ in RULES if page == "Physics")
for _profile in DEFAULT_PHYSICS.values():
    for _key in PHYSICS_RULES:
        _profile.setdefault(_key, DEFAULT_RULES[_key])

PHYSICS_LIMITS = {
    "gravity": (0.0, 1.0),
    "drag": (0.0, 1.0),
    **{key: RULES_BY_KEY[key][4:6] for key in PHYSICS_RULES},
    "speed": (0.1, 4.0),
}

TRIGGERS = ("timer", "impact", "rest")


def _fail(path: str, message: str) -> None:
    raise ValueError(f"{path}: {message}" if path else message)


def _is_number(value: Any) -> bool:
    return isinstance(value, (int, float)) and not isinstance(value, bool) and math.isfinite(float(value))


def _number(path: str, value: Any, lo: float | None = None, hi: float | None = None, *,
            integer: bool = False) -> int | float:
    if not _is_number(value):
        _fail(path, "must be a finite number")
    number = float(value)
    if integer and not number.is_integer():
        _fail(path, "must be an integer")
    if lo is not None and number < lo - 1e-9:
        _fail(path, f"must be >= {_clean_number(lo)}")
    if hi is not None and number > hi + 1e-9:
        _fail(path, f"must be <= {_clean_number(hi)}")
    if integer:
        return int(round(number))
    return _clean_number(number)


def _clean_number(value: float) -> int | float:
    rounded = round(float(value), 8)
    return int(rounded) if rounded.is_integer() else rounded


def _bool(path: str, value: Any) -> bool:
    if isinstance(value, bool):
        return value
    if isinstance(value, int) and value in (0, 1):
        return bool(value)
    _fail(path, "must be a boolean")
    return False


def _text(path: str, value: Any, *, limit: int = 256, identifier: bool = False) -> str:
    if not isinstance(value, str) or not value.strip():
        _fail(path, "must be a non-empty string")
    if len(value) > limit or "\x00" in value:
        _fail(path, f"must be at most {limit} characters and contain no NUL")
    if identifier and (not IDENT_RE.fullmatch(value) or ".." in value):
        _fail(path, "contains unsafe identifier characters")
    return value.strip()


def _object(path: str, value: Any) -> dict[str, Any]:
    if not isinstance(value, dict):
        _fail(path, "must be an object")
    return value


def _reject_unknown(path: str, value: Mapping[str, Any], allowed: Iterable[str]) -> None:
    unknown = sorted(set(value) - set(allowed))
    if unknown:
        _fail(path, f"unknown field(s): {', '.join(unknown)}")


def _assign_alias(out: dict[str, Any], canonical: str, value: Any, path: str) -> None:
    if canonical in out and out[canonical] != value:
        _fail(path, f"conflicting aliases for {canonical}")
    out[canonical] = value


GLOBAL_OR_DEBUG_PAGES = frozenset({"General", "Debug"})

MODULE_PARAM_RULES: dict[str, dict[str, str | dict[str, str]]] = {
    "damage": {
        "radius": {"frag": "radius"},
        "maxdamage": {"frag": "maxDamage", "bottle": "impact"},
        "max": {"frag": "maxDamage", "bottle": "impact"},
        "amount": {"frag": "maxDamage", "bottle": "impact"},
        "damage": {"frag": "maxDamage", "bottle": "impact"},
        "mindamage": {"frag": "minDamage"},
        "min": {"frag": "minDamage"},
        "curve": {"frag": "curve"},
        "armor": {"frag": "armor"},
        "kill": {"frag": "kill"},
        "pierce": {"frag": "pierce"},
        "killradius": {"frag": "killRadius"},
        "cover": {"frag": "cover"},
    },
    "explosion": {
        "power": {"frag": "breakRadius"},
        "breaksblocks": {"frag": "breakBlocks"},
        "blocks": {"frag": "breakBlocks"},
        "destroy": {"frag": "breakBlocks", "bottle": "destroy"},
        "dispelradius": "dispelRadius",
        "dispel_radius": "dispelRadius",
        "dispelstrength": "dispelStrength",
        "dispel_strength": "dispelStrength",
        "dispelhold": "dispelHold",
        "dispel_hold": "dispelHold",
        "dispelrefill": "dispelRefill",
        "dispel_refill": "dispelRefill",
    },
    "knockback": {
        "power": {"frag": "push", "bottle": "bottlePush"},
        "strength": {"frag": "push", "bottle": "bottlePush"},
        "multiplier": {"frag": "push", "bottle": "bottlePush"},
        "force": {"frag": "push", "bottle": "bottlePush"},
        "radius": {"frag": "radius"},
    },
    "smoke": {
        "radius": "smokeRadius",
        "releasemode": "smokeFollow", "emitter": "smokeEmitter",
        "retainmodel": "smokeRetain", "residualtime": "smokeResidual",
        "duration": "smokeLife",
        "life": "smokeLife",
        "grow": "grow",
        "fade": "fade",
        "density": "density",
        "tint": "tint",
        "cover": "aiCover",
        "aicover": "aiCover",
        "ai_cover": "aiCover",
        "voxel_size": "smokeVoxelSize",
        "voxelsize": "smokeVoxelSize",
        "height": "smokeHeight",
        "smokeheight": "smokeHeight",
        "voxels": "smokeVoxels",
        "budget": "smokeVoxels",
        "active": "smokeActive",
        "active_limit": "smokeActive",
        "activelimit": "smokeActive",
        "carve_radius": "smokeCarveRadius",
        "carveradius": "smokeCarveRadius",
        "carve_hold": "smokeCarveHold",
        "carvehold": "smokeCarveHold",
        "carve_refill": "smokeCarveRefill",
        "carverefill": "smokeCarveRefill",
        "walk_radius": "smokeWalkRadius",
        "walkradius": "smokeWalkRadius",
        "walk_strength": "smokeWalkStrength",
        "walkstrength": "smokeWalkStrength",
        "walk_refill": "smokeWalkRefill",
        "walkrefill": "smokeWalkRefill",
    },
    "flash": {
        "radius": "flashRadius",
        "fullradius": "flashFullRadius",
        "full_radius": "flashFullRadius",
        "concussradius": "flashConcussRadius",
        "concuss_radius": "flashConcussRadius",
        "duration": "blind",
        "blind": "blind",
        "hold": "blindHold",
        "blindhold": "blindHold",
        "blind_hold": "blindHold",
        "fade": "blindFade",
        "blindfade": "blindFade",
        "blind_fade": "blindFade",
        "cap": "blindCap",
        "blindcap": "blindCap",
        "blind_cap": "blindCap",
        "concusshold": "concussHold",
        "concuss_hold": "concussHold",
        "concussrecover": "concussRecover",
        "concuss_recover": "concussRecover",
        "concussslow": "concussSlow",
        "concuss_slow": "concussSlow",
        "glassvision": "glassVision",
        "glass_vision": "glassVision",
        "glasshearing": "glassHearing",
        "glass_hearing": "glassHearing",
        "glassconcuss": "glassConcuss",
        "glass_concuss": "glassConcuss",
        "smokescale": "smokeFlashScale",
        "smoke_scale": "smokeFlashScale",
        "playerscale": "playerControlScale",
        "player_scale": "playerControlScale",
        "allyscale": "allyControlScale",
        "ally_scale": "allyControlScale",
        "walls": "walls",
        "facing": "facing",
        "distance": "distance",
        "back": "back",
    },
    "tinnitus": {
        "radius": "flashRadius",
        "duration": "ringing",
        "seconds": "ringing",
        "ringing": "ringing",
        "hold": "deafHold",
        "deafhold": "deafHold",
        "deaf_hold": "deafHold",
        "recover": "deafRecover",
        "deafrecover": "deafRecover",
        "deaf_recover": "deafRecover",
        "cap": "deafCap",
        "deafcap": "deafCap",
        "deaf_cap": "deafCap",
        "glasshearing": "glassHearing",
        "glass_hearing": "glassHearing",
        "playerscale": "playerControlScale",
        "player_scale": "playerControlScale",
        "allyscale": "allyControlScale",
        "ally_scale": "allyControlScale",
        "walls": "walls",
        "facing": "facing",
        "distance": "distance",
        "back": "back",
    },
    "fire_area": {
        "radius": "burnRadius",
        "ceilingfire": "ceilingFire", "ceilingradius": "ceilingRadius",
        "ceilinglife": "ceilingLife", "ceilinglight": "ceilingLight",
        "duration": "burnLife",
        "life": "burnLife",
        "damage": "burnDamage",
        "interval": "interval",
        "splashup": "splashUp",
        "splash_up": "splashUp",
        "up": "splashUp",
        "flowdown": "flowDown",
        "flow_down": "flowDown",
        "down": "flowDown",
        "wallfire": "wallFire",
        "wall_fire": "wallFire",
        "drip": "drip",
        "igniteplayer": "ignitePlayer",
        "ignite_player": "ignitePlayer",
        "ignitemob": "igniteMob",
        "ignite_mob": "igniteMob",
        "afterburn": "afterburn",
        "igniteblocks": "igniteBlocks",
        "ignite_blocks": "igniteBlocks",
        "destroy": "destroy",
        "water": "water",
    },
}

_LOWER_KEYS = {key.lower(): key for key in RULE_KEYS}
CURVE_RULE_KEYS = frozenset({"blindHold", "blindFade", "deafHold", "deafRecover"})
LEGACY_RULE_COUNT = RULE_KEYS.index("smokeVoxelSize")
INTRODUCED_040_KEYS = frozenset(RULE_KEYS[LEGACY_RULE_COUNT:RULE_KEYS.index("pvpHideName") + 1])
DISABLED_SMOKE_ENTITY_VISIBILITY_KEYS = frozenset({"smokeHidePlayers", "smokeHideMobs"})
FLASH_NEW_CURVE_KEYS = frozenset({"hold", "blindhold", "blind_hold", "fade", "blindfade", "blind_fade"})
TINNITUS_NEW_CURVE_KEYS = frozenset({"hold", "deafhold", "deaf_hold", "recover", "deafrecover", "deaf_recover"})


def _positive_tenths(total: int | float) -> int:
    try:
        value = float(total)
    except (TypeError, ValueError):
        return 0
    if not math.isfinite(value) or value <= 0.0:
        return 0
    return int(math.floor(value * 10.0 + 0.5))


def _positive_ratio_round(tenths: int, numerator: int, denominator: int) -> int:
    if tenths <= 0 or numerator <= 0 or denominator <= 0:
        return 0
    return (2 * tenths * numerator + denominator) // (2 * denominator)


def _legacy_curve_split(total: int | float, numerator: int | float,
                        denominator: int | None = None) -> tuple[int | float, int | float]:
    """Split a legacy duration using integer tenths and an exact rational ratio.

    When ``denominator`` is omitted, ``numerator`` is read as a ratio and
    reduced to a small rational first so existing callers keep working.
    Positive halves round up in both C++ and Python.
    """
    if denominator is None:
        ratio = Fraction(str(float(numerator))).limit_denominator(1000)
        num, den = ratio.numerator, ratio.denominator
    else:
        num, den = int(numerator), int(denominator)
    tenths = _positive_tenths(total)
    hold_tenths = _positive_ratio_round(tenths, num, den)
    hold = _clean_number(hold_tenths / 10.0)
    fade = _clean_number(max(0, tenths - hold_tenths) / 10.0)
    return hold, fade


def _apply_legacy_curves(table: dict[str, int | float], defaults: dict[str, int | float] | None = None,
                         *, flash: bool, hearing: bool) -> None:
    for target in (table, defaults):
        if target is None:
            continue
        if flash and "blind" in target:
            target["blindHold"], target["blindFade"] = _legacy_curve_split(target["blind"], 9, 20)
        if hearing and "ringing" in target:
            target["deafHold"], target["deafRecover"] = _legacy_curve_split(target["ringing"], 4, 11)


def _snap_rule(path: str, value: Any, spec: tuple[str, str, str, float, float, float, float]) -> int | float:
    key, _page, _title, _initial, lo, hi, step = spec
    if _page == "Physics":
        return _number(path, value, lo, hi)
    if isinstance(value, bool):
        number = 1.0 if value else 0.0
    else:
        if not _is_number(value):
            _fail(path, "must be a finite number")
        number = float(value)
    if number < lo - 1e-9 or number > hi + 1e-9:
        _fail(path, f"must be between {_clean_number(lo)} and {_clean_number(hi)}")
    units = number / step
    if abs(units - round(units)) > .001:
        _fail(path, f"must align to step {_clean_number(step)}")
    snapped = round(units) * step
    if snapped < lo - 1e-9 or snapped > hi + 1e-9:
        _fail(path, f"must be between {_clean_number(lo)} and {_clean_number(hi)}")
    return _clean_number(snapped)


def default_rules() -> dict[str, int | float]:
    """Return a fresh complete Rules table using Rules.h initial values."""
    return dict(DEFAULT_RULES)


def normalize_rules(raw: Any, kind: str) -> dict[str, int | float]:
    if raw is None:
        raw = {}
    if not isinstance(raw, dict):
        _fail("rules", "must be an object")
    result: dict[str, int | float] = dict(DEFAULT_RULES)
    own_page = PAGE_BY_KIND[kind]
    for name, value in raw.items():
        if not isinstance(name, str) or name not in RULES_BY_KEY:
            _fail(f"rules.{name}", "unknown rule key")
        spec = RULES_BY_KEY[name]
        normalized = _snap_rule(f"rules.{name}", value, spec)
        page = spec[1]
        initial = _clean_number(spec[3])
        if name in DISABLED_SMOKE_ENTITY_VISIBILITY_KEYS:
            result[name] = 0.0
            continue
        if page in GLOBAL_OR_DEBUG_PAGES:
            if abs(float(normalized) - float(initial)) > .001:
                _fail(f"rules.{name}", "global and debug rules cannot be modified by packs")
        result[name] = normalized
    if "blind" in raw and "blindHold" not in raw and "blindFade" not in raw:
        _apply_legacy_curves(result, flash=True, hearing=False)
    if "ringing" in raw and "deafHold" not in raw and "deafRecover" not in raw:
        _apply_legacy_curves(result, flash=False, hearing=True)
    if "flashRadius" in raw:
        radius = float(result["flashRadius"])
        if "flashFullRadius" not in raw:
            result["flashFullRadius"] = _clean_number(min(float(result["flashFullRadius"]), radius))
        if "flashConcussRadius" not in raw:
            result["flashConcussRadius"] = _clean_number(min(float(result["flashConcussRadius"]), radius))
    ordered = {key: result[key] for key in RULE_KEYS}
    _validate_rule_relations(ordered)
    return ordered


def _validate_rule_relations(rules: Mapping[str, Any], path: str = "rules") -> None:
    if float(rules["minDamage"]) > float(rules["maxDamage"]):
        _fail(f"{path}.minDamage", "cannot exceed maxDamage")
    if float(rules["kill"]) and float(rules["killRadius"]) > float(rules["radius"]):
        _fail(f"{path}.killRadius", "cannot exceed radius while kill is enabled")
    if float(rules["grow"]) + float(rules["fade"]) > float(rules["smokeLife"]):
        _fail(f"{path}.grow", "grow + fade cannot exceed smokeLife")
    if float(rules["flashFullRadius"]) > float(rules["flashRadius"]):
        _fail(f"{path}.flashFullRadius", "cannot exceed flashRadius")
    if float(rules["flashConcussRadius"]) > float(rules["flashRadius"]):
        _fail(f"{path}.flashConcussRadius", "cannot exceed flashRadius")


def _resolve_menu_key(source: str, kind: str, path: str) -> str:
    text = source.strip()
    lowered = text.lower()
    if lowered.startswith("rules."):
        lowered = lowered[len("rules."):]
    elif lowered.startswith("rule."):
        lowered = lowered[len("rule."):]
    if lowered in _LOWER_KEYS:
        key = _LOWER_KEYS[lowered]
    else:
        bits = lowered.split(".")
        if bits and bits[0] == "effects":
            bits = bits[1:]
        if len(bits) >= 2 and bits[0] in MODULE_PARAM_RULES:
            module = bits[0]
            param = ".".join(bits[1:])
            mapping = MODULE_PARAM_RULES[module].get(param)
            if isinstance(mapping, dict):
                mapped = mapping.get(kind)
            else:
                mapped = mapping
            if not mapped:
                _fail(path, f"field path {source!r} has no canonical rule for kind {kind}")
            key = mapped
        else:
            key = _LOWER_KEYS.get(bits[-1], "") if bits else ""
    if not key or key not in RULES_BY_KEY:
        _fail(path, f"unknown menu field path {source!r}")
    page = RULES_BY_KEY[key][1]
    if (page != PAGE_BY_KIND[kind] and page != "Perception"
            and not (page == "Physics" and kind != "bottle")):
        _fail(path, f"menu field {key} belongs to {page}, not {PAGE_BY_KIND[kind]}")
    return key


def _normalize_control(path: str, value: Any, spec: tuple[str, str, str, float, float, float, float]) -> str:
    if value is None or value == "":
        if spec[0] == "smokeFollow":
            return "choice"
        return "toggle" if spec[4] == 0.0 and spec[5] == 1.0 and spec[6] == 1.0 else "slider"
    if not isinstance(value, str) or not CONTROL_RE.fullmatch(value.strip().lower()):
        _fail(path, "must be a short control identifier")
    control = value.strip().lower()
    aliases = {
        "switch": "toggle", "bool": "toggle", "boolean": "toggle", "check": "toggle", "checkbox": "toggle",
        "range": "slider", "input": "number", "text": "number",
        "select": "choice", "enum": "choice", "option": "choice", "options": "choice", "color": "choice",
    }
    return aliases.get(control, control)


def normalize_menu(raw: Any, kind: str) -> dict[str, Any]:
    if raw is None:
        raw = {}
    if not isinstance(raw, dict):
        _fail("menu", "must be an object")
    _reject_unknown("menu", raw, ("visible", "order", "fields"))
    visible = _bool("menu.visible", raw.get("visible", True))
    order = _number("menu.order", raw.get("order", 0), -2147483648, 2147483647, integer=True)
    raw_fields = raw.get("fields", [])
    if not isinstance(raw_fields, list):
        _fail("menu.fields", "must be an array")
    if len(raw_fields) > MAX_MENU_FIELDS:
        _fail("menu.fields", f"cannot contain more than {MAX_MENU_FIELDS} entries")
    fields: list[dict[str, Any]] = []
    seen: set[str] = set()
    for index, entry in enumerate(raw_fields):
        base = f"menu.fields[{index}]"
        if not isinstance(entry, dict):
            _fail(base, "must be an object")
        _reject_unknown(base, entry, ("key", "path", "label", "control", "min", "max", "step"))
        sources = [entry[value] for value in ("key", "path") if value in entry]
        if not sources:
            _fail(base, "requires key or path")
        if not all(isinstance(source, str) and source.strip() for source in sources):
            _fail(base, "key and path must be non-empty strings")
        resolved = [_resolve_menu_key(source, kind, base) for source in sources]
        if len(set(resolved)) != 1:
            _fail(base, "key and path resolve to different rules")
        key = resolved[0]
        if key in seen:
            _fail(base, f"duplicate menu field {key}")
        seen.add(key)
        spec = RULES_BY_KEY[key]
        label = entry.get("label", spec[2])
        if not isinstance(label, str) or len(label) > MAX_LABEL or "\x00" in label:
            _fail(f"{base}.label", f"must be a string of at most {MAX_LABEL} characters")
        label = label.strip() or spec[2]
        control = _normalize_control(f"{base}.control", entry.get("control"), spec)
        minimum = _number(f"{base}.min", entry.get("min", spec[4]))
        maximum = _number(f"{base}.max", entry.get("max", spec[5]))
        step = _number(f"{base}.step", entry.get("step", spec[6]))
        if minimum < spec[4] - 1e-9 or maximum > spec[5] + 1e-9:
            _fail(base, f"range must stay within {_clean_number(spec[4])}..{_clean_number(spec[5])}")
        if minimum > maximum or step <= 0:
            _fail(base, "requires min <= max and step > 0")
        fields.append({
            "key": key,
            "label": label,
            "control": control,
            "min": _clean_number(minimum),
            "max": _clean_number(maximum),
            "step": _clean_number(step),
        })
    return {"visible": visible, "order": order, "fields": fields}


EFFECT_NUMBER_PARAMS: dict[str, dict[str, tuple[float, float, bool]]] = {
    "damage": {
        "radius": (0.0, 64.0, False), "maxDamage": (0.0, 200.0, False),
        "minDamage": (0.0, 200.0, False), "curve": (0.0, 2.0, True),
        "killRadius": (0.0, 32.0, False),
    },
    "explosion": {
        "power": (0.0, 16.0, False), "soundGain": (0.0, 4.0, False), "soundPitch": (0.1, 4.0, False),
        "dispelRadius": (0.0, 12.0, False), "dispelStrength": (0.0, 100.0, False),
        "dispelHold": (0.0, 10.0, False), "dispelRefill": (0.0, 10.0, False),
    },
    "knockback": {"radius": (0.0, 64.0, False), "power": (0.0, 16.0, False), "up": (0.0, 16.0, False)},
    "smoke": {
        "radius": (0.5, 64.0, False), "duration": (0.1, 120.0, False),
        "grow": (0.0, 120.0, False), "fade": (0.0, 120.0, False),
        "residualTime": (0.0, 15.0, False),
        "density": (1.0, 100.0, False), "tint": (0.0, 3.0, True),
        "voxelSize": (0.25, 1.0, False), "height": (0.5, 12.0, False),
        "voxels": (256.0, 4096.0, True), "active": (1.0, 32.0, True),
        "carveRadius": (0.25, 2.0, False), "carveHold": (0.0, 5.0, False),
        "carveRefill": (0.0, 5.0, False), "walkRadius": (0.25, 2.0, False),
        "walkStrength": (0.0, 100.0, False), "walkRefill": (0.0, 5.0, False),
    },
    "flash": {
        "radius": (0.0, 64.0, False), "fullRadius": (0.0, 40.0, False),
        "concussRadius": (0.0, 40.0, False), "duration": (0.0, 120.0, False),
        "hold": (0.0, 10.0, False), "fade": (0.0, 10.0, False), "cap": (0.0, 15.0, False),
        "concussHold": (0.0, 10.0, False), "concussRecover": (0.0, 10.0, False),
        "concussSlow": (0.0, 100.0, False), "glassVision": (0.0, 100.0, False),
        "glassHearing": (0.0, 100.0, False), "glassConcuss": (0.0, 100.0, False),
        "smokeScale": (0.0, 100.0, False), "playerScale": (0.0, 100.0, False),
        "allyScale": (0.0, 100.0, False), "back": (0.0, 100.0, False),
    },
    "tinnitus": {
        "radius": (0.0, 64.0, False), "duration": (0.0, 120.0, False),
        "hold": (0.0, 10.0, False), "recover": (0.0, 10.0, False), "cap": (0.0, 15.0, False),
        "glassHearing": (0.0, 100.0, False), "playerScale": (0.0, 100.0, False),
        "allyScale": (0.0, 100.0, False),
        "gain": (0.0, 4.0, False), "back": (0.0, 100.0, False),
    },
    "fire_area": {
        "radius": (0.5, 64.0, False), "duration": (0.1, 120.0, False),
        "damage": (0.0, 200.0, False), "interval": (0.01, 60.0, False),
        "splashUp": (0.0, 64.0, False), "flowDown": (0.0, 64.0, False),
        "afterburn": (0.0, 120.0, False),
        "ceilingRadius": (0.0, 4.0, True), "ceilingLife": (0.5, 45.0, False),
    },
    "light": {
        "level": (0.0, 15.0, True), "low": (0.0, 15.0, True), "flight": (0.0, 15.0, True),
        "lowAt": (0.0, 1.0, False), "highAt": (0.0, 1.0, False), "cancelAt": (0.0, 1.0, False),
    },
}

EFFECT_BOOL_PARAMS: dict[str, frozenset[str]] = {
    "damage": frozenset({"armor", "kill", "pierce", "cover"}),
    "explosion": frozenset({"breaksBlocks"}),
    "knockback": frozenset({"cover"}),
    "smoke": frozenset({"cover", "emitter", "retainModel"}),
    "flash": frozenset({"walls", "facing", "distance"}),
    "tinnitus": frozenset({"walls", "facing", "distance"}),
    "fire_area": frozenset({
        "ceilingFire", "ceilingLight", "wallFire", "drip", "ignitePlayer", "igniteMob", "igniteBlocks", "destroy", "water",
    }),
}

EFFECT_STRING_PARAMS: dict[str, dict[str, tuple[int, bool]]] = {
    "explosion": {"particle": (128, True), "sound": (256, True)},
    "smoke": {"particle": (128, True), "color": (9, False), "releaseMode": (32, False)},
    "tinnitus": {"event": (256, True)},
    "fire_area": {"particle": (128, True)},
}

EFFECT_ALIASES: dict[str, dict[str, str]] = {
    "damage": {"max": "maxDamage", "amount": "maxDamage", "damage": "maxDamage", "min": "minDamage"},
    "explosion": {"blocks": "breaksBlocks", "destroy": "breaksBlocks", "gain": "soundGain", "pitch": "soundPitch"},
    "knockback": {"strength": "power", "multiplier": "power", "force": "power"},
    "smoke": {
        "life": "duration", "aiCover": "cover", "ai_cover": "cover",
        "voxel_size": "voxelSize", "smokeHeight": "height", "budget": "voxels",
        "activeLimit": "active", "carve_radius": "carveRadius", "carve_hold": "carveHold",
        "carve_refill": "carveRefill", "walk_radius": "walkRadius",
        "walk_strength": "walkStrength", "walk_refill": "walkRefill",
    },
    "flash": {
        "blind": "duration", "full_radius": "fullRadius", "concuss_radius": "concussRadius",
        "blindHold": "hold", "blindFade": "fade", "blindCap": "cap",
        "concuss_hold": "concussHold", "concuss_recover": "concussRecover",
        "concuss_slow": "concussSlow", "glass_vision": "glassVision",
        "glass_hearing": "glassHearing", "glass_concuss": "glassConcuss",
        "smokeScale": "smokeScale", "playerScale": "playerScale", "allyScale": "allyScale",
    },
    "tinnitus": {
        "seconds": "duration", "ringing": "duration", "volume": "gain",
        "sound": "event", "id": "event", "name": "event",
        "deafHold": "hold", "deafRecover": "recover", "deafCap": "cap",
        "glass_hearing": "glassHearing", "playerScale": "playerScale", "allyScale": "allyScale",
    },
    "fire_area": {
        "life": "duration", "splash_up": "splashUp", "up": "splashUp",
        "flow_down": "flowDown", "down": "flowDown", "wall_fire": "wallFire",
        "ignite_player": "ignitePlayer", "ignite_mob": "igniteMob", "ignite_blocks": "igniteBlocks",
    },
    "light": {"high": "level", "intensity": "level", "lowLevel": "low"},
}

STATUS_EFFECTS = frozenset({
    "speed", "slowness", "haste", "mining_fatigue", "strength", "instant_health", "instant_damage",
    "jump_boost", "nausea", "regeneration", "resistance", "fire_resistance", "water_breathing",
    "invisibility", "blindness", "night_vision", "hunger", "weakness", "poison", "wither",
    "health_boost", "absorption", "saturation", "levitation", "fatal_poison", "conduit_power",
    "slow_falling", "bad_omen", "village_hero", "darkness", "trial_omen", "raid_omen",
})


def _canonical_effect_name(module: str, name: str, path: str) -> str:
    aliases = EFFECT_ALIASES.get(module, {})
    lowered = name.lower()
    for alias, canonical in aliases.items():
        if lowered == alias.lower():
            return canonical
    known = (
        set(EFFECT_NUMBER_PARAMS.get(module, {}))
        | set(EFFECT_BOOL_PARAMS.get(module, frozenset()))
        | set(EFFECT_STRING_PARAMS.get(module, {}))
        | ({"levels"} if module == "light" else set())
    )
    for field in known:
        if lowered == field.lower():
            return field
    _fail(f"{path}.{name}", f"unknown {module} parameter")


def _normalize_simple_effect(module: str, value: Any, path: str) -> Any:
    if isinstance(value, bool):
        return value
    if module == "light" and _is_number(value):
        return _number(path, value, 0, 15, integer=True)
    if not isinstance(value, dict):
        _fail(path, "must be a boolean or object")
    result: dict[str, Any] = {}
    numbers = EFFECT_NUMBER_PARAMS.get(module, {})
    booleans = EFFECT_BOOL_PARAMS.get(module, frozenset())
    strings = EFFECT_STRING_PARAMS.get(module, {})
    for raw_name, raw_value in value.items():
        if not isinstance(raw_name, str):
            _fail(path, "parameter names must be strings")
        canonical = _canonical_effect_name(module, raw_name, path)
        if canonical in numbers:
            lo, hi, integer = numbers[canonical]
            normalized = _number(f"{path}.{canonical}", raw_value, lo, hi, integer=integer)
        elif canonical in booleans:
            normalized = _bool(f"{path}.{canonical}", raw_value)
        elif canonical in strings:
            limit, identifier = strings[canonical]
            normalized = _text(f"{path}.{canonical}", raw_value, limit=limit, identifier=identifier)
            if canonical == "releaseMode" and normalized not in ("fixed", "follow_projectile"):
                _fail(f"{path}.releaseMode", "expected fixed or follow_projectile")
            if canonical == "color" and not COLOR_RE.fullmatch(normalized):
                _fail(f"{path}.color", "must be #RGB, #RRGGBB, or #RRGGBBAA")
        elif module == "light" and canonical == "levels":
            if not isinstance(raw_value, list) or len(raw_value) < 3:
                _fail(f"{path}.levels", "must be an array with at least three light levels")
            normalized = [_number(f"{path}.levels[{i}]", item, 0, 15, integer=True) for i, item in enumerate(raw_value)]
        else:  # pragma: no cover - guarded by canonical lookup
            _fail(f"{path}.{canonical}", "unsupported parameter")
        _assign_alias(result, canonical, normalized, f"{path}.{raw_name}")
    if module == "light" and "lowAt" in result and "highAt" in result and result["lowAt"] > result["highAt"]:
        _fail(f"{path}.lowAt", "cannot exceed highAt")
    if module == "smoke" and "grow" in result and "fade" in result and "duration" in result:
        if result["grow"] + result["fade"] > result["duration"]:
            _fail(f"{path}.grow", "grow + fade cannot exceed duration")
    return result


def _normalize_identifier_list(path: str, value: Any, *, limit: int) -> list[str]:
    if isinstance(value, str):
        value = [value]
    if not isinstance(value, list) or len(value) > limit:
        _fail(path, f"must be a string or an array of at most {limit} strings")
    return [_text(f"{path}[{i}]", item, limit=128, identifier=True) for i, item in enumerate(value)]


def _normalize_particle_node(path: str, value: Any) -> Any:
    if isinstance(value, str):
        return _text(path, value, limit=128, identifier=True)
    if not isinstance(value, dict):
        _fail(path, "particle node must be a string or object")
    aliases = {
        "particle": "id", "name": "id", "radius": "spread", "y": "height",
        "on_trigger": "trigger", "burst": "trigger", "interval": "every",
        "stateCount": "count", "mode": "mode", "state": "state", "trail": "trail",
        "flight": "flight",
    }
    numbers = {
        "count": (1.0, 32.0, True), "spread": (0.0, 128.0, False), "height": (-128.0, 128.0, False),
        "every": (1.0, 40.0, True),
    }
    result: dict[str, Any] = {}
    for raw_name, raw_value in value.items():
        if not isinstance(raw_name, str):
            _fail(path, "particle parameter names must be strings")
        canonical = "id" if raw_name.lower() == "id" else aliases.get(raw_name, raw_name)
        if canonical in numbers:
            lo, hi, integer = numbers[canonical]
            normalized = _number(f"{path}.{canonical}", raw_value, lo, hi, integer=integer)
        elif canonical == "id":
            normalized = _text(f"{path}.id", raw_value, limit=128, identifier=True)
        elif canonical in ("state", "trail", "flight"):
            normalized = _normalize_identifier_list(f"{path}.{canonical}", raw_value, limit=16)
        elif canonical == "trigger":
            if isinstance(raw_value, list):
                normalized = [_normalize_particle_node(f"{path}.trigger[{i}]", item) for i, item in enumerate(raw_value)]
            else:
                normalized = [_normalize_particle_node(f"{path}.trigger", raw_value)]
        elif canonical == "mode":
            mode = _text(f"{path}.mode", raw_value, limit=16)
            if mode not in ("default", "state"):
                _fail(f"{path}.mode", "must be default or state")
            normalized = mode
        else:
            _fail(f"{path}.{raw_name}", "unknown particle parameter")
        _assign_alias(result, canonical, normalized, f"{path}.{raw_name}")
    if not result:
        _fail(path, "particle object cannot be empty")
    return result


def _normalize_particle(value: Any, path: str) -> Any:
    if isinstance(value, bool):
        return value
    if isinstance(value, list):
        if len(value) > 32:
            _fail(path, "particle list cannot exceed 32 entries")
        return [_normalize_particle_node(f"{path}[{i}]", item) for i, item in enumerate(value)]
    return _normalize_particle_node(path, value)


def _normalize_sound_entry(path: str, value: Any) -> Any:
    if isinstance(value, str):
        return _text(path, value, limit=256, identifier=True)
    if not isinstance(value, dict):
        _fail(path, "sound entry must be a string or object")
    aliases = {
        "sound": "event", "id": "event", "name": "event", "channel": "cue", "volume": "gain",
    }
    numbers = {"gain": (0.0, 4.0, False), "pitch": (0.1, 4.0, False)}
    result: dict[str, Any] = {}
    for raw_name, raw_value in value.items():
        if not isinstance(raw_name, str):
            _fail(path, "sound parameter names must be strings")
        canonical = aliases.get(raw_name, "event" if raw_name == "event" else raw_name)
        if canonical in numbers:
            lo, hi, integer = numbers[canonical]
            normalized = _number(f"{path}.{canonical}", raw_value, lo, hi, integer=integer)
        elif canonical in ("event", "cue"):
            normalized = _text(f"{path}.{canonical}", raw_value, limit=256, identifier=True)
        else:
            _fail(f"{path}.{raw_name}", "unknown sound parameter")
        _assign_alias(result, canonical, normalized, f"{path}.{raw_name}")
    return result


def _normalize_sound(value: Any, path: str) -> Any:
    if isinstance(value, bool):
        return value
    if isinstance(value, str):
        return _text(path, value, limit=256, identifier=True)
    if isinstance(value, list):
        if len(value) > 8:
            _fail(path, "sound list cannot exceed 8 entries")
        return [_normalize_sound_entry(f"{path}[{i}]", item) for i, item in enumerate(value)]
    if not isinstance(value, dict):
        _fail(path, "must be a boolean, string, array, or object")
    result: dict[str, Any] = {}
    aliases = {"volume": "gain", "sound": "event", "id": "event", "name": "event", "channel": "cue"}
    for raw_name, raw_value in value.items():
        if not isinstance(raw_name, str):
            _fail(path, "sound parameter names must be strings")
        canonical = aliases.get(raw_name, raw_name)
        if canonical in ("gain", "pitch"):
            lo, hi = (0.0, 4.0) if canonical == "gain" else (0.1, 4.0)
            normalized = _number(f"{path}.{canonical}", raw_value, lo, hi)
        elif canonical in ("event", "cue"):
            normalized = _text(f"{path}.{canonical}", raw_value, limit=256, identifier=True)
        elif canonical == "cues":
            if not isinstance(raw_value, dict) or len(raw_value) > 8:
                _fail(f"{path}.cues", "must be an object with at most 8 entries")
            normalized = {}
            for cue, entry in raw_value.items():
                if not isinstance(cue, str) or not cue.strip():
                    _fail(f"{path}.cues", "cue names must be non-empty strings")
                normalized[cue] = _normalize_sound_entry(f"{path}.cues.{cue}", entry)
        elif canonical == "events":
            if not isinstance(raw_value, list) or len(raw_value) > 8:
                _fail(f"{path}.events", "must be an array with at most 8 events")
            normalized = [_text(f"{path}.events[{i}]", item, limit=256, identifier=True) for i, item in enumerate(raw_value)]
        else:
            _fail(f"{path}.{raw_name}", "unknown sound parameter")
        _assign_alias(result, canonical, normalized, f"{path}.{raw_name}")
    return result


def _status_name(path: str, value: Any) -> str:
    text = _text(path, value, limit=64).lower()
    if ":" in text:
        text = text.rsplit(":", 1)[1]
    text = text.replace("-", "_").replace(" ", "_")
    if text.startswith("minecraft_"):
        text = text[len("minecraft_"):]
    if text not in STATUS_EFFECTS:
        _fail(path, f"unknown status effect {value!r}")
    return text


def _normalize_status_params(path: str, value: Any, *, single: bool) -> dict[str, Any]:
    if not isinstance(value, dict):
        _fail(path, "status effect parameters must be an object")
    aliases = {"effect": "id", "name": "id", "type": "id"}
    result: dict[str, Any] = {}
    for raw_name, raw_value in value.items():
        if not isinstance(raw_name, str):
            _fail(path, "status parameter names must be strings")
        canonical = aliases.get(raw_name, "id" if raw_name == "id" else raw_name)
        if canonical == "id":
            if not single:
                _fail(f"{path}.id", "id is only valid for a single status entry")
            normalized = _status_name(f"{path}.id", raw_value)
        elif canonical == "duration":
            normalized = _number(f"{path}.duration", raw_value, 0, 120)
        elif canonical == "amplifier":
            normalized = _number(f"{path}.amplifier", raw_value, 0, 9, integer=True)
        elif canonical == "level":
            normalized = _number(f"{path}.level", raw_value, 1, 10, integer=True)
        elif canonical in ("particles", "ambient"):
            normalized = _bool(f"{path}.{canonical}", raw_value)
        elif canonical == "radius" and not single:
            normalized = _number(f"{path}.radius", raw_value, 0, 64)
        elif canonical in STATUS_EFFECTS and not single:
            if isinstance(raw_value, bool):
                normalized = raw_value
            else:
                normalized = _normalize_status_params(f"{path}.{canonical}", raw_value, single=True)
                normalized.pop("id", None)
        else:
            _fail(f"{path}.{raw_name}", "unknown status effect parameter")
        _assign_alias(result, canonical, normalized, f"{path}.{raw_name}")
    return result


def _normalize_status_effect(value: Any, path: str) -> Any:
    if isinstance(value, bool):
        return value
    if isinstance(value, str):
        return _status_name(path, value)
    if isinstance(value, list):
        if len(value) > 8:
            _fail(path, "status_effect list cannot exceed 8 entries")
        result = []
        for i, entry in enumerate(value):
            entry_path = f"{path}[{i}]"
            if isinstance(entry, str):
                result.append(_status_name(entry_path, entry))
            elif isinstance(entry, dict):
                normalized = _normalize_status_params(entry_path, entry, single=True)
                if "id" not in normalized:
                    _fail(entry_path, "status entry requires id/effect/name/type")
                result.append(normalized)
            else:
                _fail(entry_path, "status entry must be a string or object")
        return result
    if not isinstance(value, dict):
        _fail(path, "must be a boolean, string, array, or object")
    return _normalize_status_params(path, value, single=False)


def normalize_effects(raw: Any, kind: str) -> dict[str, Any]:
    if raw is None or raw == {}:
        return deepcopy(DEFAULT_EFFECTS[kind])
    if not isinstance(raw, dict):
        _fail("effects", "must be an object")
    _reject_unknown("effects", raw, EFFECT_ORDER)
    result = _preset()
    special = {"status_effect", "particle", "sound"}
    for name, value in raw.items():
        path = f"effects.{name}"
        if name == "status_effect":
            result[name] = _normalize_status_effect(value, path)
        elif name == "particle":
            result[name] = _normalize_particle(value, path)
        elif name == "sound":
            result[name] = _normalize_sound(value, path)
        else:
            result[name] = _normalize_simple_effect(name, value, path)
    return {name: result[name] for name in EFFECT_ORDER}


def normalize_physics(raw: Any, kind: str) -> dict[str, int | float]:
    defaults = DEFAULT_PHYSICS[kind]
    if raw is None:
        raw = {}
    if not isinstance(raw, dict):
        _fail("physics", "must be an object")
    _reject_unknown("physics", raw, PHYSICS_LIMITS)
    result: dict[str, int | float] = {}
    for name in PHYSICS_LIMITS:
        value = raw.get(name, defaults[name])
        lo, hi = PHYSICS_LIMITS[name]
        result[name] = _number(f"physics.{name}", value, lo, hi)
    return result


def normalize_item_config(raw: Any) -> dict[str, Any]:
    if raw is None:
        raw = {}
    if not isinstance(raw, dict):
        _fail("item", "must be an object")
    aliases = {"maxStackSize": "max_stack_size", "category": "creative_group"}
    canonical: dict[str, Any] = {}
    for name, value in raw.items():
        if not isinstance(name, str):
            _fail("item", "field names must be strings")
        target = aliases.get(name, name)
        if target not in ("max_stack_size", "creative_group"):
            _fail(f"item.{name}", "unknown item field")
        if target in canonical and canonical[target] != value:
            _fail(f"item.{name}", f"conflicting aliases for {target}")
        canonical[target] = value
    stack = _number("item.max_stack_size", canonical.get("max_stack_size", 8), 1, 64, integer=True)
    category = canonical.get("creative_group", "equipment")
    if not isinstance(category, str) or not CATEGORY_RE.fullmatch(category.strip().lower()):
        _fail("item.creative_group", "must be a short lowercase category identifier")
    return {"max_stack_size": stack, "creative_group": category.strip().lower()}


def _normalize_sounds_map(path: str, raw: Any) -> dict[str, str]:
    if not isinstance(raw, dict):
        _fail(path, "must be an object")
    if len(raw) > 128:
        _fail(path, "cannot contain more than 128 sounds")
    result: dict[str, str] = {}
    for key in sorted(raw):
        if not isinstance(key, str) or not key or len(key) > 64 or "\x00" in key:
            _fail(path, "sound keys must be non-empty strings of at most 64 characters")
        value = raw[key]
        if not isinstance(value, str) or not value.strip() or len(value) > 256 or "\x00" in value:
            _fail(f"{path}.{key}", "must be a non-empty event name of at most 256 characters")
        result[key] = value.strip()
    return result


def normalize_display(raw: Any) -> dict[str, Any]:
    if raw is None:
        _fail("display", "is required and must be resolved before normalization")
    if not isinstance(raw, dict):
        _fail("display", "must be a resolved object")
    allowed = ("icon", "model", "texture", "animation", "sounds", "smoke_particle")
    _reject_unknown("display", raw, allowed)
    missing = [name for name in ("icon", "model", "texture", "animation") if name not in raw]
    if missing:
        _fail("display", f"missing resolved field(s): {', '.join(missing)}")
    icon = _text("display.icon", raw["icon"], limit=128, identifier=True)
    texture = _text("display.texture", raw["texture"], limit=128, identifier=True)
    model = _object("display.model", raw["model"])
    _reject_unknown("display.model", model, ("held", "flight"))
    for name in ("held", "flight"):
        if name not in model:
            _fail(f"display.model.{name}", "is required")
    animation = _object("display.animation", raw["animation"])
    _reject_unknown("display.animation", animation, ("profile",))
    if "profile" not in animation:
        _fail("display.animation.profile", "is required")
    result: dict[str, Any] = {
        "icon": icon,
        "model": {
            "held": _text("display.model.held", model["held"], limit=128, identifier=True),
            "flight": _text("display.model.flight", model["flight"], limit=128, identifier=True),
        },
        "texture": texture,
        "animation": {"profile": _text("display.animation.profile", animation["profile"], limit=128, identifier=True)},
    }
    if "sounds" in raw:
        result["sounds"] = _normalize_sounds_map("display.sounds", raw["sounds"])
    if "smoke_particle" in raw:
        result["smoke_particle"] = _text("display.smoke_particle", raw["smoke_particle"], limit=128, identifier=True)
    return result



def _sync_effect_rules(effects: Mapping[str, Any], rules: dict[str, int | float],
                       defaults: dict[str, int | float] | None, kind: str) -> None:
    """Mirror every rule-backed effect parameter into normalized Rules values."""
    for module in EFFECT_ORDER:
        config = effects.get(module)
        if not isinstance(config, dict):
            continue
        table = MODULE_PARAM_RULES.get(module, {})
        for param in sorted(config):
            mapping = table.get(param.lower())
            if mapping is None:
                continue
            if isinstance(mapping, dict):
                rule = mapping.get(kind)
                if rule is None:
                    _fail(f"effects.{module}.{param}", f"has no rule mapping for kind {kind}")
            else:
                rule = mapping
            spec = RULES_BY_KEY[rule]
            page = spec[1]
            if page in GLOBAL_OR_DEBUG_PAGES:
                _fail(f"effects.{module}.{param}", "cannot modify global or debug rules")
            original = config[param]
            if param == "releaseMode":
                rules[rule] = int(original == "follow_projectile")
                if defaults is not None:
                    defaults[rule] = rules[rule]
                continue
            snapped = _snap_rule(f"effects.{module}.{param}", original, spec)
            rules[rule] = snapped
            if defaults is not None:
                defaults[rule] = snapped
            if not isinstance(original, bool):
                config[param] = snapped

def normalize_trigger(raw: Any, kind: str) -> str:
    default = "impact" if kind == "bottle" else "timer"
    if raw is None:
        return default
    if not isinstance(raw, str) or raw.strip() not in TRIGGERS:
        _fail("trigger", "must be timer, impact, or rest")
    return raw.strip()


TOP_LEVEL_FIELDS = frozenset({
    "id", "name", "kind", "pack", "flight", "item", "rules", "defaults", "physics",
    "trigger", "effects", "display", "menu", "sounds", "smoke_particle",
})


def legacy_migration_warnings(item: Mapping[str, Any], *, legacy: bool = False) -> list[str]:
    """Describe legacy duration and semantic fields that map into 1.0.0."""
    raw_rules = item.get("rules") if isinstance(item.get("rules"), Mapping) else {}
    raw_effects = item.get("effects") if isinstance(item.get("effects"), Mapping) else {}
    flash = raw_effects.get("flash") if isinstance(raw_effects.get("flash"), Mapping) else {}
    tinnitus = raw_effects.get("tinnitus") if isinstance(raw_effects.get("tinnitus"), Mapping) else {}
    smoke = raw_effects.get("smoke") if isinstance(raw_effects.get("smoke"), Mapping) else {}
    flash_keys = {str(k).lower() for k in flash}
    tinnitus_keys = {str(k).lower() for k in tinnitus}
    smoke_keys = {str(k).lower() for k in smoke}
    notices: list[str] = []

    legacy_flash = "blind" in raw_rules or bool(flash_keys & {"duration", "blind"})
    explicit_flash = ("blindHold" in raw_rules or "blindFade" in raw_rules
                      or bool(flash_keys & FLASH_NEW_CURVE_KEYS))
    if legacy_flash and not explicit_flash:
        notices.append("legacy blind duration maps to blindHold/blindFade; prefer the 1.0.0 curve fields")

    legacy_hearing = "ringing" in raw_rules or bool(tinnitus_keys & {"duration", "seconds", "ringing"})
    explicit_hearing = ("deafHold" in raw_rules or "deafRecover" in raw_rules
                        or bool(tinnitus_keys & TINNITUS_NEW_CURVE_KEYS))
    if legacy_hearing and not explicit_hearing:
        notices.append("legacy ringing duration maps to deafHold/deafRecover; prefer the 1.0.0 curve fields")

    back_value: Any = None
    if "back" in raw_rules:
        back_value = raw_rules.get("back")
    elif "back" in flash_keys:
        back_value = next(value for key, value in flash.items() if str(key).lower() == "back")
    elif "back" in tinnitus_keys:
        back_value = next(value for key, value in tinnitus.items() if str(key).lower() == "back")
    if back_value is not None:
        numeric = float(back_value) if _is_number(back_value) and not isinstance(back_value, bool) else None
        if numeric is None or abs(numeric - 12.0) > 1e-9:
            notices.append("legacy back percentage is preserved as 0-100; the 1.0.0 default is 12")

    if legacy and ("aiCover" in raw_rules or bool(smoke_keys & {"cover", "aicover", "ai_cover"})):
        notices.append("legacy aiCover is migrated to 1.0.0 smoke perception coverage; verify the perception fields")

    radius: float | None = None
    if "flashRadius" in raw_rules and _is_number(raw_rules.get("flashRadius")):
        radius = float(raw_rules["flashRadius"])
    else:
        for key, value in flash.items():
            if str(key).lower() == "radius" and _is_number(value):
                radius = float(value)
                break
    if radius is not None and math.isfinite(radius):
        full_explicit = ("flashFullRadius" in raw_rules
                         or bool(flash_keys & {"fullradius", "full_radius", "flashfullradius"}))
        concuss_explicit = ("flashConcussRadius" in raw_rules
                            or bool(flash_keys & {"concussradius", "concuss_radius", "flashconcussradius"}))
        if not full_explicit and radius < 4.0:
            notices.append(
                f"legacy flashRadius {_clean_number(radius)} clamps implicit flashFullRadius 4 to {_clean_number(radius)}; set flashFullRadius explicitly"
            )
        if not concuss_explicit and radius < 6.5:
            notices.append(
                f"legacy flashRadius {_clean_number(radius)} clamps implicit flashConcussRadius 6.5 to {_clean_number(radius)}; set flashConcussRadius explicitly"
            )
    return notices


def _effect_rule_for_path(kind: str | None, module: str, param: str) -> str | None:
    mapping = MODULE_PARAM_RULES.get(module, {}).get(param.lower())
    if isinstance(mapping, Mapping):
        value = mapping.get(kind or "")
        return value if isinstance(value, str) else None
    return mapping if isinstance(mapping, str) else None


def introduced_040_paths(item: Mapping[str, Any]) -> list[str]:
    """Return explicitly authored 1.0.0-only fields in a raw item definition."""
    paths: list[str] = []
    kind = item.get("kind") if isinstance(item.get("kind"), str) else None
    for table_name in ("rules", "defaults"):
        table = item.get(table_name)
        if isinstance(table, Mapping):
            for key in table:
                if key in INTRODUCED_040_KEYS:
                    paths.append(f"{table_name}.{key}")
    effects = item.get("effects")
    if isinstance(effects, Mapping):
        for module, config in effects.items():
            if not isinstance(config, Mapping):
                continue
            for param in config:
                if _effect_rule_for_path(kind, str(module), str(param)) in INTRODUCED_040_KEYS:
                    paths.append(f"effects.{module}.{param}")
    return sorted(set(paths))


def introduced_040_patch_paths(kind: str | None, replace: Mapping[str, Any]) -> list[str]:
    paths: list[str] = []

    def walk(prefix: list[str], value: Any) -> None:
        if isinstance(value, Mapping) and value:
            for key, child in value.items():
                walk(prefix + str(key).split("."), child)
            return
        if len(prefix) >= 2 and prefix[0] in ("rules", "defaults") and prefix[1] in INTRODUCED_040_KEYS:
            paths.append(".".join(prefix))
        elif (len(prefix) >= 3 and prefix[0] == "effects"
              and _effect_rule_for_path(kind, prefix[1], prefix[2]) in INTRODUCED_040_KEYS):
            paths.append(".".join(prefix))

    for raw_path, value in replace.items():
        walk(str(raw_path).split("."), value)
    return sorted(set(paths))


def normalize(item: dict[str, Any]) -> None:
    """Validate and normalize an item dictionary in place.

    Raises ``ValueError`` with a dotted field path prefix on the first error.
    Calling the function twice on successfully normalized data is idempotent.
    """
    if not isinstance(item, dict):
        _fail("", "item definition must be an object")
    unknown = sorted(set(item) - TOP_LEVEL_FIELDS)
    if unknown:
        _fail("", f"unknown item field(s): {', '.join(unknown)}")
    ident = item.get("id")
    if not isinstance(ident, str) or len(ident) > 127 or not ITEM_ID_RE.fullmatch(ident):
        _fail("id", "must be a namespaced lowercase identifier of at most 127 characters")
    namespace, key = ident.split(":", 1)
    kind = item.get("kind")
    if kind not in KINDS:
        _fail("kind", "must be frag, smoke, flash, or bottle")
    name = item.get("name")
    if not isinstance(name, str) or not name.strip() or len(name) > 128 or "\x00" in name:
        _fail("name", "must be a non-empty string of at most 128 characters")
    pack = item.get("pack", "default" if namespace == "bedrock_throw" else namespace)
    if not isinstance(pack, str) or not PACK_ID_RE.fullmatch(pack):
        _fail("pack", "must be a valid pack id")
    flight = item.get("flight", LEGACY_FLIGHTS.get(ident, f"{namespace}:{key}_flight"))
    if not isinstance(flight, str) or len(flight) > 127 or not ITEM_ID_RE.fullmatch(flight):
        _fail("flight", "must be a namespaced lowercase identifier")
    raw_rules = item.get("rules") if isinstance(item.get("rules"), dict) else {}
    raw_defaults = item.get("defaults") if isinstance(item.get("defaults"), dict) else {}
    raw_effects = item.get("effects") if isinstance(item.get("effects"), dict) else {}
    rules = normalize_rules(item.get("rules"), kind)
    defaults = normalize_rules(item["defaults"], kind) if "defaults" in item else None
    effects = normalize_effects(item.get("effects"), kind)
    _sync_effect_rules(effects, rules, defaults, kind)
    raw_flash = raw_effects.get("flash") if isinstance(raw_effects.get("flash"), dict) else {}
    raw_tinnitus = raw_effects.get("tinnitus") if isinstance(raw_effects.get("tinnitus"), dict) else {}
    flash_keys = {str(k).lower() for k in raw_flash}
    tinnitus_keys = {str(k).lower() for k in raw_tinnitus}
    flash_legacy = bool(flash_keys & {"duration", "blind"})
    deaf_legacy = bool(tinnitus_keys & {"duration", "seconds", "ringing"})
    flash_effect_explicit = bool(flash_keys & FLASH_NEW_CURVE_KEYS)
    deaf_effect_explicit = bool(tinnitus_keys & TINNITUS_NEW_CURVE_KEYS)
    if flash_legacy:
        if not (flash_effect_explicit or "blindHold" in raw_rules or "blindFade" in raw_rules):
            _apply_legacy_curves(rules, flash=True, hearing=False)
        if defaults is not None and not (flash_effect_explicit or "blindHold" in raw_defaults or "blindFade" in raw_defaults):
            _apply_legacy_curves(defaults, flash=True, hearing=False)
    if deaf_legacy:
        if not (deaf_effect_explicit or "deafHold" in raw_rules or "deafRecover" in raw_rules):
            _apply_legacy_curves(rules, flash=False, hearing=True)
        if defaults is not None and not (deaf_effect_explicit or "deafHold" in raw_defaults or "deafRecover" in raw_defaults):
            _apply_legacy_curves(defaults, flash=False, hearing=True)
    flash_keys = {str(k).lower() for k in raw_flash}
    flash_radius_touched = "flashRadius" in raw_rules or bool(flash_keys & {"radius"})
    explicit_full = ("flashFullRadius" in raw_rules or "flashFullRadius" in raw_flash
                     or bool(flash_keys & {"fullradius", "full_radius"}))
    explicit_concuss = ("flashConcussRadius" in raw_rules or "flashConcussRadius" in raw_flash
                        or bool(flash_keys & {"concussradius", "concuss_radius"}))
    if flash_radius_touched:
        radius = float(rules["flashRadius"])
        if not explicit_full:
            rules["flashFullRadius"] = _clean_number(min(float(rules["flashFullRadius"]), radius))
            if defaults is not None:
                defaults["flashFullRadius"] = _clean_number(min(float(defaults["flashFullRadius"]), radius))
        if not explicit_concuss:
            rules["flashConcussRadius"] = _clean_number(min(float(rules["flashConcussRadius"]), radius))
            if defaults is not None:
                defaults["flashConcussRadius"] = _clean_number(min(float(defaults["flashConcussRadius"]), radius))
    _validate_rule_relations(rules)
    if defaults is not None:
        _validate_rule_relations(defaults, "defaults")
    result: dict[str, Any] = {
        "id": ident,
        "pack": pack,
        "flight": flight,
        "name": name.strip(),
        "kind": kind,
        "item": normalize_item_config(item.get("item")),
        "trigger": normalize_trigger(item.get("trigger"), kind),
        "rules": rules,
    }
    if defaults is not None:
        result["defaults"] = defaults
    physics = normalize_physics(item.get("physics"), kind)
    for key in PHYSICS_RULES:
        # Pack physics takes precedence over its numeric alias in rules.
        if key not in (item.get("physics") or {}) and key in (item.get("rules") or {}):
            physics[key] = rules[key]
        rules[key] = physics[key]
        if defaults is not None:
            defaults[key] = physics[key]
    result["physics"] = physics
    result["effects"] = effects
    result["display"] = normalize_display(item.get("display"))
    result["menu"] = normalize_menu(item.get("menu"), kind)
    if "sounds" in item:
        result["sounds"] = _normalize_sounds_map("sounds", item["sounds"])
    if "smoke_particle" in item:
        result["smoke_particle"] = _text("smoke_particle", item["smoke_particle"], limit=128, identifier=True)
    item.clear()
    item.update(result)


__all__ = [
    "DEFAULT_EFFECTS", "DEFAULT_PHYSICS", "DEFAULT_RULES", "EFFECT_ORDER", "EFFECT_NUMBER_PARAMS",
    "EFFECT_BOOL_PARAMS", "EFFECT_STRING_PARAMS", "FORMAT_VERSION", "KINDS", "MODULE_PARAM_RULES",
    "PAGE_BY_KIND", "RULES", "RULES_BY_KEY", "RULES_SOURCE", "RULE_KEYS", "STATUS_EFFECTS",
    "DISABLED_SMOKE_ENTITY_VISIBILITY_KEYS",
    "default_rules", "introduced_040_paths", "introduced_040_patch_paths", "legacy_migration_warnings",
    "normalize", "normalize_display", "normalize_effects", "normalize_item_config",
    "normalize_menu", "normalize_physics", "normalize_rules", "normalize_trigger",
]
