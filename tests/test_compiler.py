# SPDX-License-Identifier: GPL-3.0-only
from __future__ import annotations

from contextlib import redirect_stderr, redirect_stdout
import hashlib
import io
import json
import os
from pathlib import Path
import shutil
import stat
import sys
import tempfile
import types
import unittest
from unittest.mock import patch
import zipfile

REPO = Path(__file__).resolve().parents[1]
if str(REPO) not in sys.path:
    sys.path.insert(0, str(REPO))

from tools.btpack import cli
from tools.btpack import compiler as compiler_module
from tools.btpack.compiler import (
    RegistryLimitError,
    ScanLimits,
    ScanError,
    Version,
    VersionRange,
    _changed_content_version,
    _implementation_digest,
    _json_bytes,
    _payload_digest_pair,
    _check_safe_relative,
    _validate_registry_limits,
    compile_project,
    parse_json_bytes,
    scan_folder,
    scan_zip,
    validate_project,
    versionize_manifests,
)

WORK_ROOT = REPO / "build" / "v30" / "compiler"


def write_json(path: Path, value: object) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(json.dumps(value, ensure_ascii=False, indent=2, sort_keys=True) + "\n", encoding="utf-8", newline="\n")


def stub_normalize(item: dict) -> None:
    item.setdefault("rules", {})
    item.setdefault("effects", {})
    menu = item.setdefault("menu", {})
    menu.setdefault("visible", True)
    menu.setdefault("order", 0)
    fields = menu.setdefault("fields", [])
    for field in fields:
        if "path" in field:
            field["key"] = "smokeRadius" if field["path"] == "effects.smoke.radius" else field.get("key", "smokeRadius")


def stub_generate(base: Path, roots: dict[str, Path], items: list[dict], output: Path) -> None:
    shutil.copytree(base / "behavior_pack", output / "behavior_pack")
    shutil.copytree(base / "resource_pack", output / "resource_pack")
    for item in items:
        namespace = item["id"].split(":", 1)[0]
        item["sounds"] = {"equip": f"{namespace}.equip"}
        if item.get("kind") == "smoke":
            key = item["id"].split(":", 1)[1]
            item["smoke_particle"] = f"{namespace}:{key}_smoke"
    (output / "registry.json").write_text(json.dumps({
        "format_version": 1, "packs": [], "items": items, "warnings": [],
    }, ensure_ascii=False), encoding="utf-8")


def changed_generate(base: Path, roots: dict[str, Path], items: list[dict], output: Path) -> None:
    stub_generate(base, roots, items, output)
    (output / "resource_pack" / "generated.txt").write_text("resource content changed\n", encoding="utf-8")


def make_base(root: Path) -> Path:
    base = root / "base"
    bp_uuid = "11111111-1111-4111-8111-111111111111"
    rp_uuid = "22222222-2222-4222-8222-222222222222"
    write_json(base / "behavior_pack" / "manifest.json", {
        "format_version": 2,
        "header": {"name": "BT BP", "uuid": bp_uuid, "version": [0, 2, 5]},
        "modules": [{"type": "data", "uuid": "33333333-3333-4333-8333-333333333333", "version": [0, 2, 5]}],
        "dependencies": [{"uuid": rp_uuid, "version": [0, 2, 5]}],
    })
    write_json(base / "resource_pack" / "manifest.json", {
        "format_version": 2,
        "header": {"name": "BT RP", "uuid": rp_uuid, "version": [0, 2, 5]},
        "modules": [{"type": "resources", "uuid": "44444444-4444-4444-8444-444444444444", "version": [0, 2, 5]}],
        "dependencies": [{"uuid": bp_uuid, "version": [0, 2, 5]}],
    })
    (base / "behavior_pack" / "base.txt").write_text("base behavior\n", encoding="utf-8")
    (base / "resource_pack" / "base.txt").write_text("base resource\n", encoding="utf-8")
    return base


def make_project(root: Path) -> tuple[Path, Path]:
    base = make_base(root)
    packs = root / "packs"
    default = packs / "default"
    write_json(default / "pack.json", {
        "format_version": 1, "id": "default", "name": "官方默认包", "version": "1.0.0",
        "authors": ["BedrockThrow"], "description": "default", "type": "content",
        "requires": {"bedrock_throw": ">=1.0.0 <2.0.0"}, "dependencies": {},
    })
    default_item = {
        "id": "bedrock_throw:m18_smoke", "name": "M18 烟雾弹", "kind": "smoke",
        "rules": {"smokeRadius": 6}, "effects": {"smoke": {"radius": 6}}, "display": "bedrock_throw:m18_smoke",
        "menu": {"fields": []},
    }
    write_json(default / "data" / "bedrock_throw" / "throwables" / "m18_smoke.json", default_item)
    write_json(default / "assets" / "bedrock_throw" / "display" / "m18_smoke.json", {
        "id": "bedrock_throw:m18_smoke", "icon": "bedrock_throw:icon/m18",
        "model": {"held": "bedrock_throw:m18_smoke", "flight": "bedrock_throw:m18_flight"},
        "texture": "bedrock_throw:entity/m18", "animation": {"profile": "bedrock_throw:item"},
    })
    legacy = {
        "id": "bedrock_throw:m67_frag", "name": "M67 破片手榴弹", "kind": "frag",
        "rules": {}, "effects": {}, "display": "bedrock_throw:m18_smoke", "menu": {"fields": []},
    }
    write_json(default / "data" / "bedrock_throw" / "throwables" / "m67_frag.json", legacy)

    test = packs / "test"
    write_json(test / "pack.json", {
        "format_version": 1, "id": "test", "name": "测试包", "version": "1.2.0",
        "authors": ["Tester"], "description": "examples", "type": "content",
        "requires": {"bedrock_throw": ">=1.0.0 <2.0.0"}, "dependencies": {"default": "^1.0.0"},
    })
    write_json(test / "data" / "test" / "throwables" / "blue_smoke.json", {
        "id": "test:blue_smoke", "extends": "bedrock_throw:m18_smoke", "name": "蓝色烟雾弹", "kind": "smoke",
        "rules": {"smokeRadius": 6, "smokeLife": 18}, "trigger": "impact",
        "effects": {"smoke": {"radius": 6, "duration": 18, "color": "#438AFF"}},
        "display": "test:blue_smoke",
        "menu": {"visible": True, "order": 10, "fields": [{
            "path": "effects.smoke.radius", "label": "半径", "control": "slider", "min": 1, "max": 12, "step": 0.5,
        }]},
    })
    write_json(test / "assets" / "test" / "display" / "blue_smoke.json", {
        "id": "test:blue_smoke", "extends": "bedrock_throw:m18_smoke", "texture": "test:entity/blue_smoke",
    })
    return base, packs


class Sandbox:
    def __init__(self) -> None:
        WORK_ROOT.mkdir(parents=True, exist_ok=True)
        self.path = Path(tempfile.mkdtemp(prefix="case-", dir=WORK_ROOT))

    def cleanup(self) -> None:
        shutil.rmtree(self.path, ignore_errors=True)


