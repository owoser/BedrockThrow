# SPDX-License-Identifier: GPL-3.0-only
"""Validate clean installations of both released archives, including the bundled CLI."""
from pathlib import Path
import hashlib
import json
import subprocess
import sys
import tempfile
import tomllib
from zipfile import ZipFile, ZIP_DEFLATED

OFFICIAL = {"bedrock_throw:" + name for name in ("m67_frag", "m18_smoke", "m84_flash", "molotov")}


def load(file):
    return json.loads(file.read_text(encoding="utf-8-sig"))


def tree(path):
    return {p.relative_to(path).as_posix(): hashlib.sha256(p.read_bytes()).hexdigest()
            for p in path.rglob("*") if p.is_file()}


def unpack(file, dest, prefix):
    with ZipFile(file) as archive:
        names = archive.namelist()
        assert len(names) == len(set(names))
        for name in names:
            assert ".." not in name and "\\" not in name and ":" not in name and not name.startswith("/")
            assert not name.endswith((".pdb", ".bbmodel", ".log", ".env"))
            assert "/source/" not in name and "cache/" not in name and "tests/" not in name
        archive.extractall(dest)
    mod = dest / prefix
    assert (mod / "BedrockThrow.dll").stat().st_size > 0
    assert (mod / "btpack.exe").is_file() and (mod / "btpack-LICENSE.txt").is_file()
    notice = Path(__file__).resolve().parent.parent / "LICENSES" / "HologramLib-MIT.txt"
    assert (mod / "HologramLib-MIT.txt").read_bytes() == notice.read_bytes()
    assert (mod / "packs/default/pack.json").is_file()
    return mod


def run(mod, *args, ok=True):
    proc = subprocess.run([str(mod / "btpack.exe"), *map(str, args)], cwd=mod.parent,
                          capture_output=True, timeout=80)
    assert (proc.returncode == 0) == ok, (args, proc.returncode, proc.stderr[-1200:], proc.stdout[-1200:])
    return proc.stdout.decode("utf-8")


def check_output(output, ids):
    doc = load(output / "registry.json")
    items = {row["id"]: row for row in doc["items"]}
    assert set(items) == ids and len(items) == len(doc["items"])
    bp, rp = output / "behavior_pack", output / "resource_pack"
    b, r = [load(p / "manifest.json") for p in (bp, rp)]
    assert {"uuid": r["header"]["uuid"], "version": r["header"]["version"]} in b["dependencies"]
    for folder, key, expected in ((bp / "items", "item", ids), (rp / "attachables", "attachable", ids),
                                  (bp / "entities", "entity", {x["flight"] for x in items.values()}),
                                  (rp / "entity", "client_entity", {x["flight"] for x in items.values()})):
        actual = [load(p)["minecraft:" + key]["description"]["identifier"] for p in folder.rglob("*.json")]
        assert set(actual) == expected and len(actual) == len(expected), (folder, actual, expected)
    for file in ("animations/hold.animation.json", "render_controllers/player_arms.json"):
        content = (rp / file).read_text(encoding="utf8")
        assert all(item_id in content for item_id in ids), file
    return items


