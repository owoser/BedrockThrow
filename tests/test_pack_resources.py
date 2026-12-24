# SPDX-License-Identifier: GPL-3.0-only
"""Offline tests for the stdlib-only Throw Pack resource compiler."""
from __future__ import annotations

import json
from pathlib import Path
import tempfile
import unittest

from tools.btpack.resources import PackError, generate

ROOT = Path(__file__).resolve().parents[1]
TEMP_PARENT = ROOT / "build/v30/assets"


def write_json(path: Path, value: object) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(json.dumps(value, ensure_ascii=False, indent=2) + "\n", encoding="utf-8", newline="\n")


def read_json(path: Path):
    return json.loads(path.read_text(encoding="utf-8"))


def make_base(base: Path) -> None:
    for name, version, uuid in (
        ("behavior_pack", [0, 3, 0], "11111111-1111-4111-8111-111111111111"),
        ("resource_pack", [0, 3, 0], "22222222-2222-4222-8222-222222222222"),
    ):
        write_json(base / name / "manifest.json", {
            "format_version": 2,
            "header": {"name": name, "uuid": uuid, "version": version},
            "modules": [{"type": "data" if name == "behavior_pack" else "resources",
                         "uuid": "33333333-3333-4333-8333-333333333333", "version": version}],
        })
    write_json(base / "resource_pack/textures/item_texture.json", {
        "resource_pack_name": "bedrock_throw", "texture_name": "atlas.items",
        "texture_data": {
            "bedrock_throw_m67_frag": {"textures": "textures/items/bedrock_throw/m67_frag"},
            "bedrock_throw_m18_smoke": {"textures": "textures/items/bedrock_throw/m18_smoke"},
            "bedrock_throw_m84_flash": {"textures": "textures/items/bedrock_throw/m84_flash"},
            "bedrock_throw_molotov": {"textures": "textures/items/bedrock_throw/molotov"},
        },
    })
    entity_tex = base / "resource_pack/textures/entity/bedrock_throw"
    entity_tex.mkdir(parents=True)
    for name in ("m67_frag_default", "m18_smoke_default", "m84_flash_default", "molotov_default"):
        (entity_tex / f"{name}.png").write_bytes(b"PNG")
    icons = base / "resource_pack/textures/items/bedrock_throw"
    icons.mkdir(parents=True)
    for name in ("m67_frag", "m18_smoke", "m84_flash", "molotov"):
        (icons / f"{name}.png").write_bytes(b"PNG")
    cues = (
        "draw_frag draw_smoke draw_flash draw_bottle stow_frag stow_smoke stow_flash stow_bottle "
        "pull insert lever tink jingle slosh sleeve toss swing pass stone metal wood soft bounce "
        "roll splash blast distant bang ring vent hiss glass pour spread fire out blow open strike "
        "spark ignite close crackle"
    ).split()
    write_json(base / "resource_pack/sounds/sound_definitions.json", {
        "format_version": "1.14.0",
        "sound_definitions": {
            "bedrock_throw." + cue: {"category": "player", "sounds": ["sounds/bedrock_throw/" + cue]}
            for cue in cues
        },
    })
    for stem, ident in (("m67_frag", "geometry.bedrock_throw.m67_frag"),
                        ("m67_flight", "geometry.bedrock_throw.m67_flight"),
                        ("m18_smoke", "geometry.bedrock_throw.m18_smoke"),
                        ("m18_flight", "geometry.bedrock_throw.m18_flight"),
                        ("m84_flash", "geometry.bedrock_throw.m84_flash"),
                        ("m84_flight", "geometry.bedrock_throw.m84_flight"),
                        ("molotov", "geometry.bedrock_throw.molotov"),
                        ("molotov_flight", "geometry.bedrock_throw.molotov_flight")):
        write_json(base / f"resource_pack/models/entity/bedrock_throw_{stem}.geo.json", {
            "format_version": "1.16.0",
            "minecraft:geometry": [{"description": {"identifier": ident}, "bones": []}],
        })
    write_json(base / "resource_pack/animations/base.animation.json", {"format_version": "1.8.0", "animations": {
        "animation.bedrock_throw.hold_first": {"bones": {}},
        "animation.bedrock_throw.hold_third": {"bones": {}},
        "animation.bedrock_throw.hold_first.m18_smoke": {"bones": {}},
        "animation.bedrock_throw.hold_third.m18_smoke": {"bones": {}},
        "animation.bedrock_throw.hold_first.m84_flash": {"bones": {}},
        "animation.bedrock_throw.hold_third.m84_flash": {"bones": {}},
        "animation.bedrock_throw.hold_first.molotov": {"bones": {}},
        "animation.bedrock_throw.hold_third.molotov": {"bones": {}},
        "animation.bedrock_throw.lever": {"bones": {}},
        "animation.bedrock_throw.m67_frag.air_spin": {"bones": {}},
        "animation.bedrock_throw.molotov.movement": {"bones": {}},
        "animation.bedrock_throw.molotov.air": {"bones": {}},
    }})
    write_json(base / "resource_pack/particles/smoke_white.particle.json", {"format_version": "1.10.0", "particle_effect": {
        "description": {"identifier": "bedrock_throw:smoke_white", "basic_render_parameters": {
            "material": "particles_blend", "texture": "textures/particle/bt_soft"}},
        "components": {"minecraft:particle_appearance_tinting": {"color": [1, 1, 1, 1]}},
    }})
    ids = ("q.is_item_name_any('slot.weapon.mainhand', 0, 'bedrock_throw:m67_frag', "
           "'bedrock_throw:m18_smoke', 'bedrock_throw:m84_flash', 'bedrock_throw:molotov')")
    bottle = "q.is_item_name_any('slot.weapon.mainhand', 0, 'bedrock_throw:molotov')"
    write_json(base / "resource_pack/render_controllers/player_arms.json", {"render_controllers": {"x": {
        "general": ids, "bottle": bottle}}})
    write_json(base / "resource_pack/animations/hold.animation.json", {"animations": {"x": {
        "general": ids, "bottle": bottle}}})
    write_json(base / "resource_pack/texts/languages.json", ["en_US", "zh_CN"])
    (base / "resource_pack/texts").mkdir(parents=True, exist_ok=True)
    (base / "resource_pack/texts/zh_CN.lang").write_text("existing=保留\n", encoding="utf-8", newline="\n")
    (base / "resource_pack/texts/en_US.lang").write_text("existing=keep\n", encoding="utf-8", newline="\n")
    bp = base / "behavior_pack"
    for key, flight in (("m67_frag", "m67_flight"), ("m18_smoke", "m18_flight"),
                        ("m84_flash", "m84_flight"), ("molotov", "molotov_flight")):
        write_json(bp / f"items/{key}.json", {"minecraft:item": {"description": {"identifier": f"bedrock_throw:{key}"}}})
        write_json(bp / f"recipes/{key}.json", {"minecraft:recipe_shapeless": {"description": {"identifier": f"bedrock_throw:{key}"}}})
        write_json(bp / f"entities/{flight}.json", {"minecraft:entity": {"description": {"identifier": f"bedrock_throw:{flight}"}}})
        write_json(base / f"resource_pack/attachables/bedrock_throw_{key}.json", {"minecraft:attachable": {"description": {"identifier": f"bedrock_throw:{key}"}}})
        write_json(base / f"resource_pack/entity/{flight}.entity.json", {"minecraft:client_entity": {"description": {"identifier": f"bedrock_throw:{flight}"}}})


