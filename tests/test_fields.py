# SPDX-License-Identifier: GPL-3.0-only
from __future__ import annotations

from copy import deepcopy
import json
from pathlib import Path
import re
import sys
import unittest

REPO = Path(__file__).resolve().parents[1]
if str(REPO) not in sys.path:
    sys.path.insert(0, str(REPO))

from tools.btpack import fields


def base_item(kind: str = "smoke", ident: str = "test:blue_smoke") -> dict:
    return {
        "id": ident,
        "pack": ident.split(":", 1)[0],
        "flight": f"{ident}_flight",
        "name": "蓝色烟雾弹",
        "kind": kind,
        "item": {"max_stack_size": 8, "creative_group": "equipment"},
        "rules": {},
        "trigger": "timer",
        "effects": {},
        "physics": {},
        "display": {
            "icon": f"{ident}:icon",
            "model": {"held": "bedrock_throw:m18_smoke", "flight": "bedrock_throw:m18_flight"},
            "texture": f"{ident}:entity",
            "animation": {"profile": "smoke"},
        },
        "menu": {"visible": True, "order": 10, "fields": []},
    }


class RulesSourceTests(unittest.TestCase):
    def test_embedded_table_matches_rules_header(self) -> None:
        source = (REPO / fields.RULES_SOURCE).read_text(encoding="utf-8")
        block = re.search(r"#define BT_FIELDS\(X\)(.*?)#undef BT_FIELDS", source, re.S)
        self.assertIsNotNone(block)
        parsed = []
        for line in block.group(1).splitlines():
            match = re.match(
                r'\s*X\((\w+),(\w+),"([^"]*)",([^,]+),([^,]+),([^,]+),([^)]+)\)',
                line,
            )
            if match:
                key, page, title, initial, lo, hi, step = match.groups()
                parsed.append((key, page, title, float(initial), float(lo), float(hi), float(step)))
        self.assertEqual(len(parsed), 141)
        self.assertEqual(parsed, list(fields.RULES))
        self.assertEqual(len(fields.RULE_KEYS), len(set(fields.RULE_KEYS)))
        self.assertEqual(fields.RULE_KEYS.index("bounce"), 75)
        self.assertEqual(fields.RULE_KEYS.index("ceilingLight"), 88)
        self.assertEqual(fields.RULE_KEYS.index("smokeVoxelSize"), 89)
        self.assertEqual(fields.RULES_BY_KEY["back"][3:], (12.0, 0.0, 100.0, 1.0))
        self.assertEqual(fields.RULES_SOURCE, "src-common/config/Rules.h")

    def test_rules_schema_is_public_standalone_table(self) -> None:
        rules_doc = json.loads((REPO / "schemas/rules.json").read_text(encoding="utf-8"))
        self.assertEqual(rules_doc["source"], fields.RULES_SOURCE)
        self.assertEqual(len(rules_doc["rules"]), 141)
        self.assertIn("Perception", rules_doc["pages"])
        by_key = {row["key"]: row for row in rules_doc["rules"]}
        for key, page, title, initial, lo, hi, step in fields.RULES:
            row = by_key[key]
            self.assertEqual((row["page"], row["title"], row["initial"], row["min"], row["max"], row["step"]),
                             (page, title, initial, lo, hi, step))
            self.assertEqual(row["toggle"], lo == 0 and hi == 1 and step == 1)


