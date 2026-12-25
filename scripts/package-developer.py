#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Build the minimal BedrockThrow developer ZIP from tracked files and a client mcmod."""
from __future__ import annotations

import argparse
import json
from pathlib import Path
import re
import sys
import zipfile

ROOT = Path(__file__).resolve().parents[1]

SCHEMAS = (
    "schemas/item.schema.json",
    "schemas/pack.schema.json",
    "schemas/registry.schema.json",
    "schemas/rules.json",
)
EXAMPLES = (
    "examples/packs/resource_override/assets/resource_override/textures/entity/blue_alt.png",
    "examples/packs/resource_override/assets/resource_override/textures/items/blue_alt.png",
    "examples/packs/resource_override/pack.json",
    "examples/packs/resource_override/patches/blue_smoke.json",
    "examples/packs/rule_override/pack.json",
    "examples/packs/rule_override/patches/blue_smoke.json",
    "examples/packs/test/assets/test/display/blue_smoke.json",
    "examples/packs/test/assets/test/textures/entity/blue_smoke.png",
    "examples/packs/test/assets/test/textures/items/blue_smoke.png",
    "examples/packs/test/data/test/recipes/blue_smoke.json",
    "examples/packs/test/data/test/throwables/blue_smoke.json",
    "examples/packs/test/pack.json",
)

QUICKSTART = r"""BedrockThrow @VERSION@ 开发者包
在 PowerShell 当前目录中运行：
.\btpack.exe create --root . --id demo
.\btpack.exe validate --root .
.\btpack.exe compile --root . --output .\out
.\btpack.exe build --pack .\packs\demo --output .\demo.zip
验证三份可编辑示例：
.\btpack.exe validate .\examples --json
.\btpack.exe compile --root .\examples --output .\out-examples
修改位置：examples\packs\test 的 data 与 assets；rule_override 改 patches，resource_override 改 patches 与 assets，字段参考 schemas\。
rule_override 和 resource_override 依赖 default 与 test，需与 test 一并加载。
将包目录或 ZIP 放到 BedrockThrow 的 packs\ 下，重启客户端或服务器后生效。
完整教程见项目文档站的附属包开发章节。
许可与来源见 LICENSES\。
"""

THIRD_PARTY_NOTICE = r"""# 来源与许可

- BedrockThrow 项目代码（含 `btpack.exe`）由 BedrockThrow contributors 按 [GPL-3.0-only](GPL-3.0-only.txt) 发布。
- 内置默认包、基础模板，以及 `schemas/`、`examples/` 中的项目原创数据、模型、贴图与说明由 BedrockThrow contributors 按 [CC BY 4.0](CC-BY-4.0.txt) 发布。再分发时请保留署名与许可文本，并注明所作修改。
- `btpack.exe` 打包了 Python 运行时与 PyInstaller，许可全文见 [btpack-LICENSE.txt](btpack-LICENSE.txt)。
- 项目维护者提供的参考图和物品图标已用于内置资源，打火机及后续模型附件为项目原创。本开发包不包含完整源码、SDK 或文档站。

## 内置音频素材

以下录音与原始素材采用 [CC0 1.0](https://creativecommons.org/publicdomain/zero/1.0/)。项目制作的剪辑、合成与混音中可受保护的新增部分按 CC BY 4.0 提供。

| 来源 | 作者 | 使用位置 |
| --- | --- | --- |
| [Grenade with Pin Handling](https://freesound.org/people/loganzsound/sounds/876008/) | loganzsound | 插销、回插、握片、拉环、取出与收回 |
| [zippo lighter](https://freesound.org/people/getwecked/sounds/765086/) | getwecked | 开盖、滚轮、火星与合盖 |
| [small metal object fall](https://freesound.org/people/nicktermer/sounds/259553/) | nicktermer | 金属碰撞与握片落地 |
| [m67_fragmentation_grenade_explosion_2.flac](https://freesound.org/people/qubodup/sounds/67470/) | qubodup | M67、M84 爆炸 |
| [Bottle Slosh 2](https://freesound.org/people/alegemaate/sounds/667273/) | alegemaate | 晃动、泼洒与落水 |
| [Breaking a glass bottle](https://freesound.org/people/dasebr/sounds/212698/) | dasebr | 瓶身破碎 |
| [Fire Crackling 01.wav](https://freesound.org/people/kingsrow/sounds/181563/) | kingsrow | 点火、瓶口轻响与地面火区 |
| [Blowing out a candle](https://freesound.org/people/tlcolbe/sounds/406646/) | tlcolbe | 收回燃烧瓶时吹灭 |
| [Pressure Hiss](https://freesound.org/people/unfa/sounds/211096/) | unfa | 放烟与火区熄灭 |
| [RPG Audio](https://kenney.nl/assets/rpg-audio) | Kenney Vleugels | 衣袖、取出、收回、碰撞与滚动 |
"""


