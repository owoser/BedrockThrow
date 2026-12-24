# SPDX-License-Identifier: GPL-3.0-only
"""Check the emitted Bedrock assets and actual overlap, not just generator parameters."""
import json
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

from PIL import Image

ROOT = Path(__file__).resolve().parents[1]
RP = ROOT / "resource_pack"
SURFACES = {"pool": "xz", "ceiling_film": "xz", "wall_x": "yz", "wall_z": "xy"}


def components(name):
    path = RP / f"particles/{name}.particle.json"
    return json.loads(path.read_text(encoding="utf8"))["particle_effect"]["components"]


def frames(name):
    path = RP / f"particles/{name}.particle.json"
    effect = json.loads(path.read_text(encoding="utf8"))["particle_effect"]
    texture = effect["description"]["basic_render_parameters"]["texture"]
    with Image.open(RP / (texture + ".png")) as image:
        assert image.mode == "RGBA" and image.size == (512, 32)
        return [image.crop((x, 0, x+32, 32)) for x in range(0, 512, 32)]


class FireArtTest(unittest.TestCase):
    def test_support_planes_and_renewal(self):
        for name, plane in SURFACES.items():
            parts = components(name)
            billboard = parts["minecraft:particle_appearance_billboard"]
            self.assertEqual(billboard["facing_camera_mode"], "emitter_transform_" + plane)
            self.assertEqual(billboard["size"], [.5, .5])
            self.assertEqual(billboard["uv"]["flipbook"]["max_frame"], 16)
            self.assertGreater(parts["minecraft:particle_lifetime_expression"]["max_lifetime"], 10/20)
            self.assertEqual(parts["minecraft:emitter_rate_instant"]["num_particles"], 1)
        for name in ("ceiling_film", "ceiling_tongue"):
            self.assertLess(components(name)["minecraft:emitter_shape_point"]["offset"][1], 0)

    def test_animated_silhouette_and_transparency(self):
        for name in (*SURFACES, "flame", "flame_alt", "ceiling_tongue"):
            strip = frames(name)
            self.assertEqual(len({im.tobytes() for im in strip}), 16)
            for im in strip:
                if name in SURFACES:
                    self.assertEqual(im.getpixel((0, 0))[3], 0)
                pixels = [im.getpixel((x, y)) for y in range(32) for x in range(32)]
                self.assertTrue(all(a or not (r or g or b) for r, g, b, a in pixels))
                self.assertTrue(any(r > 245 and g > 180 and a > 120 for r, g, b, a in pixels))

    def test_roots_overlap_even_at_different_animation_phases(self):
        # An edge patch sits halfway between the two roots. Check all 256
        # relative phases on both ground axes and along each vertical stream.
        for name in ("pool", "ceiling_film", "wall_z"):
            masks = [im.getchannel("A") for im in frames(name)]
            for vertical in ([True] if name == "wall_z" else [False, True]):
                for a in masks:
                    for b in masks:
                        for i in range(16, 33):
                            x, y = (16, i) if vertical else (i, 16)
                            main = a.getpixel((x, y)) if i < 32 else 0
                            link = b.getpixel((x, y-16) if vertical else (x-16, y))
                            self.assertGreater(max(main, link), 40, (name, i))

    def test_regenerate_in_isolation(self):
        with tempfile.TemporaryDirectory() as location:
            out = Path(location)
            (out / "textures/particle").mkdir(parents=True)
            (out / "particles").mkdir()
            subprocess.run([sys.executable, "-B", "-c",
                            "import fire_art, ceiling_art, pathlib, sys\n"
                            "fire_art.ROOT = ceiling_art.ROOT = pathlib.Path(sys.argv[1])\n"
                            "fire_art.build()\nceiling_art.build()", str(out)],
                           cwd=ROOT / "scripts", check=True)
            files = {p.relative_to(out) for p in out.rglob("*") if p.is_file()}
            self.assertTrue(all(Path(f"particles/{s}.particle.json") in files for s in SURFACES))
            for path in files:
                if path.suffix == ".png":
                    with Image.open(out/path) as got, Image.open(RP/path) as expected:
                        self.assertEqual((got.size, got.tobytes()), (expected.size, expected.tobytes()), str(path))
                else:
                    self.assertEqual((out/path).read_bytes(), (RP/path).read_bytes(), str(path))


if __name__ == "__main__":
    unittest.main()