def make_pack(root: Path) -> None:
    write_json(root / "pack.json", {
        "format_version": 1, "id": "test", "name": "测试包", "version": "1.0.0",
        "authors": ["Tester"], "description": "resource test", "type": "content",
        "requires": {"bedrock_throw": ">=0.3.0 <0.4.0"}, "dependencies": {"default": "^1.0.0"},
    })
    a = root / "assets/test"
    for sub in ("textures/entity", "textures/items", "sounds", "models/entity", "animations", "particles", "lang"):
        (a / sub).mkdir(parents=True, exist_ok=True)
    (a / "textures/entity/blue.png").write_bytes(b"CUSTOM-PNG")
    (a / "textures/items/blue_icon.png").write_bytes(b"ICON-PNG")
    (a / "sounds/blue_equip.ogg").write_bytes(b"OggS-test")
    write_json(a / "models/entity/blue.geo.json", {
        "format_version": "1.16.0", "minecraft:geometry": [
            {"description": {"identifier": "geometry.test.blue"}, "bones": [{"name": "bt_grip"}]},
            {"description": {"identifier": "geometry.test.blue_flight"}, "bones": [{"name": "bt_shell"}]},
        ],
    })
    write_json(a / "animations/blue.animation.json", {"format_version": "1.8.0", "animations": {
        "animation.test.blue.first": {"bones": {}},
        "animation.test.blue.third": {"bones": {}},
        "animation.test.blue.lever": {"bones": {}},
        "animation.test.blue.air": {"bones": {}},
    }})
    write_json(a / "particles/spark.particle.json", {"format_version": "1.10.0", "particle_effect": {
        "description": {"identifier": "test:spark"}, "components": {}}})
    write_json(a / "lang/zh_CN.json", {"custom.key": "自定义文本"})
    write_json(root / "data/test/recipes/blue.json", {"format_version": "1.20.10", "minecraft:recipe_shapeless": {
        "description": {"identifier": "test:blue_smoke"}, "tags": ["crafting_table"],
        "ingredients": [{"item": "minecraft:coal"}], "result": {"item": "test:blue_smoke", "count": 1}}})


