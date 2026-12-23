# SPDX-License-Identifier: GPL-3.0-only
"""Exercise the actual JSON and audio paths printed in the developer tutorial."""
import json
from pathlib import Path
import re
import shutil
import tempfile
import unittest

from tools.btpack.compiler import compile_project

ROOT = Path(__file__).resolve().parents[1]


class PackTutorialTest(unittest.TestCase):
    def test_resource_examples_compile(self):
        page = (ROOT / "website/development/resources.md").read_text(encoding="utf8")
        with tempfile.TemporaryDirectory() as tmp:
            mod = Path(tmp)
            for src in ("packs/default", "examples/packs/test"):
                shutil.copytree(ROOT / src, mod / "packs" / Path(src).name)
            assets = mod / "packs/test/assets/test"
            blocks = re.findall(r"`packs/test/assets/test/([\w./]+\.json)`：\s+```json\n(.*?)\n```", page, re.S)
            self.assertEqual(len(blocks), 4)
            for name, data in blocks:
                self.assertNotIn("..", name)
                dest = assets / name
                dest.parent.mkdir(parents=True, exist_ok=True)
                dest.write_text(data, encoding="utf8")
            clips = re.findall(r'Copy-Item "\$baseRp/(sounds/[\w./]+\.ogg)" "\$snd/(\w+\.ogg)"', page)
            self.assertEqual(len(clips), 4)
            sounds = assets / "sounds/blue_smoke"
            sounds.mkdir(parents=True)
            for src, name in clips:
                shutil.copyfile(ROOT / "resource_pack" / src, sounds / name)
            out = mod / "out"
            result = compile_project(mod, out, base=ROOT)
            self.assertTrue(result.success, result.diagnostics)
            rp = out / "resource_pack"

            def desc(path, kind):
                doc = json.loads((rp / path).read_text(encoding="utf8"))
                return doc["minecraft:" + kind]["description"]

            held = desc("attachables/test_blue_smoke.json", "attachable")
            actor = desc("entity/test_blue_smoke_flight.entity.json", "client_entity")
            self.assertEqual(held["animations"]["first"], "animation.test.blue_smoke.first")
            self.assertEqual(held["animations"]["third"], "animation.test.blue_smoke.third")
            self.assertEqual(actor["animations"]["flight"], "animation.test.blue_smoke.air")
            self.assertIn("flight", actor["scripts"]["animate"])
            item = next(x for x in result.registry["items"] if x["id"] == "test:blue_smoke")
            for _, name in clips:
                cue = Path(name).stem
                self.assertEqual(item["sounds"][cue], f"test.blue_smoke.{cue}")
            for name in ("test_blue_smoke", "test_blue_smoke_flight"):
                self.assertTrue((rp / f"models/entity/{name}.geo.json").is_file())