class VersionRangeTests(unittest.TestCase):
    def test_ordering_and_manifest_lists(self) -> None:
        self.assertLess(Version("0.3.0-alpha.1"), Version("0.3.0"))
        self.assertLess(Version("1.9.0"), Version("1.10.0"))
        self.assertEqual(Version("1.2").manifest_list(), [1, 2, 0])
        self.assertEqual(Version([1, 2, 3]), Version("1.2.3"))

    def test_constraints(self) -> None:
        cases = {
            "^1.2.3": ([("1.2.3", True), ("1.9.9", True), ("2.0.0", False)]),
            "^0.3.0": ([("0.3.9", True), ("0.4.0", False)]),
            "~1.2.3": ([("1.2.9", True), ("1.3.0", False)]),
            ">=0.3.0 <0.4.0": ([("0.2.9", False), ("0.3.0", True), ("0.3.12", True), ("0.4.0", False)]),
            "1.2.x": ([("1.2.0", True), ("1.2.8", True), ("1.3.0", False)]),
            "1.0.0 - 1.2.0": ([("0.9.9", False), ("1.2.0", True), ("1.2.1", False)]),
            "<1.0.0 || >=2.0.0": ([("0.9.0", True), ("1.0.0", False), ("2.1.0", True)]),
            "*": ([("9.9.9", True)]),
        }
        for expression, pairs in cases.items():
            constraint = VersionRange.parse(expression)
            for version, expected in pairs:
                with self.subTest(expression=expression, version=version):
                    self.assertEqual(constraint.contains(version), expected)

    def test_invalid_ranges(self) -> None:
        for value in ("", ">=", "1.0 garbage", ">=1.0 ||"):
            with self.subTest(value=value), self.assertRaises(ValueError):
                VersionRange.parse(value)


class SafeScanTests(unittest.TestCase):
    def setUp(self) -> None:
        self.sandbox = Sandbox()
        self.addCleanup(self.sandbox.cleanup)

    def _zip(self, entries: list[tuple[zipfile.ZipInfo | str, bytes]]) -> Path:
        path = self.sandbox.path / "source.zip"
        with zipfile.ZipFile(path, "w", zipfile.ZIP_DEFLATED) as zf:
            for info, data in entries:
                zf.writestr(info, data)
        return path

    def test_regular_folder_is_sorted_and_bounded(self) -> None:
        folder = self.sandbox.path / "folder"
        (folder / "z").mkdir(parents=True)
        (folder / "a.txt").write_bytes(b"a")
        (folder / "z" / "b.txt").write_bytes(b"b")
        tree = scan_folder(folder)
        self.assertEqual(list(tree.files), ["a.txt", "z/b.txt"])
        with self.assertRaises(ScanError) as caught:
            scan_folder(folder, limits=ScanLimits(max_files=1))
        self.assertEqual(caught.exception.code, "E_TOO_MANY_FILES")

    def test_zip_rejects_traversal_absolute_backslash_and_duplicates(self) -> None:
        with self.assertRaises(ScanError) as caught:
            _check_safe_relative("a\\b.txt")
        self.assertEqual(caught.exception.code, "E_UNSAFE_PATH")
        bad_names = ["../evil.txt", "/absolute.txt", "dir/../evil.txt"]
        for name in bad_names:
            with self.subTest(name=name):
                path = self.sandbox.path / f"bad-{len(name)}.zip"
                with zipfile.ZipFile(path, "w") as zf:
                    zf.writestr(name, "x")
                with self.assertRaises(ScanError) as caught:
                    scan_zip(path)
                self.assertEqual(caught.exception.code, "E_UNSAFE_PATH")

        duplicate = self.sandbox.path / "duplicate.zip"
        with zipfile.ZipFile(duplicate, "w") as zf:
            zf.writestr("A.txt", "1")
            zf.writestr("a.txt", "2")
        with self.assertRaises(ScanError) as caught:
            scan_zip(duplicate)
        self.assertIn(caught.exception.code, {"E_PATH_COLLISION", "E_DUPLICATE_PATH"})

    def test_zip_rejects_symlink_and_bomb(self) -> None:
        symlink = self.sandbox.path / "symlink.zip"
        with zipfile.ZipFile(symlink, "w") as zf:
            info = zipfile.ZipInfo("link")
            info.external_attr = (stat.S_IFLNK | 0o777) << 16
            zf.writestr(info, "target")
        with self.assertRaises(ScanError) as caught:
            scan_zip(symlink)
        self.assertEqual(caught.exception.code, "E_SYMLINK")

        bomb = self._zip([("zeros.bin", b"0" * (2 * 1024 * 1024))])
        with self.assertRaises(ScanError) as caught:
            scan_zip(bomb, limits=ScanLimits(max_compression_ratio=5, max_file_bytes=4 * 1024 * 1024))
        self.assertEqual(caught.exception.code, "E_ZIP_BOMB")

    def test_json_errors_report_locations_and_duplicate_keys(self) -> None:
        with self.assertRaises(Exception) as caught:
            parse_json_bytes(b'{\n  "a": 1,\n  "a": 2\n}\n')
        self.assertEqual((caught.exception.line, caught.exception.column), (3, 3))
        with self.assertRaises(Exception) as caught:
            parse_json_bytes(b'{\n  "a": }\n')
        self.assertEqual((caught.exception.line, caught.exception.column), (2, 8))