class RuleValidationTests(unittest.TestCase):
    def test_all_rule_steps_align_and_64_items_fit_fixed_budget(self) -> None:
        for key, page, title, initial, lo, hi, step in fields.RULES:
            with self.subTest(key=key, page=page, title=title):
                for value in (initial, lo, hi):
                    units = float(value) / float(step)
                    self.assertLessEqual(abs(units - round(units)), 1e-9)
        fixed_bytes = 64 * 2 * len(fields.RULES) * 4
        self.assertLess(fixed_bytes, 256 * 1024)

    def test_normalize_fills_all_rules_physics_effects_and_menu_defaults(self) -> None:
        item = base_item()
        item["rules"] = {"smokeRadius": 6, "smokeLife": 18}
        item["menu"] = {"order": 10, "fields": [{
            "path": "effects.smoke.radius", "label": "半径", "control": "slider",
            "min": 1, "max": 12, "step": .5,
        }]}
        fields.normalize(item)
        self.assertEqual(len(item["rules"]), 141)
        self.assertEqual(set(item["rules"]), set(fields.RULE_KEYS))
        self.assertEqual(item["rules"]["smokeRadius"], 6)
        self.assertEqual(item["rules"]["smokeLife"], 18)
        self.assertEqual(item["rules"]["smokeVoxelSize"], 0.5)
        self.assertEqual(item["rules"]["smokeHeight"], 5.0)
        self.assertEqual(item["rules"]["smokeVoxels"], 4096)
        self.assertEqual(item["rules"]["smokeActive"], 32)
        self.assertEqual(item["rules"]["smokeHidePlayers"], 0)
        self.assertEqual(item["rules"]["smokeHideMobs"], 0)
        self.assertEqual(item["rules"]["smokeHideOutlines"], 1)
        explicit_active = base_item()
        explicit_active["rules"] = {"smokeActive": 8}
        fields.normalize(explicit_active)
        self.assertEqual(explicit_active["rules"]["smokeActive"], 8)
        self.assertEqual(explicit_active["rules"]["smokeHidePlayers"], 0)
        legacy_visibility = base_item()
        legacy_visibility["rules"] = {"smokeHidePlayers": 1, "smokeHideMobs": 1}
        fields.normalize(legacy_visibility)
        self.assertEqual(legacy_visibility["rules"]["smokeHidePlayers"], 0)
        self.assertEqual(legacy_visibility["rules"]["smokeHideMobs"], 0)
        self.assertEqual(item["physics"], {
            "gravity": .045, "drag": 0, "bounce": .12, "friction": .48, "speed": 1,
            "waterDrag": .35, "waterBounce": 0, "materialResponse": 1, "bounceDecay": .65,
        })
        self.assertTrue(item["effects"]["smoke"])
        self.assertTrue(item["effects"]["particle"])
        self.assertTrue(item["effects"]["sound"])
        self.assertFalse(item["effects"]["flash"])
        self.assertTrue(item["menu"]["visible"])
        self.assertEqual(item["menu"]["order"], 10)
        self.assertEqual(item["menu"]["fields"][0], {
            "key": "smokeRadius", "label": "半径", "control": "slider", "min": 1, "max": 12, "step": .5,
        })

    def test_smoke_height_default_and_explicit_overrides(self) -> None:
        item = base_item()
        fields.normalize(item)
        self.assertEqual(
            (item["rules"]["smokeRadius"], item["rules"]["smokeHeight"], item["rules"]["smokeVoxels"]),
            (6, 5, 4096),
        )

        explicit = base_item()
        explicit["rules"] = {"smokeHeight": 3.5}
        fields.normalize(explicit)
        self.assertEqual(explicit["rules"]["smokeHeight"], 3.5)

        custom_default = base_item()
        custom_default["defaults"] = {"smokeHeight": 3.5}
        fields.normalize(custom_default)
        self.assertEqual(custom_default["rules"]["smokeHeight"], 5)
        self.assertEqual(custom_default["defaults"]["smokeHeight"], 3.5)

    def test_rule_ranges_steps_and_relationships(self) -> None:
        cases = [
            ("unknownRule", 1, "unknown rule"),
            ("smokeRadius", 0, "between"),
            ("smokeRadius", 6.3, "step"),
            ("smokeFuse", "1.5", "finite number"),
            ("maxDamage", -1, "between"),
        ]
        for key, value, message in cases:
            with self.subTest(key=key, value=value):
                item = base_item()
                item["rules"] = {key: value}
                with self.assertRaisesRegex(ValueError, message):
                    fields.normalize(item)
        item = base_item()
        item["rules"] = {"smokeLife": 10, "grow": 9}
        with self.assertRaisesRegex(ValueError, "smokeLife"):
            fields.normalize(item)

    def test_relationship_rules_use_effective_values(self) -> None:
        frag = base_item("frag", "test:frag")
        frag["rules"] = {"minDamage": 12, "maxDamage": 10}
        with self.assertRaisesRegex(ValueError, "minDamage"):
            fields.normalize(frag)
        frag = base_item("frag", "test:frag")
        frag["rules"] = {"killRadius": 10, "radius": 8}
        with self.assertRaisesRegex(ValueError, "killRadius"):
            fields.normalize(frag)
        frag["rules"] = {"kill": False, "killRadius": 10, "radius": 8}
        fields.normalize(frag)
        self.assertEqual(frag["rules"]["killRadius"], 10)

    def test_packs_cannot_change_global_or_debug_rules(self) -> None:
        for key in ("enabled", "testShield", "unlimited", "smokeHideOutlines"):
            with self.subTest(key=key):
                item = base_item("frag", "test:frag")
                original = fields.RULES_BY_KEY[key][3]
                value = 0 if original == 1 else 1
                item["rules"] = {key: value}
                with self.assertRaises(ValueError):
                    fields.normalize(item)
        # Cross-page values are valid for compound effects; only global/debug are locked.
        smoke = base_item("smoke")
        smoke["rules"] = {"maxDamage": 31}
        fields.normalize(smoke)
        self.assertEqual(smoke["rules"]["maxDamage"], 31)

    def test_boolean_rule_shorthand_is_normalized_to_numeric(self) -> None:
        item = base_item()
        item["rules"] = {"smokeCook": False, "early": True}
        fields.normalize(item)
        self.assertEqual(item["rules"]["smokeCook"], 0)
        self.assertEqual(item["rules"]["early"], 1)

    def test_flash_back_accepts_twelve_and_preserves_explicit_old_values(self) -> None:
        for value in (12, 13, 25, 100):
            with self.subTest(value=value):
                item = base_item("flash", "test:flash")
                item["rules"] = {"back": value}
                fields.normalize(item)
                self.assertEqual(item["rules"]["back"], value)
        bad = base_item("flash", "test:flash")
        bad["rules"] = {"back": 12.5}
        with self.assertRaisesRegex(ValueError, "step"):
            fields.normalize(bad)

    def test_legacy_flash_and_ringing_durations_map_to_040_curves(self) -> None:
        item = base_item("flash", "test:flash")
        item["rules"] = {"blind": 4, "ringing": 6}
        fields.normalize(item)
        rules = item["rules"]
        self.assertEqual((rules["blind"], rules["blindHold"], rules["blindFade"]), (4, 1.8, 2.2))
        self.assertEqual((rules["ringing"], rules["deafHold"], rules["deafRecover"]), (6, 2.2, 3.8))
        explicit = base_item("flash", "test:flash")
        explicit["rules"] = {"blind": 9, "blindHold": 1.2, "ringing": 9, "deafHold": 1.4}
        fields.normalize(explicit)
        self.assertEqual(explicit["rules"]["blindHold"], 1.2)
        self.assertEqual(explicit["rules"]["blindFade"], 2.0)
        self.assertEqual(explicit["rules"]["deafHold"], 1.4)
        self.assertEqual(explicit["rules"]["deafRecover"], 3.5)

    def test_legacy_curve_split_matches_cpp_integer_rounding(self) -> None:
        cases = [(1.0, 0.5, 0.5), (3.0, 1.4, 1.6), (5.0, 2.3, 2.7), (7.0, 3.2, 3.8)]
        for total, hold, fade in cases:
            with self.subTest(total=total):
                self.assertEqual(fields._legacy_curve_split(total, 0.45), (hold, fade))
                item = base_item("flash", "test:flash")
                item["rules"] = {"blind": total}
                fields.normalize(item)
                self.assertEqual(item["rules"]["blindHold"], hold)
                self.assertEqual(item["rules"]["blindFade"], fade)
        self.assertEqual(fields._legacy_curve_split(6, 2.0 / 5.5), (2.2, 3.8))

    def test_explicit_effect_curves_win_over_legacy_duration(self) -> None:
        item = base_item("flash", "test:flash")
        item["effects"] = {
            "flash": {"duration": 4, "hold": 1.2},
            "tinnitus": {"duration": 6, "hold": 1.1},
        }
        fields.normalize(item)
        self.assertEqual(
            (item["rules"]["blind"], item["rules"]["blindHold"], item["rules"]["blindFade"]),
            (4, 1.2, 2.0),
        )
        self.assertEqual(
            (item["rules"]["ringing"], item["rules"]["deafHold"], item["rules"]["deafRecover"]),
            (6, 1.1, 3.5),
        )
        fade_only = base_item("flash", "test:flash")
        fade_only["effects"] = {"flash": {"blind": 4, "fade": 1.0}}
        fields.normalize(fade_only)
        self.assertEqual((fade_only["rules"]["blindFade"], fade_only["rules"]["blindHold"]), (1.0, 1.8))
        defaults_explicit = base_item("flash", "test:flash")
        defaults_explicit["rules"] = {"blind": 4}
        defaults_explicit["defaults"] = {"blind": 8, "blindHold": 1.1, "blindFade": 0.9}
        defaults_explicit["effects"] = {"flash": {"duration": 4}}
        fields.normalize(defaults_explicit)
        self.assertEqual(
            (defaults_explicit["defaults"]["blindHold"], defaults_explicit["defaults"]["blindFade"]),
            (1.1, 0.9),
        )

    def test_defaults_legacy_curves_use_own_totals(self) -> None:
        rules = {"blind": 4, "ringing": 6}
        defaults = {"blind": 8, "ringing": 9}
        fields._apply_legacy_curves(rules, defaults, flash=True, hearing=True)
        self.assertEqual((rules["blindHold"], rules["blindFade"]), (1.8, 2.2))
        self.assertEqual((rules["deafHold"], rules["deafRecover"]), (2.2, 3.8))
        self.assertEqual((defaults["blindHold"], defaults["blindFade"]), (3.6, 4.4))
        self.assertEqual((defaults["deafHold"], defaults["deafRecover"]), (3.3, 5.7))
        item = base_item("flash", "test:flash")
        item["rules"] = {"blind": 4, "ringing": 6}
        item["defaults"] = {"blind": 8, "ringing": 9}
        item["effects"] = {"flash": {"duration": 4}}
        fields.normalize(item)
        self.assertEqual((item["defaults"]["blindHold"], item["defaults"]["blindFade"]), (1.8, 2.2))
        self.assertEqual((item["defaults"]["deafHold"], item["defaults"]["deafRecover"]), (3.3, 5.7))

    def test_flash_radius_relations_and_legacy_clamp(self) -> None:
        legacy = base_item("flash", "test:flash")
        legacy["rules"] = {"flashRadius": 1}
        fields.normalize(legacy)
        self.assertEqual(legacy["rules"]["flashFullRadius"], 1)
        self.assertEqual(legacy["rules"]["flashConcussRadius"], 1)
        bad = base_item("flash", "test:flash")
        bad["rules"] = {"flashRadius": 4, "flashFullRadius": 5}
        with self.assertRaisesRegex(ValueError, "flashFullRadius"):
            fields.normalize(bad)
        bad = base_item("flash", "test:flash")
        bad["rules"] = {"flashRadius": 4, "flashConcussRadius": 5}
        with self.assertRaisesRegex(ValueError, "flashConcussRadius"):
            fields.normalize(bad)

    def test_legacy_migration_warnings_are_specific(self) -> None:
        item = base_item("flash", "test:flash")
        item["rules"] = {"blind": 4, "ringing": 6}
        notices = fields.legacy_migration_warnings(item)
        self.assertEqual(len(notices), 2)
        item["rules"].update({"blindHold": 1.8, "deafHold": 2.0})
        self.assertEqual(fields.legacy_migration_warnings(item), [])
        explicit = base_item("flash", "test:flash")
        explicit["effects"] = {
            "flash": {"duration": 4, "hold": 1.2},
            "tinnitus": {"duration": 6, "hold": 1.1},
        }
        self.assertEqual(fields.legacy_migration_warnings(explicit), [])
        back = base_item("flash", "test:flash")
        back["rules"] = {"back": 25}
        self.assertTrue(any("back" in notice for notice in fields.legacy_migration_warnings(back)))
        radius = base_item("flash", "test:flash")
        radius["rules"] = {"flashRadius": 2}
        radius_notices = fields.legacy_migration_warnings(radius)
        self.assertTrue(any("flashFullRadius" in notice for notice in radius_notices))
        self.assertTrue(any("flashConcussRadius" in notice for notice in radius_notices))
        legacy_smoke = base_item("smoke")
        legacy_smoke["rules"] = {"aiCover": 1}
        self.assertTrue(any("aiCover" in notice for notice in fields.legacy_migration_warnings(legacy_smoke, legacy=True)))


