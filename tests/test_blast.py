# SPDX-License-Identifier: GPL-3.0-only
"""Verify blast protocol/layout, server/client contract and original pixel assets."""
from __future__ import annotations

import importlib.util
import json
from pathlib import Path
import re
import tempfile
import unittest
from PIL import Image

ROOT = Path(__file__).resolve().parents[1]
RP = ROOT / "resource_pack"
TEMP_PARENT = ROOT / "build/v31/blast"

EXPECTED = {
    "blast_core": dict(texture="bt_blast_core", frames=4, fps=50, life=.08, mode="lookat_xyz"),
    "blast_fireball": dict(texture="bt_blast_fireball", frames=6, fps=24, life=.25, mode="lookat_y"),
    "blast_wave_ground": dict(texture="bt_blast_wave", frames=7, fps=20, life=.35,
                              mode="emitter_transform_xz"),
    "blast_wave_air": dict(texture="bt_blast_wave_air", frames=7, fps=20, life=.35,
                           mode="lookat_xyz"),
    "blast_debris": dict(texture="bt_blast_debris", frames=16, fps=20, life=.8, mode="lookat_xyz"),
    "blast_dust": dict(texture="bt_blast_dust", frames=16, fps=20, life=.8, mode="lookat_y"),
    "blast_ember": dict(texture="bt_blast_ember", frames=8, fps=20, life=.4, mode="lookat_xyz"),
    "blast_smoke": dict(texture="bt_blast_smoke", frames=24, fps=10, life=2.4, mode="lookat_y"),
    "blast_splash": dict(texture="bt_blast_splash", frames=13, fps=20, life=.65, mode="lookat_y"),
    "blast_bubble": dict(texture="bt_blast_bubble", frames=18, fps=20, life=.9, mode="lookat_xyz"),
    "blast_foam": dict(texture="bt_blast_foam", frames=24, fps=10, life=2.4, mode="lookat_y"),
}
ALLOWED_COMPONENTS = {
    "minecraft:emitter_rate_instant",
    "minecraft:emitter_lifetime_once",
    "minecraft:particle_lifetime_expression",
    "minecraft:particle_appearance_billboard",
    "minecraft:particle_appearance_tinting",
    "minecraft:emitter_shape_point",
    "minecraft:emitter_shape_sphere",
    "minecraft:particle_initial_speed",
    "minecraft:particle_motion_dynamic",
}


def read_json(path: Path):
    return json.loads(path.read_text(encoding="utf-8"))


def raw_pixels(image: Image.Image):
    image = image.convert("RGBA")
    raw = image.tobytes()
    return [tuple(raw[i:i + 4]) for i in range(0, len(raw), 4)]


def frame_stats(image: Image.Image, frame: int, frames: int):
    crop = image.convert("RGBA").crop((frame * 32, 0, (frame + 1) * 32, 32))
    pixels = raw_pixels(crop)
    return pixels, sum(1 for p in pixels if p[3] > 0), sum(p[3] for p in pixels)