def read_version() -> str:
    text = (ROOT / "version.lua").read_text(encoding="utf-8-sig")
    match = re.search(r'BT_VERSION\s*=\s*["\']([^"\']+)["\']', text)
    if not match:
        raise ValueError("version.lua does not declare BT_VERSION")
    return match.group(1)


def read_repo_file(rel: str) -> bytes:
    path = ROOT / rel
    if not path.is_file():
        raise ValueError(f"missing required repository file: {rel}")
    return path.read_bytes()


def read_client(client: Path, version: str) -> tuple[bytes, bytes]:
    if not client.is_file():
        raise ValueError(f"client mcmod not found: {client}")
    with zipfile.ZipFile(client) as archive:
        names = archive.namelist()
        for name in ("manifest.json", "btpack.exe", "btpack-LICENSE.txt"):
            count = names.count(name)
            if count != 1:
                raise ValueError(f"client mcmod must contain exactly one {name} (found {count})")
        manifest = json.loads(archive.read("manifest.json").decode("utf-8-sig"))
        if not isinstance(manifest, dict) or manifest.get("name") != "BedrockThrow":
            raise ValueError("client mcmod manifest name must be BedrockThrow")
        if manifest.get("platform") != "client":
            raise ValueError("client mcmod manifest platform must be client")
        if manifest.get("version") != version:
            raise ValueError(
                f"client mcmod version {manifest.get('version')!r} does not match version.lua {version!r}"
            )
        executable = archive.read("btpack.exe")
        license_text = archive.read("btpack-LICENSE.txt")
        if not executable or not license_text:
            raise ValueError("client mcmod contains an empty btpack asset")
        return executable, license_text


def build_files(client: Path, version: str) -> dict[str, bytes]:
    executable, btpack_license = read_client(client, version)
    gpl_path = ROOT / "LICENSES/GPL-3.0-only.txt"
    if not gpl_path.is_file():
        gpl_path = ROOT / "LICENSE"
    if not gpl_path.is_file():
        raise ValueError("missing GPL-3.0-only license text")
    files = {
        "btpack.exe": executable,
        "快速开始.txt": QUICKSTART.replace("@VERSION@", version).encode("utf-8"),
        "LICENSES/GPL-3.0-only.txt": gpl_path.read_bytes(),
        "LICENSES/CC-BY-4.0.txt": read_repo_file("LICENSES/CC-BY-4.0.txt"),
        "LICENSES/btpack-LICENSE.txt": btpack_license,
        "LICENSES/THIRD_PARTY_NOTICES.md": THIRD_PARTY_NOTICE.encode("utf-8"),
    }
    files.update({rel: read_repo_file(rel) for rel in (*SCHEMAS, *EXAMPLES)})
    if len(files) != 22:
        raise AssertionError(f"internal allowlist mismatch: {len(files)} files")
    return files


def write_archive(output: Path, files: dict[str, bytes]) -> None:
    if output.exists():
        raise ValueError(f"refusing to overwrite existing output: {output}")
    output.parent.mkdir(parents=True, exist_ok=True)
    try:
        raw = output.open("xb")
    except FileExistsError as exc:
        raise ValueError(f"refusing to overwrite existing output: {output}") from exc
    try:
        with raw, zipfile.ZipFile(raw, "w", compression=zipfile.ZIP_DEFLATED, compresslevel=9) as archive:
            for name in sorted(files):
                info = zipfile.ZipInfo(name, date_time=(1980, 1, 1, 0, 0, 0))
                info.compress_type = zipfile.ZIP_DEFLATED
                info.create_system = 0
                info.external_attr = 0o100644 << 16
                archive.writestr(info, files[name], compress_type=zipfile.ZIP_DEFLATED, compresslevel=9)
    except Exception:
        output.unlink(missing_ok=True)
        raise


def main() -> int:
    parser = argparse.ArgumentParser(description="Build the minimal BedrockThrow developer ZIP.")
    parser.add_argument("--client", required=True, type=Path, help="same-version BedrockThrow client .mcmod")
    parser.add_argument("--output", required=True, type=Path, help="new developer ZIP path (must not exist)")
    args = parser.parse_args()
    try:
        version = read_version()
        files = build_files(args.client.resolve(), version)
        output = args.output.resolve()
        write_archive(output, files)
    except (OSError, ValueError, KeyError, json.JSONDecodeError, zipfile.BadZipFile) as exc:
        print(f"package-developer: {exc}", file=sys.stderr)
        return 1
    print(f"wrote {output} ({output.stat().st_size} bytes, {len(files)} files, version {version})")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