class PublishTreeTests(unittest.TestCase):
    def setUp(self) -> None:
        self.sandbox = Sandbox()
        self.addCleanup(self.sandbox.cleanup)

    def _tree(self, name: str, marker: str) -> Path:
        path = self.sandbox.path / name
        path.mkdir(parents=True)
        (path / "marker.txt").write_text(marker, encoding="utf-8")
        return path

    def _win_error(self, code: int, src: object, dst: object) -> OSError:
        return OSError(13, f"simulated winerror {code}", f"{src} -> {dst}", code)

    def test_retries_transient_windows_replace_errors(self) -> None:
        for code in (5, 32, 33):
            with self.subTest(code=code):
                source = self._tree(f"source-{code}", f"new-{code}")
                destination = self._tree(f"dist-{code}", f"old-{code}")
                real_replace = os.replace
                attempts = 0
                sleeps: list[float] = []

                def replace(src: object, dst: object, *, code: int = code) -> None:
                    nonlocal attempts
                    attempts += 1
                    if attempts <= 3:
                        raise self._win_error(code, src, dst)
                    real_replace(src, dst)

                with patch.object(compiler_module.os, "replace", side_effect=replace), \
                     patch.object(compiler_module.time, "sleep", side_effect=sleeps.append):
                    compiler_module.publish_tree(source, destination)

                self.assertEqual((destination / "marker.txt").read_text(encoding="utf-8"), f"new-{code}")
                self.assertFalse(source.exists())
                self.assertEqual(sleeps, [0.02, 0.04, 0.08])
                self.assertLessEqual(sum(sleeps), 1.0)
                self.assertEqual(list(self.sandbox.path.glob(f".dist-{code}.old-*")), [])

    def test_permanent_errors_are_not_swallowed(self) -> None:
        source = self._tree("source-busy", "new")
        destination = self._tree("dist-busy", "old")
        sleeps: list[float] = []

        with patch.object(
            compiler_module.os,
            "replace",
            side_effect=lambda src, dst: (_ for _ in ()).throw(self._win_error(5, src, dst)),
        ), patch.object(compiler_module.time, "sleep", side_effect=sleeps.append):
            with self.assertRaises(OSError) as caught:
                compiler_module.publish_tree(source, destination)

        self.assertEqual(getattr(caught.exception, "winerror", None), 5)
        self.assertEqual(len(sleeps), 6)
        self.assertLessEqual(sum(sleeps), 1.0)
        self.assertEqual((destination / "marker.txt").read_text(encoding="utf-8"), "old")
        self.assertEqual((source / "marker.txt").read_text(encoding="utf-8"), "new")
        self.assertEqual(list(self.sandbox.path.glob(".dist-busy.old-*")), [])

        source = self._tree("source-permanent", "new-permanent")
        destination = self._tree("dist-permanent", "old-permanent")
        sleeps = []
        with patch.object(
            compiler_module.os,
            "replace",
            side_effect=lambda src, dst: (_ for _ in ()).throw(self._win_error(87, src, dst)),
        ), patch.object(compiler_module.time, "sleep", side_effect=sleeps.append):
            with self.assertRaises(OSError) as caught:
                compiler_module.publish_tree(source, destination)
        self.assertEqual(getattr(caught.exception, "winerror", None), 87)
        self.assertEqual(sleeps, [])
        self.assertEqual((destination / "marker.txt").read_text(encoding="utf-8"), "old-permanent")
        self.assertEqual((source / "marker.txt").read_text(encoding="utf-8"), "new-permanent")

    def test_install_failure_restores_old_tree(self) -> None:
        source = self._tree("source-restore", "new")
        destination = self._tree("dist-restore", "old")
        real_replace = os.replace

        def replace(src: object, dst: object) -> None:
            if Path(src) == source:
                raise self._win_error(87, src, dst)
            real_replace(src, dst)

        with patch.object(compiler_module.os, "replace", side_effect=replace):
            with self.assertRaises(OSError) as caught:
                compiler_module.publish_tree(source, destination)

        self.assertEqual(getattr(caught.exception, "winerror", None), 87)
        self.assertEqual((destination / "marker.txt").read_text(encoding="utf-8"), "old")
        self.assertEqual((source / "marker.txt").read_text(encoding="utf-8"), "new")
        self.assertEqual(list(self.sandbox.path.glob(".dist-restore.old-*")), [])

    def test_rollback_failure_keeps_recoverable_backup(self) -> None:
        source = self._tree("source-rollback", "new")
        destination = self._tree("dist-rollback", "old")
        real_replace = os.replace

        def replace(src: object, dst: object) -> None:
            if Path(src) == source or (Path(dst) == destination and Path(src) != destination):
                raise self._win_error(87, src, dst)
            real_replace(src, dst)

        with patch.object(compiler_module.os, "replace", side_effect=replace):
            with self.assertRaises(RuntimeError) as caught:
                compiler_module.publish_tree(source, destination)

        backups = list(self.sandbox.path.glob(".dist-rollback.old-*"))
        self.assertEqual(len(backups), 1)
        self.assertIn(str(backups[0]), str(caught.exception))
        self.assertEqual((backups[0] / "marker.txt").read_text(encoding="utf-8"), "old")
        self.assertEqual((source / "marker.txt").read_text(encoding="utf-8"), "new")
        self.assertFalse(destination.exists())

    def test_occupied_destination_preserves_writer_and_backup(self) -> None:
        source = self._tree("source-conflict", "new")
        destination = self._tree("dist-conflict", "old")
        real_replace = os.replace
        sleeps: list[float] = []

        def replace(src: object, dst: object) -> None:
            src_path, dst_path = Path(src), Path(dst)
            if src_path == destination and dst_path.name.startswith(f".{destination.name}.old-"):
                real_replace(src, dst)
                destination.mkdir()
                (destination / "marker.txt").write_text("other-writer", encoding="utf-8")
                return
            if src_path == source and dst_path == destination:
                raise self._win_error(5, src, dst)
            real_replace(src, dst)

        with patch.object(compiler_module.os, "replace", side_effect=replace), \
             patch.object(compiler_module.time, "sleep", side_effect=sleeps.append):
            with self.assertRaises(RuntimeError) as caught:
                compiler_module.publish_tree(source, destination)

        backups = list(self.sandbox.path.glob(".dist-conflict.old-*"))
        self.assertEqual(len(backups), 1)
        self.assertIn(str(backups[0]), str(caught.exception))
        self.assertEqual((destination / "marker.txt").read_text(encoding="utf-8"), "other-writer")
        self.assertEqual((backups[0] / "marker.txt").read_text(encoding="utf-8"), "old")
        self.assertEqual((source / "marker.txt").read_text(encoding="utf-8"), "new")
        self.assertLessEqual(sum(sleeps), 1.0)