class BlastSourceContractTests(unittest.TestCase):
    def test_protocol_layout_has_explicit_zeroed_tail(self) -> None:
        source = (ROOT / "src-common/protocol/Blast.h").read_text(encoding="utf-8")
        for token in (
            'CustomPacketId = "bedrock_throw:blast/" BT_VERSION',
            "PacketVersion = 1",
            "PacketSide::Client",
            "Optional = true",
            "uint32_t session = 0;",
            "int32_t dimension = 0;",
            "float x = 0, y = 0, z = 0;",
            "BlastSurface surface = BlastSurface::Ground;",
            "std::array<uint8_t, 3> reserved{};",
            "static_assert(sizeof(Data) == 24);",
            "static_assert(offsetof(Data, reserved) == 21);",
            "std::is_trivially_copyable_v<Data>",
            "out.write(reinterpret_cast<char const*>(&data), sizeof(data));",
            "return in.read(&data, sizeof(data));",
        ):
            self.assertIn(token, source)

    def test_server_emit_is_visual_only_and_filtered(self) -> None:
        header = (ROOT / "src-runtime/Blast.h").read_text(encoding="utf-8")
        self.assertIn("void emit(Level& level, Dimension& dim, Vec3 const& pos, std::uint64_t scopeId);", header)
        source = (ROOT / "src-runtime/Blast.cpp").read_text(encoding="utf-8")
        for token in (
            "level.isClientSide()",
            "level.forEachPlayer",
            "player.getDimensionId()",
            "scope::of(player.getOrCreateUniqueID().rawID) != scopeId",
            "panel::sessionOf(player)",
            "SendRadius = 64.f",
            "packet.data.session = session;",
            "packet.sendTo(player);",
            "packet.data.surface = surfaceAt(region, pos)",
            "getLiquidBlock",
            "minecraft:water",
            "minecraft:flowing_water",
            "isSolidBlockingBlock",
            "BlastSurface::Ground",
            "BlastSurface::Air",
            "BlastSurface::Water",
        ):
            self.assertIn(token, source)
        self.assertIsNone(re.search(r"\b(?:hurt|damage|setOnFire|explode|knockback|spawnParticleEffect)\s*\(", source))

    def test_client_view_contract_and_switches(self) -> None:
        header = (ROOT / "src-client/core/BlastView.h").read_text(encoding="utf-8")
        self.assertIn(
            "void tick(Level& level, uint32_t session, unsigned prefs, "
            "std::vector<bt::fireview::Lamp>& movingLamps);",
            header,
        )
        self.assertIn("void clear();", header)
        for token in (
            "coreLife = .08f", "fireballLife = .25f", "waveLife = .35f",
            "debrisLife = .8f", "dustLife = .8f", "smokeLife = 2.4f",
            "lightLevel = 15", "visual::quality", "visual::lod", "effectiveQuality",
        ):
            self.assertIn(token, header)
        source = (ROOT / "src-client/core/BlastView.cpp").read_text(encoding="utf-8")
        for name in EXPECTED:
            self.assertIn(f'"bedrock_throw:{name}"', source)
        for token in (
            "movingLamps.push_back", "visual::light", "visual::sparks", "visual::smoke",
            "effectiveQuality(prefs, distance2)", "addParticleEffect", "maxPending",
            "maxActive", "particleBudget", "void clear()",
        ):
            self.assertIn(token, source)
        self.assertNotIn("spawnParticleEffect", source)