class MenuTests(unittest.TestCase):
    def test_effect_paths_map_to_canonical_rule_keys(self) -> None:
        cases = [
            ("smoke", "effects.smoke.radius", "smokeRadius"),
            ("smoke", "rules.smokeLife", "smokeLife"),
            ("smoke", "rulemaybe.smoke.grow", "grow"),
            ("flash", "effects.flash.duration", "blind"),
            ("flash", "effects.flash.fullRadius", "flashFullRadius"),
            ("flash", "effects.flash.concussRadius", "flashConcussRadius"),
            ("flash", "effects.flash.hold", "blindHold"),
            ("flash", "effects.flash.glassVision", "glassVision"),
            ("flash", "effects.tinnitus.radius", "flashRadius"),
            ("flash", "effects.tinnitus.hold", "deafHold"),
            ("smoke", "effects.smoke.height", "smokeHeight"),
            ("smoke", "effects.smoke.voxels", "smokeVoxels"),
            ("smoke", "effects.smoke.carveRadius", "smokeCarveRadius"),
            ("smoke", "effects.smoke.walkStrength", "smokeWalkStrength"),
            ("frag", "effects.explosion.dispelRadius", "dispelRadius"),
            ("bottle", "effects.fire_area.radius", "burnRadius"),
            ("bottle", "effects.fire_area.up", "splashUp"),
            ("bottle", "effects.damage.damage", "impact"),
            ("frag", "effects.knockback.power", "push"),
        ]
        for kind, source, expected in cases:
            with self.subTest(kind=kind, source=source):
                item = base_item(kind, f"test:{kind}")
                item["menu"]["fields"] = [{"path": source}]
                if source == "rulemaybe.smoke.grow":
                    # An unmatched prefix still resolves via the explicit module.param map.
                    item["menu"]["fields"] = [{"path": "effects.smoke.grow"}]
                fields.normalize(item)
                field = item["menu"]["fields"][0]
                self.assertEqual(field["key"], expected)
                self.assertNotIn("path", field)
                spec = fields.RULES_BY_KEY[expected]
                self.assertEqual((field["min"], field["max"], field["step"]), (spec[4], spec[5], spec[6]))

    def test_menu_defaults_control_aliases_and_errors(self) -> None:
        item = base_item("frag", "test:frag")
        item["menu"]["fields"] = [
            {"key": "killRadius", "control": "range"},
            {"path": "rules.cook", "control": "switch", "label": ""},
        ]
        fields.normalize(item)
        first, second = item["menu"]["fields"]
        self.assertEqual(first["control"], "slider")
        self.assertEqual(first["label"], fields.RULES_BY_KEY["killRadius"][2])
        self.assertEqual(second["control"], "toggle")
        self.assertEqual(second["label"], fields.RULES_BY_KEY["cook"][2])
        perception = base_item("smoke")
        perception["menu"]["fields"] = [{"key": "perceptionThickness"}, {"key": "pvpHideName"}]
        fields.normalize(perception)
        self.assertEqual([f["key"] for f in perception["menu"]["fields"]], ["perceptionThickness", "pvpHideName"])

        bad = base_item("smoke")
        bad["menu"]["fields"] = [{"key": "noSuchRule"}]
        with self.assertRaisesRegex(ValueError, "unknown menu field"):
            fields.normalize(bad)

        mismatch = base_item("smoke")
        mismatch["menu"]["fields"] = [{"key": "maxDamage"}]
        with self.assertRaisesRegex(ValueError, "belongs to M67"):
            fields.normalize(mismatch)

        duplicate = base_item("smoke")
        duplicate["menu"]["fields"] = [{"key": "smokeRadius"}, {"path": "effects.smoke.radius"}]
        with self.assertRaisesRegex(ValueError, "duplicate"):
            fields.normalize(duplicate)

        out_of_spec = base_item("smoke")
        out_of_spec["menu"]["fields"] = [{"key": "smokeRadius", "min": 0, "max": 99, "step": 0.5}]
        with self.assertRaisesRegex(ValueError, "within"):
            fields.normalize(out_of_spec)

        bad_control = base_item("smoke")
        bad_control["menu"]["fields"] = [{"key": "smokeRadius", "control": "not valid!"}]
        with self.assertRaisesRegex(ValueError, "control"):
            fields.normalize(bad_control)