def exercise(mod):
    output = mod / "cache/compiled"
    compile_args = ("compile", "--root", mod, "--output", output)
    run(mod, *compile_args)
    default_items = check_output(output, OFFICIAL)
    assert not default_items["bedrock_throw:m18_smoke"].get("smoke_particle")
    smoke = default_items["bedrock_throw:m18_smoke"]["rules"]
    assert smoke["smokeFollow"] == smoke["smokeRetain"] == smoke["smokeEmitter"] == 1
    assert smoke["smokeResidual"] == 3
    assert (smoke["smokeRadius"], smoke["smokeHeight"], smoke["smokeVoxels"]) == (6, 5, 4096)
    for short, bounce, friction in [("m67_frag", .24, .38), ("m18_smoke", .12, .48), ("m84_flash", .18, .42)]:
        vals = default_items["bedrock_throw:" + short]["rules"]
        assert (vals["bounce"], vals["friction"], vals["waterBounce"]) == (bounce, friction, 0)
    fire = default_items["bedrock_throw:molotov"]["rules"]
    assert (fire["ceilingFire"], fire["ceilingRadius"], fire["ceilingLife"], fire["ceilingLight"]) == (1, 2, 4, 1)
    baseline = tree(output)
    run(mod, "create", "--root", mod, "--id", "test")
    custom = mod / "packs/test"
    definition = custom / "data/test/throwables/blue_smoke.json"
    assert definition.is_file()
    validation = json.loads(run(mod, "validate", "--root", mod, "--json"))
    assert validation["ok"] and "test:blue_smoke" in validation["items"]
    names = {pack["id"]: pack["name"] for pack in validation["packs"]}
    assert names["test"] == load(custom / "pack.json")["name"] == "测试投掷包"
    run(mod, *compile_args)
    ids = OFFICIAL | {"test:blue_smoke"}
    items = check_output(output, ids)
    custom_item = items["test:blue_smoke"]
    assert custom_item["flight"] == "test:blue_smoke_flight"
    assert custom_item["rules"]["smokeLife"] == 18
    assert custom_item["rules"]["smokeHeight"] == 5
    assert custom_item["rules"]["smokeFollow"] == 0
    assert items["bedrock_throw:m18_smoke"]["rules"]["smokeLife"] != 18
    assert custom_item["smoke_particle"].startswith("test:")
    staged = tree(output)
    assert staged["resource_pack/manifest.json"] != baseline["resource_pack/manifest.json"]
    run(mod, *compile_args)
    assert tree(output) == staged, "repeated compile changed output bytes"
    data = load(definition)
    data["effects"]["smoke"]["duration"] = 17
    if "smokeLife" in data.get("rules", {}):
        data["rules"]["smokeLife"] = 17
    if "smokeHeight" in data.get("rules", {}):
        data["rules"]["smokeHeight"] = 3.5
    definition.write_text(json.dumps(data), encoding="utf8")
    run(mod, *compile_args)
    modified = check_output(output, ids)
    assert modified["test:blue_smoke"]["rules"]["smokeLife"] == 17
    assert modified["test:blue_smoke"]["rules"]["smokeHeight"] == 3.5
    assert modified["bedrock_throw:m18_smoke"]["rules"]["smokeHeight"] == 5
    assert tree(output / "resource_pack") == {k[14:]: v for k, v in staged.items() if k.startswith("resource_pack/")}
    with ZipFile(mod / "packs/test.zip", "w", ZIP_DEFLATED) as archive:
        for file in custom.rglob("*"):
            if file.is_file():
                archive.write(file, file.relative_to(custom))
    previous = tree(output)
    run(mod, *compile_args, ok=False)
    assert tree(output) == previous, "failed duplicate install changed working output"
    custom.rename(mod / "outside-test")
    run(mod, *compile_args)
    check_output(output, ids)
    config = mod / "config/packs.json"
    config.parent.mkdir(exist_ok=True)
    config.write_text('{"disabled":["test"]}', encoding="utf8")
    run(mod, *compile_args)
    check_output(output, OFFICIAL)
    assert "test:blue_smoke" not in (output / "resource_pack/animations/hold.animation.json").read_text()
    print("PASS installed CLI, fifth item, rule-only change, stability, rollback, ZIP and disable")


def check_lip(version):
    root = Path(__file__).resolve().parents[1]
    manifest = tomllib.loads((root / "lip.toml").read_text(encoding="utf8"))
    assert manifest["format"] == 4 and manifest["version"] == version
    assert manifest["id"] == "github.com/owoser/BedrockThrow"
    logo = "website/public/brand/hero.jpg"
    assert manifest["info"]["logo"] == f"https://raw.githubusercontent.com/owoser/BedrockThrow/v{version}/{logo}"
    assert (root / logo).is_file()
    entries = manifest["variants"][""]
    assert sorted(entry["side"] for entry in entries) == ["client", "server"]
    for entry in entries:
        side = entry["side"]
        assert entry["platform"] == "win-x64"
        assert entry["deps"]["github.com/LiteLDev/LeviLamina"] == ">=26.60.14 <26.61.0"
        asset, = entry["assets"]
        ext = "mcmod" if side == "client" else "zip"
        assert asset["type"] == ext
        url, = asset["urls"]
        assert url.replace("{{id}}", manifest["id"]).replace("{{version}}", version) == (
            f"https://{manifest['id']}/releases/download/v{version}/BedrockThrow-{side}-v{version}.{ext}"
        )
        if side == "server":
            assert asset["place"] == [{"src": "BedrockThrow/", "dest": "mods/BedrockThrow/"}]
    print("PASS Lip metadata, loader range, side selection and release URLs")


def main(client, server):
    with tempfile.TemporaryDirectory(prefix="BT 发行验收 ") as tmp:
        path = Path(tmp)
        a = unpack(client, path / "client", "")
        b = unpack(server, path / "server", "BedrockThrow")
        versions = [load(p / "manifest.json") for p in (a, b)]
        assert [v["platform"] for v in versions] == ["client", "server"]
        assert versions[0]["version"] == versions[1]["version"]
        check_lip(versions[0]["version"])
        for name in ("base", "packs"):
            assert tree(a / name) and tree(a / name) == tree(b / name)
        assert (a / "btpack.exe").read_bytes() == (b / "btpack.exe").read_bytes()
        print("PASS dual artifacts", versions[0]["version"], len(tree(a / "base")), "shared base files")
        exercise(a)


if __name__ == "__main__":
    main(*sys.argv[1:])