class BlastAssetTests(unittest.TestCase):
    def test_particle_json_timing_orientation_and_transparency(self) -> None:
        for name, spec in EXPECTED.items():
            with self.subTest(name=name):
                path = RP / f"particles/{name}.particle.json"
                self.assertTrue(path.is_file(), path)
                text = path.read_text(encoding="utf-8")
                self.assertNotIn("http://", text)
                self.assertNotIn("https://", text)
                self.assertNotIn("data:", text)
                doc = read_json(path)
                self.assertEqual(doc["format_version"], "1.10.0")
                effect = doc["particle_effect"]
                desc = effect["description"]
                self.assertEqual(desc["identifier"], "bedrock_throw:" + name)
                render = desc["basic_render_parameters"]
                self.assertEqual(render["material"], "particles_blend")
                self.assertEqual(render["texture"], "textures/particle/" + spec["texture"])
                self.assertTrue((RP / (render["texture"] + ".png")).is_file())
                parts = effect["components"]
                self.assertLessEqual(set(parts), ALLOWED_COMPONENTS)
                self.assertEqual(parts["minecraft:emitter_lifetime_once"]["active_time"], .05)
                self.assertEqual(parts["minecraft:particle_lifetime_expression"]["max_lifetime"], spec["life"])
                billboard = parts["minecraft:particle_appearance_billboard"]
                self.assertEqual(billboard["facing_camera_mode"], spec["mode"])
                self.assertEqual(len(billboard["size"]), 2)
                for entry in billboard["size"]:
                    self.assertTrue(isinstance(entry, (int, float)) or
                                    (isinstance(entry, str) and "variable.particle_age" in entry))
                uv = billboard["uv"]
                self.assertEqual(uv["texture_width"], spec["frames"] * 32)
                self.assertEqual(uv["texture_height"], 32)
                flip = uv["flipbook"]
                self.assertEqual(flip["base_UV"], [0, 0])
                self.assertEqual(flip["size_UV"], [32, 32])
                self.assertEqual(flip["step_UV"], [32, 0])
                self.assertEqual(flip["frames_per_second"], spec["fps"])
                self.assertEqual(flip["max_frame"], spec["frames"])
                self.assertIs(flip["loop"], False)
                self.assertAlmostEqual(spec["frames"] / spec["fps"], spec["life"], places=9)
                tint = parts["minecraft:particle_appearance_tinting"]["color"]
                self.assertEqual(tint[:3], [1, 1, 1])
                alpha = tint[3]
                self.assertIn("variable.particle_age / variable.particle_lifetime", alpha)
                self.assertNotIn(";", alpha)
                self.assertEqual(alpha.count("("), alpha.count(")"))
                self.assertTrue(alpha.startswith("(") or alpha.startswith("math.min("))
                shapes = [k for k in parts if k.startswith("minecraft:emitter_shape_")]
                self.assertEqual(len(shapes), 1)
                shape = parts[shapes[0]]
                self.assertEqual(len(shape["offset"]), 3)
                if shapes[0].endswith("_sphere"):
                    self.assertEqual(shape["direction"], "outwards")
                    self.assertGreater(shape["radius"], 0)
                else:
                    self.assertEqual(shape["direction"], [0, 1, 0])
                motion = parts.get("minecraft:particle_motion_dynamic")
                if motion is not None:
                    self.assertEqual(set(motion), {"linear_acceleration"})
                    self.assertEqual(len(motion["linear_acceleration"]), 3)

        self.assertEqual(read_json(RP / "particles/blast_core.particle.json")
                         ["particle_effect"]["components"]["minecraft:particle_lifetime_expression"]["max_lifetime"], .08)
        self.assertEqual(read_json(RP / "particles/blast_fireball.particle.json")
                         ["particle_effect"]["components"]["minecraft:particle_lifetime_expression"]["max_lifetime"], .25)
        self.assertEqual(read_json(RP / "particles/blast_wave_ground.particle.json")
                         ["particle_effect"]["components"]["minecraft:particle_lifetime_expression"]["max_lifetime"], .35)
        debris_life = read_json(RP / "particles/blast_debris.particle.json")["particle_effect"]["components"][
            "minecraft:particle_lifetime_expression"]["max_lifetime"]
        dust_life = read_json(RP / "particles/blast_dust.particle.json")["particle_effect"]["components"][
            "minecraft:particle_lifetime_expression"]["max_lifetime"]
        smoke_life = read_json(RP / "particles/blast_smoke.particle.json")["particle_effect"]["components"][
            "minecraft:particle_lifetime_expression"]["max_lifetime"]
        foam_life = read_json(RP / "particles/blast_foam.particle.json")["particle_effect"]["components"][
            "minecraft:particle_lifetime_expression"]["max_lifetime"]
        self.assertEqual(debris_life, .8)
        self.assertEqual(dust_life, .8)
        self.assertTrue(2 <= smoke_life <= 3)
        self.assertTrue(2 <= foam_life <= 3)

    def test_pixel_textures_are_original_transparent_and_animated(self) -> None:
        for name, spec in EXPECTED.items():
            with self.subTest(name=name):
                with Image.open(RP / f"textures/particle/{spec['texture']}.png") as image:
                    self.assertEqual(image.mode, "RGBA")
                    self.assertEqual(image.size, (spec["frames"] * 32, 32))
                    pixels = raw_pixels(image)
                    self.assertTrue(all(p[:3] == (0, 0, 0) for p in pixels if p[3] == 0))
                    visible = [p for p in pixels if p[3] > 0]
                    self.assertTrue(visible)
                    self.assertGreaterEqual(max(p[3] for p in visible), 160)
                    distinct = [raw_pixels(image.crop((f * 32, 0, (f + 1) * 32, 32))) for f in range(spec["frames"])]
                    self.assertTrue(all(any(p[3] > 0 for p in frame) for frame in distinct))
                    self.assertTrue(any(a != b for a, b in zip(distinct, distinct[1:])))

                    avg = tuple(sum(p[i] for p in visible) / len(visible) for i in range(3))
                    if name == "blast_core":
                        self.assertTrue(any(p[0] >= 245 and p[1] >= 220 and p[2] >= 100 for p in visible))
                    elif name == "blast_fireball":
                        self.assertGreater(avg[0], avg[1])
                        self.assertGreater(avg[1], avg[2])
                        self.assertTrue(any(p[0] >= 230 and p[1] >= 160 for p in visible))
                    elif name in ("blast_wave_ground", "blast_wave_air"):
                        center = image.getpixel((2 * 32 + 16, 16))
                        self.assertEqual(center, (0, 0, 0, 0))
                        if name == "blast_wave_ground":
                            self.assertGreater(avg[0], avg[2] + 20)
                        else:
                            self.assertGreater(avg[2], avg[0])
                    elif name == "blast_debris":
                        self.assertTrue(any(max(p[:3]) < 95 for p in visible))
                        self.assertTrue(any(p[0] > 155 for p in visible))
                    elif name == "blast_dust":
                        self.assertGreater(avg[0], avg[2] + 15)
                        _, _, first_sum = frame_stats(image, 0, spec["frames"])
                        _, _, last_sum = frame_stats(image, spec["frames"] - 1, spec["frames"])
                        self.assertGreater(first_sum, last_sum)
                    elif name == "blast_ember":
                        self.assertGreater(avg[0], avg[1])
                        self.assertGreater(avg[1], avg[2])
                        self.assertLess(len(visible) / len(pixels), .25)
                    elif name == "blast_smoke":
                        self.assertLess(abs(avg[0] - avg[2]), 25)
                        _, _, first_sum = frame_stats(image, 0, spec["frames"])
                        _, _, last_sum = frame_stats(image, spec["frames"] - 1, spec["frames"])
                        self.assertGreater(first_sum, last_sum)
                        self.assertGreater(last_sum, 0)
                    elif name in ("blast_splash", "blast_bubble", "blast_foam"):
                        self.assertGreater(sum(1 for p in visible if p[2] > p[0]) / len(visible), .7)
                        self.assertTrue(any(p[0] >= 190 and p[1] >= 230 and p[2] >= 245 for p in visible))
                        if name == "blast_foam":
                            _, _, first_sum = frame_stats(image, 0, spec["frames"])
                            _, _, last_sum = frame_stats(image, spec["frames"] - 1, spec["frames"])
                            self.assertGreater(first_sum, last_sum)
                            self.assertGreater(last_sum, 0)

    def test_generator_reproduces_committed_assets_without_external_inputs(self) -> None:
        script = ROOT / "scripts/blast_art.py"
        script_text = script.read_text(encoding="utf-8")
        self.assertNotIn("Image.open", script_text)
        self.assertNotIn("http://", script_text)
        self.assertNotIn("https://", script_text)
        spec = importlib.util.spec_from_file_location("blast_art_verify", script)
        module = importlib.util.module_from_spec(spec)
        self.assertIsNotNone(spec.loader)
        spec.loader.exec_module(module)

        TEMP_PARENT.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(dir=TEMP_PARENT, prefix="art-verify-") as temp:
            output = Path(temp) / "resource_pack"
            module.build(output)
            expected_files = set()
            for name, meta in EXPECTED.items():
                expected_files.add(f"particles/{name}.particle.json")
                expected_files.add(f"textures/particle/{meta['texture']}.png")
            actual_files = {p.relative_to(output).as_posix() for p in output.rglob("*") if p.is_file()}
            self.assertEqual(actual_files, expected_files)
            for name, meta in EXPECTED.items():
                generated_json = output / f"particles/{name}.particle.json"
                committed_json = RP / generated_json.relative_to(output)
                self.assertEqual(generated_json.read_text(encoding="utf-8"),
                                 committed_json.read_text(encoding="utf-8"))
                generated_png = output / f"textures/particle/{meta['texture']}.png"
                committed_png = RP / generated_png.relative_to(output)
                with Image.open(generated_png) as a, Image.open(committed_png) as b:
                    self.assertEqual(a.size, b.size)
                    self.assertEqual(a.convert("RGBA").tobytes(), b.convert("RGBA").tobytes())


if __name__ == "__main__":
    unittest.main(verbosity=2)
