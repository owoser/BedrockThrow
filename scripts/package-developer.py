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
在线指南 https://owoser.github.io/BedrockThrow/development/tutorial-first-pack.html
在解压目录打开 PowerShell，按顺序运行以下命令创建 demo 包并完成校验、编译和打包。
.\btpack.exe create --root . --id demo
.\btpack.exe validate --root .
.\btpack.exe compile --root . --output .\out
.\btpack.exe build --pack .\packs\demo --output .\demo.zip

修改 packs\demo 下的定义后，重新运行上面的校验、编译和打包命令。
再校验并编译三份可编辑示例。
.\btpack.exe validate .\examples --json
.\btpack.exe compile --root .\examples --output .\out-examples

修改示例的入口在 examples\packs，字段参考 schemas\。
rule_override 和 resource_override 依赖 default 与 test，使用时需与 test 一并加载。
将 demo.zip 放入 mods\BedrockThrow\packs\，然后重启客户端或服务器生效。
许可与来源见 LICENSES\。
"""

DEVELOPER_NOTICE_INTRO = r"""# 来源与许可

- `btpack.exe` 所含 BedrockThrow 项目工具与脚本由 BedrockThrow contributors 按 [GPL-3.0-only](GPL-3.0-only.txt) 发布。本开发包不包含完整源码、SDK 或文档站。
- 文档、自有资源包、行为包、模型工程和美术素材采用 [CC BY 4.0](CC-BY-4.0.txt)。署名使用 BedrockThrow contributors，标明仓库 `owoser/BedrockThrow` 及所作修改。原文件映射见仓库 `docs/MODELING.md`。本包不对 `schemas/` 或未注明许可的配套数据额外授予许可。
- `btpack.exe` 的打包环境包含 Python 与 PyInstaller，许可全文见 [btpack-LICENSE.txt](btpack-LICENSE.txt)。构建依赖 LeviLamina 26.60.14 与 levibuildscript 0.6.2，按各自上游许可使用。Minecraft 客户端、BDS、加载器运行库、BeDD、Blockbench、辅助 Skill、TaCZ 代码及枪包、其他模组均不随本包分发。
"""


def developer_notice() -> str:
    source = (ROOT / "THIRD_PARTY_NOTICES.md").read_text(encoding="utf-8")
    start = source.find("## 声音素材")
    if start < 0:
        raise ValueError("THIRD_PARTY_NOTICES.md is missing the voice-source section")
    end = source.find("\n在仓库根目录", start)
    if end < 0:
        raise ValueError("THIRD_PARTY_NOTICES.md voice-source section boundary not found")
    voice = source[start:end].rstrip()
    return DEVELOPER_NOTICE_INTRO.rstrip() + "\n\n" + voice + "\n"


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
        "LICENSES/THIRD_PARTY_NOTICES.md": developer_notice().encode("utf-8"),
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
