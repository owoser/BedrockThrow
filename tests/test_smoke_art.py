# SPDX-License-Identifier: GPL-3.0-only
"""Rebuild the smoke pack and validate the assets selected by SmokeView."""
import json
from pathlib import Path
import re
import subprocess
import sys
import tempfile
import unittest

from PIL import Image

ROOT = Path(__file__).resolve().parents[1]
RP = ROOT / "resource_pack"
TEXTURES = {"cloud": "volume", "root": "volume", "inner": "volume", "edge": "crown",
            "thin": "volume", "wisp": "wisp", "vortex": "vortex"}
COLORS = ("white", "red", "green", "purple")


class SmokeArtTest(unittest.TestCase):
    def test_rebuild(self):
        scratch = ROOT / "build/smoke-art-test"
        scratch.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(dir=scratch) as folder:
            cmd = "from scripts.smoke_art import build; import sys; build(sys.argv[1])"
            subprocess.run([sys.executable, "-B", "-c", cmd, folder], cwd=ROOT, check=True)
            generated = {p.relative_to(folder) for p in Path(folder).rglob("*") if p.is_file()}
            # Single-suffix legacy effects belong to the fallback resource set.
            shipped = {p.relative_to(RP) for pattern in ("particles/smoke_*_*.particle.json",
                                                         "textures/particle/bt_smoke*.png")
                       for p in RP.glob(pattern)}
            self.assertEqual(len(generated), 32)
            self.assertEqual(generated, shipped)
            for path in generated:
                self.assertEqual((Path(folder) / path).read_bytes(), (RP / path).read_bytes(), str(path))

    def test_forms_and_fade(self):
        view = (ROOT / "src-client/core/SmokeView.cpp").read_text(encoding="utf8")
        identifiers = set(re.findall(r'"(bedrock_throw:smoke_\w+)"', view))
        self.assertEqual(len(identifiers), 28)
        for family, texture in TEXTURES.items():
            tints = set()
            for tint in COLORS:
                name = f"smoke_{family}_{tint}"
                data = json.loads((RP / f"particles/{name}.particle.json").read_text(encoding="utf8"))
                effect = data["particle_effect"]
                desc = effect["description"]
                self.assertEqual(desc["identifier"], "bedrock_throw:" + name)
                self.assertIn(desc["identifier"], identifiers)
                params = desc["basic_render_parameters"]
                self.assertEqual(params["texture"], "textures/particle/bt_smoke_" + texture)
                self.assertEqual(params["material"], "particles_blend")
                comp = effect["components"]
                self.assertEqual(comp["minecraft:emitter_rate_instant"]["num_particles"], 1)
                life = comp["minecraft:particle_lifetime_expression"]["max_lifetime"]
                self.assertTrue(0 < life <= 0.25)
                if family == "vortex":
                    self.assertLess(life, 0.2)
                if family != "root":
                    self.assertNotIn("minecraft:particle_motion_collision", comp)
                color = comp["minecraft:particle_appearance_tinting"]["color"]
                self.assertIn("1 - variable.particle_age / variable.particle_lifetime", color[3])
                tints.add(tuple(color[:3]))
            self.assertEqual(len(tints), 4)

    def test_soft_masks(self):
        masks = set()
        for tex in set(TEXTURES.values()):
            with Image.open(RP / f"textures/particle/bt_smoke_{tex}.png") as im:
                self.assertEqual((im.mode, im.size), ("RGBA", (32, 32)))
                alpha = im.getchannel("A")
                masks.add(alpha.tobytes())
                self.assertTrue(64 < alpha.getextrema()[1] < 230)
                x0, y0, x1, y1 = alpha.getbbox()
                self.assertTrue(x0 > 0 and y0 > 0 and x1 < 32 and y1 < 32)
                self.assertLess(sum(alpha.histogram()[17:]), 32 * 32 * .72)
                r, g, b, _ = im.split()
                self.assertEqual(r.tobytes(), g.tobytes())
                self.assertEqual(r.tobytes(), b.tobytes())
                if tex == "vortex":
                    # A diffuse core, no bright ring with a transparent middle.
                    self.assertGreater(alpha.getpixel((16, 16)), .65 * alpha.getextrema()[1])
                    self.assertLess(r.getextrema()[1], 220)
                    self.assertLess(max(abs(alpha.getpixel((x, y)) - alpha.getpixel((x + 1, y)))
                                        for y in range(32) for x in range(31)), 65)
        self.assertEqual(len(masks), 4)


if __name__ == "__main__":
    unittest.main()