def make_item() -> dict:
    return {
        "id": "test:blue_smoke", "flight": "test:blue_smoke_flight", "pack": "test",
        "name": "蓝色烟雾弹", "kind": "smoke", "extends": "bedrock_throw:m18_smoke",
        "rules": {"smokeRadius": 6}, "item": {"max_stack_size": 12, "creative_group": "equipment"},
        "effects": {"smoke": {"radius": 6, "duration": 18, "color": "#438AFF"}},
        "display": {
            "icon": "test:icon/blue_icon",
            "texture": "test:entity/blue",
            "model": {"held": "test:blue", "flight": "test:blue_flight"},
            "animation": {"profile": "test:blue"},
            "sounds": {"equip": "test:blue_equip", "pull": "test.blue_equip"},
        },
    }
class ResourceCompilerTests(unittest.TestCase):
    def setUp(self) -> None:
        TEMP_PARENT.mkdir(parents=True, exist_ok=True)

    def test_custom_pack_compiles_all_runtime_assets(self) -> None:
        with tempfile.TemporaryDirectory(dir=TEMP_PARENT) as td:
            t = Path(td)
            base, pack, out = t / "base", t / "pack", t / "out"
            make_base(base)
            make_pack(pack)
            item = make_item()
            generate(base, {"test": pack}, [item], out)

            self.assertEqual(item["pack"], "test")
            self.assertEqual(item["flight"], "test:blue_smoke_flight")
            self.assertEqual(item["smoke_particle"], "test:blue_smoke_smoke")
            self.assertEqual(item["sounds"]["equip"], "test.blue_equip")
            self.assertEqual(item["sounds"]["pull"], "test.blue_equip")
            self.assertEqual(item["display"]["texture"], "textures/test/entity/blue")
            self.assertEqual(item["display"]["model"], {
                "held": "geometry.test.blue", "flight": "geometry.test.blue_flight"})
            self.assertEqual(item["display"]["sounds"], item["sounds"])
            self.assertEqual(item["display"]["animation"], {"profile": "test:blue"})

            bp, rp = out / "behavior_pack", out / "resource_pack"
            self.assertEqual({p.name for p in out.iterdir()}, {"registry.json", "behavior_pack", "resource_pack"})
            bp_item = read_json(bp / "items/test_blue_smoke.json")["minecraft:item"]
            self.assertEqual(bp_item["description"]["identifier"], "test:blue_smoke")
            self.assertEqual(bp_item["components"]["minecraft:max_stack_size"], 12)
            self.assertEqual(bp_item["components"]["minecraft:icon"]["textures"]["default"], "test_blue_icon")
            flight = read_json(bp / "entities/test_blue_smoke_flight.json")["minecraft:entity"]
            self.assertEqual(flight["description"]["identifier"], "test:blue_smoke_flight")
            self.assertIn("test:expire", flight["events"])
            self.assertGreater(flight["components"]["minecraft:timer"]["time"], 10 + 60 + 15)

            attach = read_json(rp / "attachables/test_blue_smoke.json")["minecraft:attachable"]["description"]
            self.assertEqual(attach["identifier"], "test:blue_smoke")
            self.assertEqual(attach["geometry"]["default"], "geometry.test.blue")
            self.assertEqual(attach["textures"]["default"], "textures/test/entity/blue")
            self.assertEqual(attach["scripts"]["animate"][0], {"first": "c.is_first_person"})
            self.assertEqual(attach["scripts"]["animate"][1], {"third": "!c.is_first_person"})
            self.assertIn("bt_pose", attach["scripts"]["pre_animation"][0])
            client = read_json(rp / "entity/test_blue_smoke_flight.entity.json")["minecraft:client_entity"]["description"]
            self.assertEqual(client["identifier"], "test:blue_smoke_flight")
            self.assertEqual(client["geometry"]["default"], "geometry.test.blue_flight")
            self.assertEqual(client["animations"]["flight"], "animation.test.blue.air")
            self.assertIn("flight", client["scripts"]["animate"])

            atlas = read_json(rp / "textures/item_texture.json")["texture_data"]
            self.assertEqual(atlas["test_blue_icon"]["textures"], "textures/test/items/blue_icon")
            self.assertTrue((rp / "textures/test/items/blue_icon.png").is_file())
            self.assertTrue((rp / "models/entity/test_blue.geo.json").is_file())
            self.assertTrue((rp / "animations/test_blue.animation.json").is_file())
            self.assertTrue((rp / "particles/test_spark.particle.json").is_file())
            self.assertTrue((rp / "sounds/test/blue_equip.ogg").is_file())
            self.assertTrue((bp / "recipes/test_blue.json").is_file())

            smoke = read_json(rp / "particles/test_blue_smoke_smoke.particle.json")["particle_effect"]
            self.assertEqual(smoke["description"]["identifier"], "test:blue_smoke_smoke")
            self.assertEqual(
                smoke["description"]["basic_render_parameters"]["texture"],
                "textures/particle/bt_smoke_volume",
            )
            components = smoke["components"]
            self.assertEqual(components["minecraft:emitter_rate_instant"]["num_particles"], 8)
            self.assertEqual(components["minecraft:particle_lifetime_expression"]["max_lifetime"], 0.46)
            self.assertEqual(
                components["minecraft:emitter_shape_sphere"],
                {"radius": 0.9, "direction": "outwards"},
            )
            colour = components["minecraft:particle_appearance_tinting"]["color"]
            self.assertAlmostEqual(colour[0], 0.2627, places=4)
            self.assertAlmostEqual(colour[1], 0.5412, places=4)
            self.assertAlmostEqual(colour[2], 1.0, places=4)
            self.assertIn("0.48 * (", colour[3])
            self.assertIn("variable.particle_age * 12", colour[3])
            self.assertIn("(1 - variable.particle_age / variable.particle_lifetime) * 3", colour[3])

            sound_defs = read_json(rp / "sounds/sound_definitions.json")["sound_definitions"]
            self.assertEqual(sound_defs["test.blue_equip"]["sounds"], ["sounds/test/blue_equip"])
            lang = (rp / "texts/zh_CN.lang").read_text(encoding="utf-8")
            self.assertIn("existing=保留", lang)
            self.assertIn("item.test:blue_smoke.name=蓝色烟雾弹", lang)
            self.assertIn("custom.key=自定义文本", lang)

            arms = read_json(rp / "render_controllers/player_arms.json")["render_controllers"]["x"]
            self.assertIn("'test:blue_smoke'", arms["general"])
            hold = read_json(rp / "animations/hold.animation.json")["animations"]["x"]
            self.assertIn("'test:blue_smoke'", hold["general"])

            registry = read_json(out / "registry.json")
            self.assertEqual(registry["format_version"], 1)
            self.assertEqual(registry["packs"][0]["id"], "test")
            self.assertEqual(registry["items"][0]["sounds"]["equip"], "test.blue_equip")

    def test_explicit_smoke_particle_bypasses_colored_generation(self) -> None:
        for from_display in (False, True):
            with self.subTest(from_display=from_display), tempfile.TemporaryDirectory(dir=TEMP_PARENT) as td:
                t = Path(td)
                base, pack, out = t / "base", t / "pack", t / "out"
                make_base(base)
                make_pack(pack)
                item = make_item()
                if from_display:
                    item["display"]["smoke_particle"] = "spark"
                else:
                    item["effects"]["smoke"]["particle"] = "test:spark"
                generate(base, {"test": pack}, [item], out)
                self.assertEqual(item["smoke_particle"], "test:spark")
                self.assertFalse((out / "resource_pack/particles/test_blue_smoke_smoke.particle.json").exists())
                self.assertTrue((out / "resource_pack/particles/test_spark.particle.json").is_file())

    def test_inherited_base_assets_support_minimal_definition(self) -> None:
        with tempfile.TemporaryDirectory(dir=TEMP_PARENT) as td:
            t = Path(td)
            base, pack, out = t / "base", t / "pack", t / "out"
            make_base(base)
            make_pack(pack)
            item = {
                "id": "test:blue_smoke", "kind": "smoke", "name": "蓝色烟雾弹", "pack": "test",
                "extends": "bedrock_throw:m18_smoke",
                "display": {
                    "icon": "bedrock_throw:icon/m18_smoke",
                    "texture": "bedrock_throw:entity/m18_smoke",
                    "model": {"held": "bedrock_throw:m18_smoke",
                              "flight": "bedrock_throw:m18_flight"},
                    "animation": {"profile": "bedrock_throw:smoke"},
                },
                "effects": {"smoke": {"radius": 6, "color": "#438AFF"}},
            }
            generate(base, {"test": pack}, [item], out)
            self.assertEqual(item["flight"], "test:blue_smoke_flight")
            self.assertEqual(item["sounds"]["equip"], "bedrock_throw.draw_smoke")
            self.assertEqual(item["smoke_particle"], "test:blue_smoke_smoke")
            attach = read_json(out / "resource_pack/attachables/test_blue_smoke.json")["minecraft:attachable"]["description"]
            self.assertEqual(attach["animations"]["first"], "animation.bedrock_throw.hold_first.m18_smoke")

    def test_disabled_default_removes_all_four_and_conditions(self) -> None:
        with tempfile.TemporaryDirectory(dir=TEMP_PARENT) as td:
            t = Path(td)
            base, pack, out = t / "base", t / "pack", t / "out"
            make_base(base)
            make_pack(pack)
            item = make_item()
            item["id"] = "test:blue_bottle"
            item["flight"] = "test:blue_bottle_flight"
            item["kind"] = "bottle"
            item["display"] = {"icon": "bedrock_throw_molotov",
                               "texture": "textures/entity/bedrock_throw/molotov_default",
                               "model": {"held": "geometry.bedrock_throw.molotov",
                                         "flight": "geometry.bedrock_throw.molotov_flight"},
                               "animation": {"profile": "bottle"}}
            generate(base, {"test": pack}, [item], out)
            bp, rp = out / "behavior_pack", out / "resource_pack"
            for key, flight in (("m67_frag", "m67_flight"), ("m18_smoke", "m18_flight"),
                                ("m84_flash", "m84_flight"), ("molotov", "molotov_flight")):
                self.assertFalse((bp / f"items/{key}.json").exists())
                self.assertFalse((bp / f"recipes/{key}.json").exists())
                self.assertFalse((bp / f"entities/{flight}.json").exists())
                self.assertFalse((rp / f"attachables/bedrock_throw_{key}.json").exists())
                self.assertFalse((rp / f"entity/{flight}.entity.json").exists())
            arms = read_json(rp / "render_controllers/player_arms.json")["render_controllers"]["x"]
            self.assertNotIn("bedrock_throw:m67_frag", arms["general"])
            for path, kind in (("attachables/test_blue_bottle.json", "attachable"),
                               ("entity/test_blue_bottle_flight.entity.json", "client_entity")):
                materials = read_json(rp / path)["minecraft:" + kind]["description"]["materials"]
                self.assertEqual(materials, {"default": "entity_alphatest", "glass": "entity_alphablend",
                                             "light": "entity_emissive_alpha"})
            self.assertIn("'test:blue_bottle'", arms["general"])
            self.assertIn("'test:blue_bottle'", arms["bottle"])
            self.assertNotIn("bedrock_throw:molotov'", arms["bottle"])
            hold = read_json(rp / "animations/hold.animation.json")["animations"]["x"]
            self.assertIn("'test:blue_bottle'", hold["bottle"])
            self.assertNotIn("bedrock_throw:m18_smoke", hold["general"])
            registry = read_json(out / "registry.json")
            self.assertEqual([x["id"] for x in registry["items"]], ["test:blue_bottle"])

    def test_disabled_default_with_no_items_clears_conditions_and_atlas(self) -> None:
        with tempfile.TemporaryDirectory(dir=TEMP_PARENT) as td:
            t = Path(td)
            base, pack, out = t / "base", t / "pack", t / "out"
            make_base(base)
            make_pack(pack)
            generate(base, {"test": pack}, [], out)
            rp = out / "resource_pack"
            arms = read_json(rp / "render_controllers/player_arms.json")["render_controllers"]["x"]
            self.assertEqual(arms, {"general": "0", "bottle": "0"})
            atlas = read_json(rp / "textures/item_texture.json")["texture_data"]
            self.assertEqual(atlas, {})


    def test_default_pack_definitions_stay_kind_scoped(self) -> None:
        from tools.btpack.fields import RULES
        expected = {
            "m67_frag": ("M67", {"damage", "explosion", "knockback", "particle", "sound"}, 0),
            "m18_smoke": ("M18", {"smoke", "particle", "sound"}, 10),
            "m84_flash": ("M84", {"flash", "tinnitus", "particle", "sound"}, 20),
            "molotov": ("Molotov", {"damage", "explosion", "fire_area", "particle", "sound", "light"}, 30),
        }
        from tools.btpack.fields import RULES_BY_KEY
        perception_keys = {row[0] for row in RULES if row[1] == "Perception"}
        for key, (page, effects, order) in expected.items():
            data = read_json(ROOT / f"packs/default/data/bedrock_throw/throwables/{key}.json")
            self.assertNotIn("defaults", data)
            mapped = {"M18": {"smokeFollow", "smokeRetain", "smokeEmitter", "smokeResidual"},
                      "Molotov": {"ceilingFire", "ceilingLight", "ceilingLife", "ceilingRadius"}}
            declared = set(data["rules"])
            self.assertTrue(all(RULES_BY_KEY[name][1] in {page, "Perception"} for name in declared))
            self.assertEqual(declared - perception_keys,
                             {row[0] for row in RULES if row[1] == page} - mapped.get(page, set()))
            if key == "m18_smoke":
                self.assertEqual(declared & perception_keys, perception_keys)
            else:
                self.assertFalse(declared & perception_keys)
            modules = {name: True for name in effects}
            if key == "m18_smoke":
                modules["smoke"] = {"releaseMode": "follow_projectile", "emitter": True,
                                    "retainModel": True, "residualTime": 3}
            if key == "molotov":
                modules["fire_area"] = {"ceilingFire": True, "ceilingLight": True, "ceilingLife": 4, "ceilingRadius": 2}
                modules["light"] = {"low": 10, "level": 15, "flight": 15}
            self.assertEqual(data["effects"], modules)
            self.assertEqual(data["menu"], {"order": order})

    def test_example_palettes_preserve_metal_alpha_and_recipe(self) -> None:
        import colorsys
        import hashlib
        import math
        import statistics
        from PIL import Image

        recipe = read_json(ROOT / "examples/packs/test/data/test/recipes/blue_smoke.json")["minecraft:recipe_shapeless"]
        self.assertEqual(recipe["description"]["identifier"], "test:blue_smoke")
        self.assertEqual(recipe["unlock"], [{"item": "bedrock_throw:m18_smoke"}])
        self.assertEqual(recipe["ingredients"], [
            {"item": "bedrock_throw:m18_smoke"},
            {"item": "minecraft:blue_dye"},
        ])
        self.assertEqual(recipe["result"], {"item": "test:blue_smoke", "count": 1})

        readme = (ROOT / "examples/packs/README.md").read_text(encoding="utf-8")
        for phrase in ("bedrock_throw:m18_smoke", "minecraft:blue_dye",
                       "钴蓝主体/浅蓝识别带", "靛紫主体/青绿识别带"):
            self.assertIn(phrase, readme)

        sources = {
            "icon": ROOT / "resource_pack/textures/items/bedrock_throw/m18_smoke.png",
            "skin": ROOT / "resource_pack/textures/entity/bedrock_throw/m18_smoke_default.png",
        }
        outputs = {
            "blue_icon": ROOT / "examples/packs/test/assets/test/textures/items/blue_smoke.png",
            "blue_skin": ROOT / "examples/packs/test/assets/test/textures/entity/blue_smoke.png",
            "teal_icon": ROOT / "examples/packs/resource_override/assets/resource_override/textures/items/blue_alt.png",
            "teal_skin": ROOT / "examples/packs/resource_override/assets/resource_override/textures/entity/blue_alt.png",
        }
        digest = lambda path: hashlib.sha256(path.read_bytes()).hexdigest()
        source_hashes = {digest(path) for path in sources.values()}
        output_hashes = [digest(path) for path in outputs.values()]
        self.assertEqual(len(set(output_hashes)), 4)
        self.assertTrue(set(output_hashes).isdisjoint(source_hashes))

        original = {kind: Image.open(path).convert("RGBA") for kind, path in sources.items()}

        def hsv(rgb):
            return colorsys.rgb_to_hsv(*(channel / 255.0 for channel in rgb))

        def painted(rgb):
            return max(rgb) - min(rgb) >= 6 and 45.0 <= hsv(rgb)[0] * 360.0 <= 95.0

        def summarize(image, y0, y1, source, keep=None):
            hues, sats, vals, colours, src_luma, out_luma = [], [], [], set(), [], []
            for y in range(y0, y1):
                for x in range(image.width):
                    rgb = image.getpixel((x, y))[:3]
                    src_rgb = source.getpixel((x, y))[:3]
                    if keep is not None and not keep(src_rgb):
                        continue
                    h, s, v = hsv(rgb)
                    hues.append(h * 360.0)
                    sats.append(s)
                    vals.append(v)
                    colours.add(rgb)
                    src_luma.append(sum(src_rgb))
                    out_luma.append(sum(rgb))
            sm = sum(src_luma) / len(src_luma)
            om = sum(out_luma) / len(out_luma)
            cov = sum((a - sm) * (b - om) for a, b in zip(src_luma, out_luma))
            corr = cov / math.sqrt(sum((a - sm) ** 2 for a in src_luma) *
                                    sum((b - om) ** 2 for b in out_luma))
            return {"hue_med": statistics.median(hues), "hue_min": min(hues), "hue_max": max(hues),
                    "sat_med": statistics.median(sats), "val_med": statistics.median(vals),
                    "val_min": min(vals), "val_max": max(vals), "unique": len(colours), "corr": corr}

        summary = {}
        for name, path in outputs.items():
            image = Image.open(path).convert("RGBA")
            kind = "icon" if name.endswith("icon") else "skin"
            source = original[kind]
            self.assertEqual(image.size, (64, 64))
            self.assertEqual(image.getchannel("A").tobytes(), source.getchannel("A").tobytes())
            if kind == "icon":
                unchanged = 0
                for y in range(64):
                    for x in range(64):
                        src = source.getpixel((x, y))
                        dst = image.getpixel((x, y))
                        if src[3] == 255 and not painted(src[:3]):
                            self.assertEqual(dst, src)
                            unchanged += 1
                self.assertEqual(unchanged, 371)
                summary[name] = {
                    "body": summarize(image, 0, 64, source, lambda rgb: painted(rgb) and hsv(rgb)[0] * 360.0 >= 60.0),
                    "band": summarize(image, 0, 64, source, lambda rgb: painted(rgb) and hsv(rgb)[0] * 360.0 < 60.0),
                }
            else:
                self.assertEqual(image.crop((0, 32, 64, 64)).tobytes(),
                                 source.crop((0, 32, 64, 64)).tobytes())
                summary[name] = {"body": summarize(image, 0, 16, source),
                                 "band": summarize(image, 16, 32, source)}
            for region in summary[name].values():
                self.assertGreater(region["unique"], 30)
                self.assertGreater(region["val_max"] - region["val_min"], 0.30)
                self.assertGreater(region["corr"], 0.95)

        blue_icon = summary["blue_icon"]
        self.assertTrue(210 <= blue_icon["body"]["hue_min"] and blue_icon["body"]["hue_max"] <= 225)
        self.assertTrue(190 <= blue_icon["band"]["hue_min"] and blue_icon["band"]["hue_max"] <= 210)
        self.assertGreaterEqual(blue_icon["body"]["sat_med"], 0.65)
        self.assertGreaterEqual(blue_icon["band"]["val_med"], 0.75)
        self.assertGreaterEqual(summary["blue_skin"]["body"]["val_med"], 0.55)
        self.assertGreaterEqual(summary["blue_skin"]["band"]["val_med"], 0.65)

        teal_icon = summary["teal_icon"]
        self.assertTrue(270 <= teal_icon["body"]["hue_min"] and teal_icon["body"]["hue_max"] <= 295)
        self.assertTrue(165 <= teal_icon["band"]["hue_min"] and teal_icon["band"]["hue_max"] <= 180)
        self.assertGreaterEqual(teal_icon["body"]["sat_med"], 0.60)
        self.assertGreaterEqual(teal_icon["band"]["val_med"], 0.80)

        for pack in ("blue", "teal"):
            for part in ("body", "band"):
                self.assertLess(abs(summary[f"{pack}_icon"][part]["hue_med"] -
                                    summary[f"{pack}_skin"][part]["hue_med"]), 6.0)
        self.assertGreater(abs(blue_icon["body"]["hue_med"] - teal_icon["body"]["hue_med"]), 40.0)
        self.assertGreater(abs(blue_icon["band"]["hue_med"] - teal_icon["band"]["hue_med"]), 20.0)

    def test_invalid_inputs_raise_without_registry(self) -> None:
        with tempfile.TemporaryDirectory(dir=TEMP_PARENT) as td:
            t = Path(td)
            base, pack, out = t / "base", t / "pack", t / "out"
            make_base(base)
            make_pack(pack)
            bad = make_item()
            bad["effects"]["smoke"]["color"] = "blue"
            with self.assertRaises(PackError):
                generate(base, {"test": pack}, [bad], out)
            self.assertFalse((out / "registry.json").exists())
            with self.assertRaises(PackError):
                generate(base, {"test": pack}, [{"id": "Bad ID", "kind": "smoke"}], t / "out2")
            self.assertFalse((t / "out2/registry.json").exists())

    def test_output_is_deterministic(self) -> None:
        with tempfile.TemporaryDirectory(dir=TEMP_PARENT) as td:
            t = Path(td)
            base, pack = t / "base", t / "pack"
            make_base(base)
            make_pack(pack)
            out1, out2 = t / "out1", t / "out2"
            generate(base, {"test": pack}, [make_item()], out1)
            generate(base, {"test": pack}, [make_item()], out2)
            files1 = {p.relative_to(out1).as_posix(): p.read_bytes() for p in out1.rglob("*") if p.is_file()}
            files2 = {p.relative_to(out2).as_posix(): p.read_bytes() for p in out2.rglob("*") if p.is_file()}
            self.assertEqual(files1, files2)


if __name__ == "__main__":
    unittest.main()