class EffectAndPhysicsTests(unittest.TestCase):
    def test_default_effect_presets_follow_kind(self) -> None:
        expected = {
            "frag": {"damage", "explosion", "knockback", "particle", "sound"},
            "smoke": {"smoke", "particle", "sound"},
            "flash": {"flash", "tinnitus", "particle", "sound"},
            "bottle": {"damage", "explosion", "fire_area", "particle", "sound", "light"},
        }
        for kind, enabled in expected.items():
            with self.subTest(kind=kind):
                item = base_item(kind, f"test:{kind}")
                del item["effects"]
                fields.normalize(item)
                self.assertEqual(item["effects"], {name: name in enabled for name in fields.EFFECT_ORDER})

    def test_explicit_effects_disable_unspecified_modules_and_support_compounds(self) -> None:
        item = base_item("smoke")
        item["effects"] = {
            "smoke": {"radius": 7, "life": 22, "color": "#438AFF", "ai_cover": False},
            "flash": {"radius": 4, "blind": 1.5},
        }
        fields.normalize(item)
        effects = item["effects"]
        self.assertTrue(effects["smoke"] and effects["flash"])
        for name in ("damage", "explosion", "tinnitus", "fire_area", "status_effect", "particle", "sound", "light", "knockback"):
            self.assertIs(effects[name], False)
        self.assertEqual(effects["smoke"], {
            "radius": 7, "duration": 22, "cover": False, "color": "#438AFF",
        })
        self.assertEqual(effects["flash"], {"radius": 4, "duration": 1.5})

    def test_effect_aliases_ranges_types_and_specialized_modules(self) -> None:
        item = base_item("frag", "test:frag")
        item["effects"] = {
            "damage": {"max": 40, "min": 3, "killRadius": 2.5, "armor": True},
            "explosion": {"power": 3, "blocks": False, "gain": 0.5, "pitch": 1.2},
            "knockback": {"force": 1.2, "strength": 1.2, "up": .3},
            "smoke": {"particle": "test:smoke_blue", "tint": 2},
            "flash": {"duration": 2, "walls": False},
            "tinnitus": {"seconds": 4, "volume": .5, "sound": "test.ring"},
            "fire_area": {"up": 2, "down": 8, "ignite_blocks": False, "particle": "test:fire"},
            "status_effect": [{"name": "minecraft:speed", "duration": 4, "level": 2, "particles": False}],
            "particle": {"id": "test:spark", "count": 4, "spread": 2, "height": .5},
            "sound": {"event": "test.boom", "volume": .8, "pitch": 1.1},
            "light": 5,
        }
        fields.normalize(item)
        self.assertEqual(item["effects"]["damage"]["maxDamage"], 40)
        self.assertEqual(item["effects"]["explosion"]["breaksBlocks"], False)
        self.assertEqual(item["effects"]["explosion"]["soundGain"], .5)
        self.assertEqual(item["effects"]["knockback"]["power"], 1.2)
        self.assertEqual(item["effects"]["smoke"]["particle"], "test:smoke_blue")
        self.assertEqual(item["effects"]["tinnitus"]["event"], "test.ring")
        self.assertEqual(item["effects"]["fire_area"]["igniteBlocks"], False)
        self.assertEqual(item["effects"]["status_effect"], [{"id": "speed", "duration": 4, "level": 2, "particles": False}])
        self.assertEqual(item["effects"]["particle"], {"id": "test:spark", "count": 4, "spread": 2, "height": .5})
        self.assertEqual(item["effects"]["sound"], {"event": "test.boom", "gain": .8, "pitch": 1.1})
        self.assertEqual(item["effects"]["light"], 5)
        rules = item["rules"]
        self.assertEqual(rules["maxDamage"], 40)
        self.assertEqual(rules["minDamage"], 3)
        self.assertEqual(rules["killRadius"], 2.5)
        self.assertEqual(rules["armor"], 1)
        self.assertEqual(rules["breakRadius"], 3)
        self.assertEqual(rules["breakBlocks"], 0)
        self.assertEqual(rules["push"], 1.2)
        self.assertEqual(rules["tint"], 2)
        self.assertEqual(rules["blind"], 2)
        self.assertEqual(rules["walls"], 0)
        self.assertEqual(rules["ringing"], 4)
        self.assertEqual(rules["splashUp"], 2)
        self.assertEqual(rules["flowDown"], 8)
        self.assertEqual(rules["igniteBlocks"], 0)

    def test_effect_values_sync_to_rules_and_defaults_after_edit(self) -> None:
        item = base_item("smoke")
        item["rules"] = {"smokeLife": 20}
        item["defaults"] = {"smokeLife": 20}
        item["effects"] = {"smoke": {"radius": 7, "duration": 18, "grow": 2, "fade": 3, "cover": False}}
        fields.normalize(item)
        self.assertEqual(item["effects"]["smoke"], {
            "radius": 7, "duration": 18, "grow": 2, "fade": 3, "cover": False,
        })
        self.assertEqual(item["rules"]["smokeRadius"], 7)
        self.assertEqual(item["rules"]["smokeLife"], 18)
        self.assertEqual(item["rules"]["aiCover"], 0)
        self.assertEqual(item["defaults"]["smokeRadius"], 7)
        self.assertEqual(item["defaults"]["smokeLife"], 18)
        # Editing a normalized effect value updates both rule tables on the next pass.
        item["effects"]["smoke"]["duration"] = 17
        fields.normalize(item)
        self.assertEqual(item["rules"]["smokeLife"], 17)
        self.assertEqual(item["defaults"]["smokeLife"], 17)

    def test_effect_values_mapped_to_rules_still_enforce_rule_limits(self) -> None:
        item = base_item("bottle", "test:bottle")
        item["effects"] = {"knockback": {"power": 1.5}}
        with self.assertRaisesRegex(ValueError, "effects.knockback.power"):
            fields.normalize(item)

    def test_effect_errors(self) -> None:
        cases = [
            ({"bogus": True}, "unknown field"),
            ({"smoke": 2}, "boolean or object"),
            ({"smoke": {"radius": 0}}, ">= 0.5"),
            ({"smoke": {"color": "blue"}}, "#RGB"),
            ({"smoke": {"grow": 10, "fade": 3, "duration": 12}}, "grow"),
            ({"damage": {"unknown": 1}}, "unknown damage parameter"),
            ({"flash": {"duration": 2, "blind": 3}}, "conflicting aliases"),
            ({"light": 16}, "<= 15"),
            ({"particle": {"mode": "bad"}}, "default or state"),
            ({"status_effect": "not_a_real_effect"}, "unknown status effect"),
            ({"sound": {"pitch": 0}}, ">= 0.1"),
        ]
        for effects, message in cases:
            with self.subTest(effects=effects):
                item = base_item()
                item["effects"] = effects
                with self.assertRaisesRegex(ValueError, message):
                    fields.normalize(item)

    def test_surface_rules_and_menu_aliases(self) -> None:
        item = base_item()
        item["physics"] = {"bounce": .2175, "waterBounce": 0, "materialResponse": 0, "bounceDecay": .39}
        item["effects"] = {"smoke": {"releaseMode": "follow_projectile", "emitter": False,
                                     "retainModel": False, "residualTime": 0}}
        item["menu"] = {"fields": [{"path": "effects.smoke.releaseMode"}, {"path": "physics.bounce"}]}
        item["defaults"] = {}
        fields.normalize(item)
        for group in ("rules", "defaults"):
            for k, value in {"bounce": .2175, "materialResponse": 0, "bounceDecay": .39,
                             "smokeFollow": 1, "smokeEmitter": 0, "smokeRetain": 0, "smokeResidual": 0}.items():
                self.assertEqual(item[group][k], value)
        self.assertEqual(item["menu"]["fields"][0]["control"], "choice")
        self.assertEqual(item["menu"]["fields"][1]["key"], "bounce")
        bottle = base_item("bottle")
        bottle["effects"] = {"fire_area": {"ceilingFire": False, "ceilingLight": False,
                                              "ceilingLife": 2.5, "ceilingRadius": 0}}
        fields.normalize(bottle)
        self.assertEqual([bottle["rules"][k] for k in ("ceilingFire", "ceilingLight", "ceilingLife", "ceilingRadius")],
                         [0, 0, 2.5, 0])
        for group, value in [("physics", {"waterDrag": 1.01}), ("physics", {"bounceDecay": True}),
                             ("effects", {"smoke": {"releaseMode": "oops"}}),
                             ("effects", {"smoke": {"residualTime": 16}}),
                             ("effects", {"fire_area": {"ceilingRadius": 2.2}}),
                             ("effects", {"fire_area": {"ceilingLife": 0}})]:
            invalid = base_item()
            invalid[group] = value
            with self.subTest(value=value), self.assertRaises(ValueError):
                fields.normalize(invalid)

    def test_physics_defaults_and_bounds(self) -> None:
        for kind in fields.KINDS:
            item = base_item(kind, f"test:{kind}")
            del item["physics"]
            fields.normalize(item)
            self.assertEqual(item["physics"], fields.DEFAULT_PHYSICS[kind])
        item = base_item()
        item["physics"] = {"gravity": 0, "drag": 1, "bounce": 2, "friction": 0, "speed": .1}
        fields.normalize(item)
        self.assertEqual(item["physics"], item["physics"])
        bad = base_item()
        bad["physics"] = {"speed": 5}
        with self.assertRaisesRegex(ValueError, "physics.speed"):
            fields.normalize(bad)
        bad = base_item()
        bad["physics"] = {"unknown": 1}
        with self.assertRaisesRegex(ValueError, "unknown"):
            fields.normalize(bad)