class CompileTests(unittest.TestCase):
    def setUp(self) -> None:
        self.sandbox = Sandbox()
        self.addCleanup(self.sandbox.cleanup)
        self.root = self.sandbox.path / "mod"
        self.base, self.packs = make_project(self.root)
        self.output = self.sandbox.path / "dist"

    def compile(self, *, output: Path | None = None, generate=stub_generate, cache: Path | None = None,
                host_version: str | None = "1.0.0"):
        return compile_project(
            self.root, output or self.output, base=self.base,
            host_version=host_version, cache_dir=cache,
            normalize_fn=stub_normalize, generate_fn=generate,
        )

    def test_compile_inheritance_registry_flights_and_manifest_versions(self) -> None:
        result = self.compile()
        self.assertTrue(result.success, [d.format() for d in result.diagnostics])
        registry = json.loads((self.output / "registry.json").read_text(encoding="utf-8"))
        self.assertEqual(registry["format_version"], 1)
        self.assertEqual([p["id"] for p in registry["packs"]], ["default", "test"])
        items = {item["id"]: item for item in registry["items"]}
        self.assertEqual(items["bedrock_throw:m67_frag"]["flight"], "bedrock_throw:m67_flight")
        child = items["test:blue_smoke"]
        self.assertEqual(child["pack"], "test")
        self.assertEqual(child["flight"], "test:blue_smoke_flight")
        self.assertEqual(child["display"]["icon"], "bedrock_throw:icon/m18")
        self.assertEqual(child["display"]["texture"], "test:entity/blue_smoke")
        self.assertEqual(child["display"]["model"]["held"], "bedrock_throw:m18_smoke")
        self.assertEqual(child["menu"]["fields"][0]["key"], "smokeRadius")
        self.assertEqual(child["sounds"], {"equip": "test.equip"})
        self.assertEqual(child["smoke_particle"], "test:blue_smoke_smoke")

        bp = json.loads((self.output / "behavior_pack" / "manifest.json").read_text(encoding="utf-8"))
        rp = json.loads((self.output / "resource_pack" / "manifest.json").read_text(encoding="utf-8"))
        self.assertEqual(bp["header"]["version"], [1, 0, 1])
        self.assertEqual(rp["header"]["version"], [1, 0, 1])
        self.assertEqual(bp["modules"][0]["version"], [1, 0, 1])
        self.assertEqual(rp["dependencies"][0]["version"], [1, 0, 1])

    def test_resource_content_change_updates_and_syncs_both_manifests(self) -> None:
        result = self.compile(generate=changed_generate)
        self.assertTrue(result.success, [d.format() for d in result.diagnostics])
        bp = json.loads((self.output / "behavior_pack" / "manifest.json").read_text(encoding="utf-8"))
        rp = json.loads((self.output / "resource_pack" / "manifest.json").read_text(encoding="utf-8"))
        self.assertNotEqual(bp["header"]["version"], [1, 0, 1])
        digest = _payload_digest_pair(self.output / "behavior_pack", self.output / "resource_pack")
        fingerprint = int(digest[:8], 16)
        expected = [1, 1 + (((fingerprint >> 16) & 0xFFFF) % 65534), fingerprint & 0xFFFF]
        self.assertEqual(bp["header"]["version"], expected)
        self.assertEqual(rp["header"]["version"], bp["header"]["version"])
        self.assertEqual(bp["modules"][0]["version"], rp["header"]["version"])
        self.assertEqual(bp["dependencies"][0]["version"], rp["header"]["version"])
        self.assertEqual(rp["dependencies"][0]["version"], rp["header"]["version"])
        self.assertTrue(all(0 <= segment <= 65535 for segment in bp["header"]["version"]))
        self.assertGreaterEqual(bp["header"]["version"][1], 1)
        self.assertLessEqual(bp["header"]["version"][1], 65534)

    def test_changed_content_version_uses_two_safe_16_bit_segments(self) -> None:
        version = _changed_content_version("ffff0000" + "0" * 56)
        self.assertEqual(version.manifest_list(), [1, 2, 0])
        for digest in ("00000000", "ffffffff", "12345678", "8000ffff"):
            segments = _changed_content_version(digest + "0" * 56).manifest_list()
            self.assertEqual(segments[0], 1)
            self.assertTrue(all(0 <= value <= 65535 for value in segments), segments)
            self.assertGreaterEqual(segments[1], 1)
            self.assertLessEqual(segments[1], 65534)

    def test_rule_only_change_keeps_content_version(self) -> None:
        item_path = self.packs / "test" / "data" / "test" / "throwables" / "blue_smoke.json"
        item = json.loads(item_path.read_text(encoding="utf-8"))
        item["rules"]["smokeRadius"] = 9
        write_json(item_path, item)
        result = self.compile()
        self.assertTrue(result.success, [d.format() for d in result.diagnostics])
        bp = json.loads((self.output / "behavior_pack" / "manifest.json").read_text(encoding="utf-8"))
        self.assertEqual(bp["header"]["version"], [1, 0, 1])

    def test_content_digest_ignores_json_formatting_and_locale_order(self) -> None:
        behavior = self.sandbox.path / "b"
        resource = self.sandbox.path / "r"
        behavior.mkdir()
        resource.mkdir()
        (behavior / "a.json").write_text('{\n  "b": 1, "a": 2\n}\n', encoding="utf-8")
        (resource / "en_US.lang").write_text("z=1\na=2\n", encoding="utf-8")
        first = _payload_digest_pair(behavior, resource)
        (behavior / "a.json").write_text('{"a":2,"b":1}', encoding="utf-8")
        (resource / "en_US.lang").write_text("a=2\nz=1\n", encoding="utf-8")
        self.assertEqual(_payload_digest_pair(behavior, resource), first)
        (resource / "changed.txt").write_text("changed", encoding="utf-8")
        self.assertNotEqual(_payload_digest_pair(behavior, resource), first)

    def test_patch_merges_and_conflicts_are_reported(self) -> None:
        patch = self.packs / "patch_a"
        write_json(patch / "pack.json", {
            "format_version": 1, "id": "patch_a", "name": "Patch", "version": "1.0.0",
            "authors": ["A"], "type": "patch", "dependencies": {"test": "^1.0.0"},
        })
        write_json(patch / "patches" / "radius.json", {
            "target": "test:blue_smoke",
            "replace": {"rules.smokeRadius": 4, "display.texture": "patch:texture"},
        })
        result = self.compile()
        self.assertTrue(result.success, [d.format() for d in result.diagnostics])
        item = next(i for i in result.items if i["id"] == "test:blue_smoke")
        self.assertEqual(item["rules"]["smokeRadius"], 4)
        self.assertEqual(item["display"]["texture"], "patch:texture")

        patch_b = self.packs / "patch_b"
        write_json(patch_b / "pack.json", {
            "format_version": 1, "id": "patch_b", "name": "Patch B", "version": "1.0.0",
            "authors": ["B"], "type": "patch", "dependencies": {"test": "^1.0.0"},
        })
        write_json(patch_b / "patches" / "conflict.json", {
            "target": "test:blue_smoke", "replace": {"rules.smokeRadius": 5},
        })
        failed = self.compile()
        self.assertFalse(failed.success)
        self.assertTrue(any(d.code == "E_PATCH_CONFLICT" for d in failed.diagnostics))

    def test_resource_patch_cannot_modify_rules_or_debug(self) -> None:
        resource = self.packs / "resource_patch"
        write_json(resource / "pack.json", {
            "format_version": 1, "id": "resource_patch", "name": "Resource Patch", "version": "1.0.0",
            "authors": ["R"], "type": "resource", "dependencies": {"test": "^1.0.0"},
        })
        write_json(resource / "patches" / "bad.json", {
            "target": "test:blue_smoke", "replace": {"rules.smokeRadius": 4, "rules.testShield": 1},
        })
        result = self.compile()
        self.assertFalse(result.success)
        codes = {d.code for d in result.diagnostics}
        self.assertIn("E_RESOURCE_PATCH", codes)
        self.assertIn("E_PATCH_DEBUG", codes)

    def test_inheritance_rejects_self_cycle_unknown_parent_and_parent_flight(self) -> None:
        bad = self.packs / "bad"
        write_json(bad / "pack.json", {
            "format_version": 1, "id": "bad", "name": "Bad", "version": "1.0.0",
            "authors": ["B"], "type": "content", "dependencies": {"default": "^1.0.0"},
        })
        write_json(bad / "data" / "bad" / "throwables" / "loop_a.json", {
            "id": "bad:loop_a", "extends": "bad:loop_b", "name": "A",
        })
        write_json(bad / "data" / "bad" / "throwables" / "loop_b.json", {
            "id": "bad:loop_b", "extends": "bad:loop_a", "name": "B",
        })
        write_json(bad / "data" / "bad" / "throwables" / "missing.json", {
            "id": "bad:missing", "extends": "bad:no_parent", "name": "Missing",
        })
        write_json(bad / "data" / "bad" / "throwables" / "reuse.json", {
            "id": "bad:reuse", "extends": "bedrock_throw:m18_smoke", "name": "Reuse",
            "flight": "bedrock_throw:m18_flight",
        })
        result = self.compile()
        self.assertFalse(result.success)
        codes = {d.code for d in result.diagnostics}
        self.assertIn("E_INHERIT_CYCLE", codes)
        self.assertIn("E_EXTENDS_MISSING", codes)
        self.assertIn("E_INHERIT_FLIGHT", codes)

    def test_dependency_cycle_range_mismatch_and_missing(self) -> None:
        alpha = self.packs / "alpha"
        beta = self.packs / "beta"
        for name, deps in (("alpha", {"beta": "^1.0.0"}), ("beta", {"alpha": "^1.0.0", "missing": "^1.0.0"})):
            write_json(self.packs / name / "pack.json", {
                "format_version": 1, "id": name, "name": name, "version": "1.0.0",
                "authors": ["A"], "type": "resource", "dependencies": deps,
            })
        bad_dep = self.packs / "bad_dep"
        write_json(bad_dep / "pack.json", {
            "format_version": 1, "id": "bad_dep", "name": "Bad Dep", "version": "1.0.0",
            "authors": ["A"], "type": "resource", "dependencies": {"default": "^2.0.0"},
        })
        result = self.compile()
        self.assertFalse(result.success)
        codes = {d.code for d in result.diagnostics}
        self.assertIn("E_DEPENDENCY_CYCLE", codes)
        self.assertIn("E_DEPENDENCY_VERSION", codes)
        self.assertIn("E_DEPENDENCY_MISSING", codes)

    def test_disabled_pack_is_skipped_and_reported(self) -> None:
        disabled = self.packs / "disabled"
        disabled.mkdir(parents=True)
        (disabled / "pack.json").write_text("{ broken json", encoding="utf-8")
        config = self.root / "config" / "packs.json"
        write_json(config, {"disabled": ["disabled"], "order": ["test", "default"]})
        result = self.compile()
        self.assertTrue(result.success, [d.format() for d in result.diagnostics])
        self.assertEqual([p.id for p in result.packs], ["default", "test"])
        self.assertTrue(any("disabled" in warning for warning in result.warnings))

    def test_default_pack_cannot_be_disabled(self) -> None:
        config = self.root / "config" / "packs.json"
        write_json(config, {"disabled": ["default"], "order": ["test", "default"]})
        result = self.compile()
        self.assertTrue(result.success, [d.format() for d in result.diagnostics])
        self.assertEqual([pack.id for pack in result.packs], ["default", "test"])
        self.assertTrue(any("cannot be disabled" in warning for warning in result.warnings))

    def test_independent_project_without_default_compiles(self) -> None:
        solo_root = self.sandbox.path / "solo"
        base = make_base(solo_root)
        pack = solo_root / "packs" / "solo"
        write_json(pack / "pack.json", {
            "format_version": 1, "id": "solo", "name": "Solo", "version": "1.0.0",
            "authors": ["Author"], "type": "content", "dependencies": {},
            "requires": {"bedrock_throw": ">=0.3.0 <0.4.0"},
        })
        write_json(pack / "data" / "solo" / "throwables" / "pellet.json", {
            "id": "solo:pellet", "name": "独立投掷物", "kind": "frag",
            "rules": {}, "effects": {}, "physics": {}, "trigger": "timer",
            "display": {
                "icon": "solo:icon/pellet",
                "model": {"held": "solo:held", "flight": "solo:flight"},
                "texture": "solo:entity/pellet", "animation": {"profile": "frag"},
            },
            "menu": {"fields": []},
        })
        result = compile_project(
            solo_root, self.sandbox.path / "solo-out", base=base, host_version="0.3.0",
            normalize_fn=stub_normalize, generate_fn=stub_generate,
        )
        self.assertTrue(result.success, [d.format() for d in result.diagnostics])
        self.assertEqual([pack.id for pack in result.packs], ["solo"])
        self.assertEqual([item["id"] for item in result.items], ["solo:pellet"])

    def test_legacy_range_is_not_silently_promoted_to_040(self) -> None:
        path = self.packs / "default" / "pack.json"
        data = json.loads(path.read_text(encoding="utf-8"))
        data["requires"] = {"bedrock_throw": ">=0.3.0 <0.4.0"}
        write_json(path, data)
        result = self.compile()
        self.assertFalse(result.success)
        self.assertTrue(any(d.code == "E_RUNTIME_VERSION" for d in result.diagnostics))

    def test_legacy_curves_migrate_with_warning_and_old_back_is_kept(self) -> None:
        path = self.packs / "default" / "data" / "bedrock_throw" / "throwables" / "m18_smoke.json"
        data = json.loads(path.read_text(encoding="utf-8"))
        data["rules"] = {"flashRadius": 8, "blind": 4, "ringing": 6, "back": 25}
        write_json(path, data)
        result = compile_project(self.root, self.output, base=self.base, host_version="1.0.0",
                                 generate_fn=stub_generate)
        self.assertTrue(result.success, [d.format() for d in result.diagnostics])
        warnings = [d for d in result.diagnostics if d.code == "W_LEGACY_RULE_MIGRATION"]
        self.assertEqual(len({d.message for d in warnings}), 3)
        self.assertTrue(all(d.severity == "warning" for d in warnings))
        joined = " | ".join(d.message for d in warnings)
        self.assertIn("blind", joined)
        self.assertIn("ringing", joined)
        self.assertIn("back", joined)
        item = next(item for item in result.items if item["id"] == "bedrock_throw:m18_smoke")
        rules = item["rules"]
        self.assertEqual((rules["blind"], rules["blindHold"], rules["blindFade"]), (4, 1.8, 2.2))
        self.assertEqual((rules["ringing"], rules["deafHold"], rules["deafRecover"]), (6, 2.2, 3.8))
        self.assertEqual(rules["back"], 25)
        self.assertEqual(rules["flashFullRadius"], 4)
        self.assertEqual(rules["flashConcussRadius"], 6.5)

    def test_missing_requires_runs_legacy_compat_with_warning(self) -> None:
        pack_path = self.packs / "test" / "pack.json"
        pack_data = json.loads(pack_path.read_text(encoding="utf-8"))
        pack_data.pop("requires", None)
        write_json(pack_path, pack_data)
        item_path = self.packs / "test" / "data" / "test" / "throwables" / "blue_smoke.json"
        item = json.loads(item_path.read_text(encoding="utf-8"))
        item["rules"].update({"back": 25, "blind": 4, "ringing": 6})
        write_json(item_path, item)
        result = compile_project(self.root, self.output, base=self.base, host_version="1.0.0",
                                 generate_fn=stub_generate)
        self.assertTrue(result.success, [d.format() for d in result.diagnostics])
        self.assertTrue(any(d.code == "W_REQUIRES_MISSING" and d.pack == "test"
                            for d in result.diagnostics))
        legacy = [d.message for d in result.diagnostics if d.code == "W_LEGACY_RULE_MIGRATION"]
        self.assertTrue(any("back" in message for message in legacy))
        compiled = next(item for item in result.items if item["id"] == "test:blue_smoke")
        self.assertEqual(compiled["rules"]["back"], 25)
        self.assertEqual((compiled["rules"]["blindHold"], compiled["rules"]["blindFade"]), (1.8, 2.2))

    def test_missing_requires_rejects_explicit_040_fields(self) -> None:
        pack_path = self.packs / "test" / "pack.json"
        pack_data = json.loads(pack_path.read_text(encoding="utf-8"))
        pack_data.pop("requires", None)
        write_json(pack_path, pack_data)
        item_path = self.packs / "test" / "data" / "test" / "throwables" / "blue_smoke.json"
        item = json.loads(item_path.read_text(encoding="utf-8"))
        item["rules"]["smokeVoxelSize"] = 0.5
        write_json(item_path, item)
        result = compile_project(self.root, self.output, base=self.base, host_version="1.0.0",
                                 generate_fn=stub_generate)
        self.assertFalse(result.success)
        error = next(d for d in result.diagnostics if d.code == "E_LEGACY_040_FIELD")
        self.assertIn("rules.smokeVoxelSize", error.message)
        self.assertEqual(error.pack, "test")

    def test_missing_requires_patch_rejects_explicit_040_fields(self) -> None:
        patch = self.packs / "legacy_patch"
        write_json(patch / "pack.json", {
            "format_version": 1, "id": "legacy_patch", "name": "Legacy Patch",
            "version": "1.0.0", "authors": ["T"], "type": "patch",
            "dependencies": {"test": "^1.2.0"},
        })
        write_json(patch / "patches" / "legacy.json", {
            "target": "test:blue_smoke", "replace": {"rules.perceptionThickness": 1.2},
        })
        result = compile_project(self.root, self.output, base=self.base, host_version="1.0.0",
                                 generate_fn=stub_generate)
        self.assertFalse(result.success)
        error = next(d for d in result.diagnostics if d.code == "E_LEGACY_040_FIELD")
        self.assertIn("rules.perceptionThickness", error.message)
        self.assertEqual(error.pack, "legacy_patch")

    def test_legacy_flash_small_radius_survives_inheritance_and_patch(self) -> None:
        default_legacy = self.packs / "default" / "data" / "bedrock_throw" / "throwables" / "m84_legacy.json"
        write_json(default_legacy, {
            "id": "bedrock_throw:m84_legacy", "name": "旧版闪光", "kind": "flash",
            "rules": {"flashRadius": 2, "blind": 4, "ringing": 6},
            "effects": {}, "display": "bedrock_throw:m18_smoke", "menu": {"fields": []},
        })
        write_json(self.packs / "test" / "data" / "test" / "throwables" / "legacy_child.json", {
            "id": "test:legacy_child", "extends": "bedrock_throw:m84_legacy",
            "name": "继承旧版半径", "kind": "flash", "rules": {"flashFuse": 2.0},
            "menu": {"fields": []},
        })
        patch = self.packs / "legacy_patch"
        write_json(patch / "pack.json", {
            "format_version": 1, "id": "legacy_patch", "name": "Legacy Radius Patch",
            "version": "1.0.0", "authors": ["T"], "type": "patch",
            "requires": {"bedrock_throw": ">=1.0.0 <2.0.0"},
            "dependencies": {"test": "^1.2.0"},
        })
        write_json(patch / "patches" / "radius.json", {
            "target": "test:legacy_child", "replace": {"rules.flashRadius": 2.5},
        })
        result = compile_project(self.root, self.output, base=self.base, host_version="1.0.0",
                                 generate_fn=stub_generate)
        self.assertTrue(result.success, [d.format() for d in result.diagnostics])
        items = {item["id"]: item for item in result.items}
        parent = items["bedrock_throw:m84_legacy"]["rules"]
        child = items["test:legacy_child"]["rules"]
        self.assertEqual((parent["flashRadius"], parent["flashFullRadius"], parent["flashConcussRadius"]),
                         (2, 2, 2))
        self.assertEqual((child["flashRadius"], child["flashFullRadius"], child["flashConcussRadius"]),
                         (2.5, 2.5, 2.5))

    def test_schema7_explicit_invalid_flash_radius_is_rejected(self) -> None:
        path = self.packs / "test" / "data" / "test" / "throwables" / "blue_smoke.json"
        item = json.loads(path.read_text(encoding="utf-8"))
        item["rules"].update({"flashRadius": 2, "flashFullRadius": 4, "flashConcussRadius": 6.5})
        write_json(path, item)
        result = compile_project(self.root, self.output, base=self.base, host_version="1.0.0",
                                 generate_fn=stub_generate)
        self.assertFalse(result.success)
        self.assertTrue(any(d.code == "E_NORMALIZE" and "flashFullRadius" in d.message
                            for d in result.diagnostics))

    def test_64_items_with_141_fields_fit_catalog_budget(self) -> None:
        extra = self.packs / "test" / "data" / "test" / "throwables"
        for index in range(61):
            write_json(extra / f"budget_{index:02d}.json", {
                "id": f"test:budget_{index:02d}", "name": f"Budget {index}", "kind": "frag",
                "rules": {}, "effects": {}, "physics": {}, "trigger": "timer",
                "display": "bedrock_throw:m18_smoke", "menu": {"fields": []},
            })
        result = compile_project(self.root, self.output, base=self.base, host_version="1.0.0",
                                 generate_fn=stub_generate)
        self.assertTrue(result.success, [d.format() for d in result.diagnostics])
        self.assertEqual(len(result.items), 64)
        self.assertTrue(all(len(item["rules"]) == 141 for item in result.items))
        catalog_size = _validate_registry_limits(result.registry, _json_bytes(result.registry))
        self.assertLess(catalog_size, 256 * 1024)
        self.assertGreaterEqual(catalog_size, 64 * 2 * 141 * 4)

    def test_65th_item_is_rejected_during_compile(self) -> None:
        extra = self.packs / "test" / "data" / "test" / "throwables"
        for index in range(62):
            write_json(extra / f"extra_{index:02d}.json", {
                "id": f"test:extra_{index:02d}", "name": f"Extra {index}", "kind": "frag",
                "rules": {}, "effects": {}, "physics": {}, "trigger": "timer",
                "display": "bedrock_throw:m18_smoke", "menu": {"fields": []},
            })
        result = self.compile()
        self.assertFalse(result.success)
        errors = [diagnostic for diagnostic in result.diagnostics if diagnostic.code == "E_ITEM_LIMIT"]
        self.assertEqual(len(errors), 1)
        self.assertIn("at most 64 items", errors[0].message)
        self.assertFalse(self.output.exists())

    def test_65th_pack_is_rejected_during_discovery(self) -> None:
        for index in range(63):
            pack_id = f"p{index:02d}"
            write_json(self.packs / pack_id / "pack.json", {
                "format_version": 1, "id": pack_id, "name": pack_id, "version": "1.0.0",
                "authors": ["A"], "type": "resource", "dependencies": {},
            })
        result = self.compile()
        self.assertFalse(result.success)
        self.assertTrue(any(d.code == "E_PACK_LIMIT" for d in result.diagnostics))
        self.assertFalse(self.output.exists())

    def test_utf8_byte_limits_cover_pack_and_item_strings(self) -> None:
        long_name = "烟" * 43  # 129 UTF-8 bytes, but only 43 characters
        self.assertEqual(len(long_name), 43)
        self.assertEqual(len(long_name.encode("utf-8")), 129)
        bad_pack = self.packs / "long_pack_name"
        write_json(bad_pack / "pack.json", {
            "format_version": 1, "id": "long_pack_name", "name": long_name, "version": "1.0.0",
            "authors": ["A"], "type": "resource", "dependencies": {},
        })
        pack_result = self.compile()
        self.assertFalse(pack_result.success)
        self.assertTrue(any(d.code == "E_PACK_FIELD" and d.field == "name" for d in pack_result.diagnostics))
        shutil.rmtree(bad_pack)
        item_path = self.packs / "test" / "data" / "test" / "throwables" / "blue_smoke.json"
        item = json.loads(item_path.read_text(encoding="utf-8"))
        item["name"] = long_name
        write_json(item_path, item)
        item_result = self.compile()
        self.assertFalse(item_result.success)
        error = next(d for d in item_result.diagnostics if d.code == "E_REGISTRY_LIMIT")
        self.assertIn("exceeds 128 bytes", error.message)

    def test_registry_preflight_matches_registry_cpp_limits(self) -> None:
        compiled = self.compile()
        self.assertTrue(compiled.success, [d.format() for d in compiled.diagnostics])
        valid = json.loads(json.dumps(compiled.registry, ensure_ascii=False))
        self.assertGreater(_validate_registry_limits(valid, _json_bytes(valid)), 0)

        cases = []
        reg = json.loads(json.dumps(valid)); reg["warnings"] = ["w"] * 129; cases.append((reg, "at most 128"))
        reg = json.loads(json.dumps(valid)); reg["warnings"] = ["w" * 513]; cases.append((reg, "exceeds 512 bytes"))
        reg = json.loads(json.dumps(valid)); reg["items"][0]["menu"]["fields"] = [
            {"key": "smokeRadius", "label": "r", "control": "slider", "min": 1, "max": 12, "step": .5}
        ] * 257; cases.append((reg, "at most 256 fields"))
        reg = json.loads(json.dumps(valid)); reg["items"][0]["sounds"] = {f"k{i}": "v" for i in range(129)}; cases.append((reg, "at most 128"))
        reg = json.loads(json.dumps(valid)); reg["items"][0]["smoke_particle"] = "x" * 128; cases.append((reg, "exceeds 127 bytes"))
        reg = json.loads(json.dumps(valid)); reg["items"][0]["physics"] = {"pad": "x" * 65536}; cases.append((reg, "65536"))
        reg = json.loads(json.dumps(valid)); reg["items"][0]["effects"] = {"pad": "x" * (96 * 1024)}; cases.append((reg, "98304"))
        reg = json.loads(json.dumps(valid))
        for item in reg["items"]:
            item["effects"] = {"pad": "x" * (90 * 1024)}
        cases.append((reg, "encoded catalog"))
        reg = json.loads(json.dumps(valid)); reg["items"][0]["display"] = {"blob": "x" * (2 * 1024 * 1024)}; cases.append((reg, "limit is 2097152"))

        for registry, message in cases:
            with self.subTest(message=message):
                data = _json_bytes(registry)
                with self.assertRaisesRegex(RegistryLimitError, message):
                    _validate_registry_limits(registry, data)

    def test_registry_warnings_are_bounded_for_host(self) -> None:
        config = self.root / "config" / "packs.json"
        write_json(config, {"disabled": [f"missing_{i:03d}" for i in range(130)]})
        result = self.compile()
        self.assertTrue(result.success, [d.format() for d in result.diagnostics])
        warnings = result.registry["warnings"]
        self.assertEqual(len(warnings), 128)
        self.assertIn("omitted", warnings[-1])
        self.assertTrue(all(len(value.encode("utf-8")) <= 512 for value in warnings))
        _validate_registry_limits(result.registry, _json_bytes(result.registry))

    def test_zip_pack_is_scanned_and_compiled(self) -> None:
        test_dir = self.packs / "test"
        archive = self.packs / "test.zip"
        with zipfile.ZipFile(archive, "w", zipfile.ZIP_DEFLATED) as zf:
            for path in sorted(test_dir.rglob("*")):
                if path.is_file():
                    zf.write(path, path.relative_to(test_dir).as_posix())
        shutil.rmtree(test_dir)
        result = self.compile()
        self.assertTrue(result.success, [d.format() for d in result.diagnostics])
        self.assertIn("test:blue_smoke", [item["id"] for item in result.items])

    def test_failure_preserves_previous_complete_output(self) -> None:
        first = self.compile()
        self.assertTrue(first.success)
        before = _payload_digest_pair(self.output / "behavior_pack", self.output / "resource_pack")
        registry_before = (self.output / "registry.json").read_bytes()
        (self.packs / "default" / "pack.json").write_text("{ broken", encoding="utf-8")
        failed = self.compile()
        self.assertFalse(failed.success)
        self.assertEqual((self.output / "registry.json").read_bytes(), registry_before)
        self.assertEqual(_payload_digest_pair(self.output / "behavior_pack", self.output / "resource_pack"), before)

    def test_m18_release_mode_is_opt_in_for_inherited_items(self) -> None:
        parent = self.packs / "default/data/bedrock_throw/throwables/m18_smoke.json"
        child = self.packs / "test/data/test/throwables/blue_smoke.json"
        for file, expected in [(parent, 0), (child, 1)]:
            data = json.loads(file.read_text(encoding="utf-8"))
            data["effects"]["smoke"]["releaseMode"] = "follow_projectile"
            write_json(file, data)
            result = compile_project(self.root, self.output, base=self.base, host_version="1.0.0",
                                     generate_fn=stub_generate)
            self.assertTrue(result.success, [d.format() for d in result.diagnostics])
            reg = json.loads((self.output / "registry.json").read_text(encoding="utf-8"))
            items = {d["id"]: d for d in reg["items"]}
            self.assertEqual(items["bedrock_throw:m18_smoke"]["rules"]["smokeFollow"], 1)
            self.assertEqual(items["test:blue_smoke"]["rules"]["smokeFollow"], expected)

    def test_cache_reuse_produces_same_tree(self) -> None:
        cache = self.sandbox.path / "cache"
        first = compile_project(
            self.root, self.sandbox.path / "out1", base=self.base, host_version="1.0.0", cache_dir=cache,
            normalize_fn=stub_normalize, generate_fn=stub_generate,
        )
        second = compile_project(
            self.root, self.sandbox.path / "out2", base=self.base, host_version="1.0.0", cache_dir=cache,
            normalize_fn=stub_normalize, generate_fn=stub_generate,
        )
        self.assertTrue(first.success and second.success, [d.format() for r in (first, second) for d in r.diagnostics])
        self.assertFalse(first.cache_hit)
        self.assertTrue(second.cache_hit)
        self.assertEqual(first.cache_key, second.cache_key)
        for name in ("registry.json", "behavior_pack/manifest.json", "resource_pack/manifest.json"):
            self.assertEqual((self.sandbox.path / "out1" / name).read_bytes(), (self.sandbox.path / "out2" / name).read_bytes())

    def test_implementation_digest_covers_full_source_and_frozen_code(self) -> None:
        def variant_a():
            "implementation-a"
        def variant_b():
            "implementation-b"
        self.assertEqual(variant_a.__code__.co_code, variant_b.__code__.co_code)
        empty = self.sandbox.path / "empty"
        empty.mkdir()
        self.assertNotEqual(
            _implementation_digest((variant_a,), source_root=empty, modules=[]),
            _implementation_digest((variant_b,), source_root=empty, modules=[]),
        )

        source_root = self.sandbox.path / "impl"
        source_root.mkdir()
        source_file = source_root / "resources.py"
        source_file.write_text("LIMIT = 1\n", encoding="utf-8")
        before_source = _implementation_digest((), source_root=source_root, modules=[])
        source_file.write_text("LIMIT = 2\n", encoding="utf-8")
        after_source = _implementation_digest((), source_root=source_root, modules=[])
        self.assertNotEqual(before_source, after_source)

        frozen_module = types.ModuleType("tools.btpack.fake_resources")
        frozen_module.__file__ = str(self.sandbox.path / "missing.pyc")
        frozen_module.LIMIT = 1
        before_frozen = _implementation_digest((), source_root=empty, modules=[frozen_module])
        frozen_module.LIMIT = 2
        after_frozen = _implementation_digest((), source_root=empty, modules=[frozen_module])
        self.assertNotEqual(before_frozen, after_frozen)

    def test_cache_misses_when_implementation_digest_changes(self) -> None:
        cache = self.sandbox.path / "cache-impl"
        with patch.object(compiler_module, "_implementation_digest", return_value="a" * 64):
            first = self.compile(output=self.sandbox.path / "impl-out-a", cache=cache)
        with patch.object(compiler_module, "_implementation_digest", return_value="b" * 64):
            second = self.compile(output=self.sandbox.path / "impl-out-b", cache=cache)
        self.assertTrue(first.success and second.success, [d.format() for r in (first, second) for d in r.diagnostics])
        self.assertFalse(first.cache_hit)
        self.assertFalse(second.cache_hit)
        self.assertNotEqual(first.cache_key, second.cache_key)

    def test_manifest_json_error_has_line_and_column_and_no_output(self) -> None:
        (self.packs / "test" / "pack.json").write_text("{\n  \"id\": }\n", encoding="utf-8")
        result = self.compile()
        self.assertFalse(result.success)
        error = next(d for d in result.diagnostics if d.code == "E_JSON")
        self.assertEqual((error.line, error.column), (2, 9))
        self.assertFalse(self.output.exists())

    def test_validate_runs_resource_reference_generation(self) -> None:
        called = []

        def reject_missing_texture(base: Path, roots: dict[str, Path], items: list[dict], output: Path) -> None:
            called.append(True)
            raise ValueError("missing texture test:entity/nope")

        result = validate_project(
            self.root, base=self.base, host_version="1.0.0",
            normalize_fn=stub_normalize, generate_fn=reject_missing_texture,
        )
        self.assertEqual(called, [True])
        self.assertFalse(result.success)
        error = next(d for d in result.diagnostics if d.code == "E_RESOURCE_VALIDATE")
        self.assertIn("missing texture", error.message)