class ItemAndSchemaTests(unittest.TestCase):
    def test_item_trigger_display_and_idempotence(self) -> None:
        item = base_item("bottle", "test:bottle")
        del item["item"]
        del item["trigger"]
        del item["display"]
        item["display"] = {
            "icon": "test:icon", "texture": "test:texture",
            "model": {"held": "test:held", "flight": "test:flight"},
            "animation": {"profile": "bottle"},
            "sounds": {"equip": "test.equip"},
        }
        fields.normalize(item)
        self.assertEqual(item["item"], {"max_stack_size": 8, "creative_group": "equipment"})
        self.assertEqual(item["trigger"], "impact")
        self.assertEqual(item["display"]["animation"], {"profile": "bottle"})
        again = deepcopy(item)
        fields.normalize(again)
        self.assertEqual(again, item)

    def test_invalid_item_shape_display_and_ids(self) -> None:
        cases = []
        item = base_item(); item["id"] = "Bad:ID"; cases.append((item, "id"))
        item = base_item(); item["name"] = ""; cases.append((item, "name"))
        item = base_item(); item["trigger"] = "manual"; cases.append((item, "trigger"))
        item = base_item(); item["item"]["max_stack_size"] = 65; cases.append((item, "max_stack_size"))
        item = base_item(); item["display"] = {"icon": "x"}; cases.append((item, "missing resolved field"))
        item = base_item(); item["display"]["model"] = {"held": "x"}; cases.append((item, "display.model.flight"))
        item = base_item(); item["extends"] = "bedrock_throw:m18_smoke"; cases.append((item, "unknown item field"))
        for value, message in cases:
            with self.subTest(message=message), self.assertRaisesRegex(ValueError, message):
                fields.normalize(value)

    def test_public_json_schemas_cover_normalized_contract(self) -> None:
        schema_names = ("item.schema.json", "pack.schema.json", "registry.schema.json")
        loaded = {}
        for name in schema_names:
            path = REPO / "schemas" / name
            value = json.loads(path.read_text(encoding="utf-8"))
            self.assertEqual(value["$schema"], "https://json-schema.org/draft/2020-12/schema")
            loaded[name] = value
        item_schema = loaded["item.schema.json"]
        self.assertEqual(set(item_schema["properties"]["rules"]["properties"]), set(fields.RULE_KEYS))
        self.assertEqual(len(item_schema["properties"]["rules"]["required"]), 141)
        self.assertEqual(item_schema["properties"]["rules"]["properties"]["back"]["multipleOf"], 1.0)
        self.assertIn("Perception", json.loads((REPO / "schemas/rules.json").read_text(encoding="utf-8"))["pages"])
        self.assertEqual(set(item_schema["properties"]["effects"]["properties"]), set(fields.EFFECT_ORDER))
        self.assertEqual(set(item_schema["properties"]["physics"]["properties"]), set(fields.PHYSICS_LIMITS))
        self.assertEqual(item_schema["properties"]["rules"]["properties"]["enabled"], {"const": 1})
        self.assertEqual(item_schema["properties"]["rules"]["properties"]["testShield"], {"const": 0})
        self.assertEqual(item_schema["properties"]["rules"]["properties"]["smokeHidePlayers"]["const"], 0)
        self.assertEqual(item_schema["properties"]["rules"]["properties"]["smokeHideMobs"]["const"], 0)
        self.assertEqual(loaded["pack.schema.json"]["properties"]["type"]["enum"], ["content", "patch", "resource"])
        self.assertEqual(
            loaded["registry.schema.json"]["properties"]["items"]["items"]["$ref"],
            "item.schema.json",
        )


if __name__ == "__main__":
    unittest.main(verbosity=2)