class CliAndCreateTests(unittest.TestCase):
    def setUp(self) -> None:
        self.sandbox = Sandbox()
        self.addCleanup(self.sandbox.cleanup)
        self.root = self.sandbox.path / "mod"
        make_project(self.root)

    def test_validate_cli_json_and_build_alias(self) -> None:
        out, err = io.StringIO(), io.StringIO()
        with patch("tools.btpack.compiler._load_normalize", return_value=stub_normalize), \
             patch("tools.btpack.compiler._load_generate", return_value=stub_generate), \
             redirect_stdout(out), redirect_stderr(err):
            code = cli.main(["validate", "--root", str(self.root), "--base", str(self.root / "base"), "--host-version", "1.0.0", "--json"])
        self.assertEqual(code, 0, err.getvalue())
        payload = json.loads(out.getvalue())
        self.assertTrue(payload["ok"])
        self.assertEqual([p["id"] for p in payload["packs"]], ["default", "test"])

        out, err = io.StringIO(), io.StringIO()
        with patch("tools.btpack.compiler._load_normalize", return_value=stub_normalize), \
             patch("tools.btpack.compiler._load_generate", return_value=stub_generate), \
             redirect_stdout(out), redirect_stderr(err):
            code = cli.main(["build", "--root", str(self.root), "--base", str(self.root / "base"), "--host-version", "1.0.0", "--output", str(self.sandbox.path / "out"), "--quiet"])
        self.assertEqual(code, 0, err.getvalue())
        self.assertTrue((self.sandbox.path / "out" / "registry.json").is_file())

    def test_create_scaffold(self) -> None:
        target = self.root / "packs" / "sample"
        out = io.StringIO()
        with redirect_stdout(out):
            code = cli.main(["create", str(target), "--id", "sample", "--author", "Alice", "--json"])
        self.assertEqual(code, 0)
        manifest = json.loads((target / "pack.json").read_text(encoding="utf-8"))
        item = json.loads((target / "data" / "sample" / "throwables" / "blue_smoke.json").read_text(encoding="utf-8"))
        display = json.loads((target / "assets" / "sample" / "display" / "blue_smoke.json").read_text(encoding="utf-8"))
        self.assertEqual(manifest["id"], "sample")
        self.assertEqual(manifest["authors"], ["Alice"])
        self.assertEqual(manifest["requires"], {"bedrock_throw": ">=1.0.0 <2.0.0"})
        self.assertEqual(item["id"], "sample:blue_smoke")
        self.assertEqual(item["rules"]["smokeVoxels"], 4096)
        self.assertEqual(item["rules"]["smokeHeight"], 5)
        self.assertEqual(item["effects"]["smoke"]["color"], "#438AFF")
        self.assertEqual(display["extends"], "bedrock_throw:m18_smoke")
        again = cli.main(["create", str(target), "--id", "sample"])
        self.assertEqual(again, 1)

        custom = self.root / "packs" / "custom"
        code = cli.main(["create", str(custom), "--id", "custom", "--from", "bedrock_throw:m84_flash"])
        self.assertEqual(code, 0)
        custom_item = json.loads((custom / "data" / "custom" / "throwables" / "blue_smoke.json").read_text(encoding="utf-8"))
        custom_display = json.loads((custom / "assets" / "custom" / "display" / "blue_smoke.json").read_text(encoding="utf-8"))
        self.assertEqual(custom_item["extends"], "bedrock_throw:m84_flash")
        self.assertEqual(custom_display["extends"], "bedrock_throw:m84_flash")
        self.assertEqual(display["icon"], "bedrock_throw:icon/m18_smoke")
        self.assertEqual(display["texture"], "bedrock_throw:entity/m18_smoke")

    def test_frozen_executable_falls_back_to_bundled_default_pack(self) -> None:
        author_root = self.sandbox.path / "author"
        custom = author_root / "packs" / "custom"
        write_json(custom / "pack.json", {
            "format_version": 1, "id": "custom", "name": "Custom", "version": "1.0.0",
            "authors": ["Author"], "type": "resource", "dependencies": {"default": "^1.0.0"},
        })
        bag = compiler_module.DiagnosticBag()
        with patch.object(compiler_module.sys, "frozen", True, create=True), \
             patch.object(compiler_module, "_bundled_root", return_value=REPO):
            packs, _disabled, _order = compiler_module.discover_packs(author_root, bag)
            base = compiler_module.resolve_base(author_root, None)
        self.assertFalse(bag.has_errors(), [d.format() for d in bag.errors])
        self.assertEqual([pack.id for pack in packs], ["custom", "default"])
        self.assertEqual(base, REPO)

        solo_root = self.sandbox.path / "frozen-solo"
        solo = solo_root / "packs" / "solo"
        write_json(solo / "pack.json", {
            "format_version": 1, "id": "solo", "name": "Solo", "version": "1.0.0",
            "authors": ["Author"], "type": "resource", "dependencies": {},
        })
        solo_bag = compiler_module.DiagnosticBag()
        with patch.object(compiler_module.sys, "frozen", True, create=True), \
             patch.object(compiler_module, "_bundled_root", return_value=REPO):
            solo_packs, _disabled, _order = compiler_module.discover_packs(solo_root, solo_bag)
        self.assertFalse(solo_bag.has_errors(), [d.format() for d in solo_bag.errors])
        self.assertEqual([pack.id for pack in solo_packs], ["solo"])

    def test_public_schemas_mirror_host_quantity_and_byte_limits(self) -> None:
        registry = json.loads((REPO / "schemas/registry.schema.json").read_text(encoding="utf-8"))
        self.assertEqual(registry["x-maxSerializedBytes"], 2 * 1024 * 1024)
        self.assertEqual(registry["x-maxCatalogBytes"], 256 * 1024)
        self.assertEqual(registry["properties"]["packs"]["maxItems"], 64)
        self.assertEqual(registry["properties"]["items"]["maxItems"], 64)
        self.assertEqual(registry["properties"]["warnings"]["maxItems"], 128)
        self.assertEqual(registry["properties"]["warnings"]["items"]["maxLength"], 512)
        pack = registry["properties"]["packs"]["items"]["properties"]
        self.assertEqual(pack["authors"]["maxItems"], 32)
        self.assertEqual(pack["authors"]["items"]["x-maxUtf8Bytes"], 128)
        self.assertEqual(pack["description"]["x-maxUtf8Bytes"], 4096)

        manifest = json.loads((REPO / "schemas/pack.schema.json").read_text(encoding="utf-8"))
        self.assertEqual(manifest["properties"]["authors"]["maxItems"], 32)
        self.assertEqual(manifest["properties"]["authors"]["items"]["x-maxUtf8Bytes"], 128)
        self.assertEqual(manifest["properties"]["description"]["x-maxUtf8Bytes"], 4096)

        item = json.loads((REPO / "schemas/item.schema.json").read_text(encoding="utf-8"))
        self.assertEqual(item["x-maxCatalogBytes"], 256 * 1024)
        self.assertEqual(item["properties"]["smoke_particle"]["maxLength"], 127)
        self.assertEqual(item["properties"]["sounds"]["maxProperties"], 128)
        self.assertEqual(item["properties"]["menu"]["properties"]["fields"]["maxItems"], 256)
        self.assertEqual(item["properties"]["physics"]["x-maxJsonBytes"], 64 * 1024)
        self.assertEqual(item["properties"]["effects"]["x-maxJsonBytes"], 96 * 1024)
        self.assertEqual(item["properties"]["display"]["properties"]["sounds"]["maxProperties"], 128)
        self.assertEqual(len(item["properties"]["display"]["properties"]["animation"]["oneOf"]), 2)

    def test_build_single_pack_zip_is_deterministic(self) -> None:
        out1 = self.sandbox.path / "default-a.zip"
        out2 = self.sandbox.path / "default-b.zip"
        first = cli.main(["build", "--pack", str(self.root / "packs" / "default"), "--output", str(out1), "--quiet"])
        second = cli.main(["build", "--pack", str(self.root / "packs" / "default"), "--output", str(out2), "--quiet"])
        self.assertEqual((first, second), (0, 0))
        self.assertEqual(out1.read_bytes(), out2.read_bytes())
        with zipfile.ZipFile(out1) as zf:
            names = zf.namelist()
            self.assertIn("pack.json", names)
            self.assertTrue(all(not name.startswith("/") and ".." not in name.split("/") for name in names))
            self.assertEqual({entry.date_time for entry in zf.infolist()}, {(1980, 1, 1, 0, 0, 0)})


if __name__ == "__main__":
    unittest.main(verbosity=2)
