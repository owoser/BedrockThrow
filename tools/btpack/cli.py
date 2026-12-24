# SPDX-License-Identifier: GPL-3.0-only
"""Command line interface for the BedrockThrow throw-pack compiler."""
from __future__ import annotations

import argparse
import json
from pathlib import Path
import sys
from typing import Any, Sequence

from .compiler import (
    ITEM_ID_RE,
    PACK_ID_RE,
    build_pack_zip,
    compile_project,
    validate_project,
)


def _json_dump(value: Any) -> str:
    return json.dumps(value, ensure_ascii=False, indent=2, sort_keys=True) + "\n"


def _print_diagnostics(diagnostics: Sequence[Any], *, stream: Any = sys.stderr, include_warnings: bool = True) -> None:
    for diagnostic in diagnostics:
        if diagnostic.is_error or include_warnings:
            print(diagnostic.format(), file=stream)


def _path_argument(value: str) -> Path:
    return Path(value).expanduser()


def default_root() -> Path:
    """Use the executable directory for frozen releases and cwd for source runs."""
    if getattr(sys, "frozen", False):
        return Path(sys.executable).resolve().parent
    return Path.cwd()


def _add_compile_arguments(parser: argparse.ArgumentParser) -> None:
    parser.add_argument("--root", type=_path_argument, default=default_root(), help="throw-pack root containing packs/ (default: exe directory when frozen)")
    parser.add_argument("--output", required=True, type=_path_argument, help="complete output directory")
    parser.add_argument("--base", type=_path_argument, help="directory containing behavior_pack/ and resource_pack/ templates")
    parser.add_argument("--cache", type=_path_argument, help="optional content-addressed cache directory")
    parser.add_argument("--host-version", help="override the BedrockThrow runtime version from version.lua")
    parser.add_argument("--json", action="store_true", help="print a machine-readable result summary")
    parser.add_argument("--quiet", action="store_true", help="suppress non-error output")


def _add_validation_arguments(parser: argparse.ArgumentParser) -> None:
    parser.add_argument("source", nargs="?", type=_path_argument, help="pack root (alternative to --root)")
    parser.add_argument("--root", type=_path_argument, default=default_root(), help="throw-pack root containing packs/ (default: exe directory when frozen)")
    parser.add_argument("--base", type=_path_argument, help="directory containing behavior_pack/ and resource_pack/ templates")
    parser.add_argument("--host-version", help="override the BedrockThrow runtime version")
    parser.add_argument("--json", action="store_true", help="print diagnostics as JSON")


def _root_from_args(args: argparse.Namespace) -> Path | None:
    source = getattr(args, "source", None)
    if source is not None:
        return source
    root = getattr(args, "root", None)
    return root if root is not None else default_root()


def _compile_result_summary(result: Any) -> dict[str, Any]:
    return {
        "ok": result.success,
        "packs": len(result.packs),
        "items": len(result.items),
        "output": str(result.output) if result.output else None,
        "cache_key": result.cache_key,
        "cache_hit": result.cache_hit,
        "diagnostics": [d.to_dict() for d in result.diagnostics],
    }


def _command_compile(args: argparse.Namespace) -> int:
    result = compile_project(
        args.root,
        args.output,
        base=args.base,
        host_version=args.host_version,
        cache_dir=args.cache,
    )
    _print_diagnostics(result.diagnostics, include_warnings=not args.quiet)
    if args.json:
        print(_json_dump(_compile_result_summary(result)), end="")
    elif not args.quiet:
        if result.success:
            print(f"compiled {len(result.packs)} pack(s), {len(result.items)} item(s) -> {result.output}")
            if result.cache_hit:
                print("cache hit")
        else:
            print("compile failed; previous complete output was preserved", file=sys.stderr)
    return 0 if result.success else 1


def _command_build(args: argparse.Namespace) -> int:
    if args.pack is not None:
        result = build_pack_zip(args.pack, args.output, host_version=args.host_version)
        _print_diagnostics(result.diagnostics, include_warnings=not args.quiet)
        if args.json:
            summary = {
                "ok": result.success,
                "mode": "pack",
                "pack": str(result.pack),
                "output": str(result.output),
                "diagnostics": [d.to_dict() for d in result.diagnostics],
            }
            print(_json_dump(summary), end="")
        elif not args.quiet:
            if result.success:
                print(f"published pack archive -> {result.output}")
            else:
                print("pack archive build failed", file=sys.stderr)
        return 0 if result.success else 1
    root = args.root if args.root is not None else default_root()
    result = compile_project(
        root,
        args.output,
        base=args.base,
        host_version=args.host_version,
        cache_dir=args.cache,
    )
    _print_diagnostics(result.diagnostics, include_warnings=not args.quiet)
    if args.json:
        print(_json_dump(_compile_result_summary(result)), end="")
    elif not args.quiet:
        if result.success:
            print(f"compiled {len(result.packs)} pack(s), {len(result.items)} item(s) -> {result.output}")
        else:
            print("build failed; previous complete output was preserved", file=sys.stderr)
    return 0 if result.success else 1


def _command_validate(args: argparse.Namespace) -> int:
    root = _root_from_args(args)
    if root is None:
        print("validate requires a source path or --root", file=sys.stderr)
        return 2
    result = validate_project(root, base=args.base, host_version=args.host_version)
    _print_diagnostics(result.diagnostics, include_warnings=True)
    if args.json:
        summary = {
            "ok": result.success,
            "packs": [pack.registry_info for pack in result.packs],
            "items": [item.get("id") for item in result.items],
            "diagnostics": [d.to_dict() for d in result.diagnostics],
        }
        print(_json_dump(summary), end="")
    elif result.success:
        print(f"valid: {len(result.packs)} pack(s), {len(result.items)} item(s)")
    return 0 if result.success else 1


def _command_inspect(args: argparse.Namespace) -> int:
    root = _root_from_args(args)
    if root is None:
        print("inspect requires a source path or --root", file=sys.stderr)
        return 2
    result = validate_project(root, base=args.base, host_version=args.host_version)
    summary = {
        "ok": result.success,
        "root": str(result.root),
        "packs": [
            {
                **pack.registry_info,
                "type": pack.type,
                "namespace": pack.namespace,
                "requires": pack.requires,
                "source": pack.source_name,
            }
            for pack in result.packs
        ],
        "items": [
            {
                "id": item.get("id"),
                "pack": item.get("pack"),
                "kind": item.get("kind"),
                "name": item.get("name"),
                "flight": item.get("flight"),
            }
            for item in result.items
        ],
        "diagnostics": [d.to_dict() for d in result.diagnostics],
    }
    print(_json_dump(summary), end="")
    return 0 if result.success else 1


def _blue_smoke_files(pack_id: str, pack_name: str, version: str, authors: list[str], source_item: str) -> dict[str, Any]:
    display_namespace = pack_id
    item_id = f"{display_namespace}:blue_smoke"
    pack_manifest = {
        "format_version": 1,
        "id": pack_id,
        "name": pack_name,
        "version": version,
        "authors": authors,
        "description": "自定义投掷包示例",
        "type": "content",
        "requires": {"bedrock_throw": ">=0.4.0 <0.5.0"},
        "dependencies": {"default": "^1.1.0"},
    }
    if source_item == "bedrock_throw:m18_smoke":
        definition = {
            "id": item_id,
            "extends": source_item,
            "name": "蓝色烟雾弹",
            "kind": "smoke",
            "item": {"max_stack_size": 8, "creative_group": "equipment"},
            "rules": {
                "smokeRadius": 6, "smokeLife": 18, "smokeVoxelSize": 0.5,
                "smokeHeight": 3.5, "smokeVoxels": 4096, "smokeActive": 8,
            },
            "trigger": "impact",
            "effects": {"smoke": {"radius": 6, "duration": 18, "color": "#438AFF"}},
            "display": item_id,
            "menu": {
                "visible": True,
                "order": 10,
                "fields": [{
                    "path": "effects.smoke.radius", "label": "半径", "control": "slider",
                    "min": 1, "max": 12, "step": 0.5,
                }],
            },
        }
        display = {
            "id": item_id,
            "extends": source_item,
            # Reuse the existing official M18 textures so create -> compile works without author assets.
            "icon": "bedrock_throw:icon/m18_smoke",
            "texture": "bedrock_throw:entity/m18_smoke",
        }
    else:
        definition = {
            "id": item_id,
            "extends": source_item,
            "name": "自定义投掷物",
            "display": item_id,
        }
        display = {"id": item_id, "extends": source_item}
    return {
        "pack.json": pack_manifest,
        f"data/{display_namespace}/throwables/blue_smoke.json": definition,
        f"assets/{display_namespace}/display/blue_smoke.json": display,
    }


def _command_create(args: argparse.Namespace) -> int:
    target: Path | None = args.target
    if target is None:
        pack_id = args.id or "test"
        root = args.root if args.root is not None else default_root()
        target = root / "packs" / pack_id
    pack_id = args.id or target.name
    if not PACK_ID_RE.fullmatch(pack_id):
        print(f"invalid pack id {pack_id!r}; expected ^[a-z][a-z0-9_]{{0,31}}$", file=sys.stderr)
        return 2
    if target.exists() and not args.force:
        print(f"refusing to overwrite existing path {target}; pass --force to replace scaffold files", file=sys.stderr)
        return 1
    if target.exists() and (target.is_symlink() or not target.is_dir()):
        print(f"target is not a regular directory: {target}", file=sys.stderr)
        return 1
    source_item = args.source_item
    if not ITEM_ID_RE.fullmatch(source_item):
        print(f"invalid --from item id {source_item!r}", file=sys.stderr)
        return 2
    authors = args.author or ["BedrockThrow"]
    files = _blue_smoke_files(pack_id, args.name, args.version, authors, source_item)
    try:
        for relative, data in files.items():
            path = target.joinpath(*relative.split("/"))
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_text(json.dumps(data, ensure_ascii=False, indent=2, sort_keys=True) + "\n", encoding="utf-8", newline="\n")
    except OSError as exc:
        print(f"cannot create scaffold: {exc}", file=sys.stderr)
        return 1
    if args.json:
        print(_json_dump({"ok": True, "path": str(target), "files": sorted(files)}), end="")
    else:
        print(f"created {pack_id}:blue_smoke scaffold in {target}")
    return 0


def build_parser() -> argparse.ArgumentParser:
    parser = argparse.ArgumentParser(prog="python -m tools.btpack", description="BedrockThrow throw-pack compiler")
    subparsers = parser.add_subparsers(dest="command", required=True)

    compile_parser = subparsers.add_parser("compile", help="compile packs and publish registry/BP/RP output")
    _add_compile_arguments(compile_parser)
    compile_parser.set_defaults(handler=_command_compile)

    build_parser = subparsers.add_parser("build", help="compile a root or publish one pack directory as a ZIP")
    _add_compile_arguments(build_parser)
    build_parser.add_argument("--pack", type=_path_argument, help="single pack directory to validate and publish as --output FILE.zip")
    build_parser.set_defaults(handler=_command_build)

    validate_parser = subparsers.add_parser("validate", help="validate packs without writing output")
    _add_validation_arguments(validate_parser)
    validate_parser.set_defaults(handler=_command_validate)

    inspect_parser = subparsers.add_parser("inspect", help="inspect resolved pack and item metadata")
    _add_validation_arguments(inspect_parser)
    inspect_parser.set_defaults(handler=_command_inspect)

    create_parser = subparsers.add_parser("create", help="create the test:blue_smoke scaffold")
    create_parser.add_argument("target", nargs="?", type=_path_argument, help="new pack directory")
    create_parser.add_argument("--root", type=_path_argument, help="project root; pack is created under packs/<id>")
    create_parser.add_argument("--id", help="pack id (defaults to target directory name)")
    create_parser.add_argument("--name", default="测试投掷包")
    create_parser.add_argument("--version", default="1.0.0")
    create_parser.add_argument("--from", dest="source_item", default="bedrock_throw:m18_smoke", metavar="NAMESPACE:ITEM", help="base item to inherit (default: bedrock_throw:m18_smoke)")
    create_parser.add_argument("--author", action="append", help="author name; may be repeated")
    create_parser.add_argument("--force", action="store_true", help="replace scaffold files in an existing pack directory")
    create_parser.add_argument("--json", action="store_true")
    create_parser.set_defaults(handler=_command_create)
    return parser


def main(argv: Sequence[str] | None = None) -> int:
    # Frozen Windows builds otherwise use the local ANSI code page for pipes
    # and log files. Keep native console handling and embedded callers intact.
    if argv is None:
        for stream in (sys.stdout, sys.stderr):
            if hasattr(stream, "reconfigure") and not stream.isatty():
                stream.reconfigure(encoding="utf-8", errors="backslashreplace")
    parser = build_parser()
    args = parser.parse_args(list(argv) if argv is not None else None)
    try:
        return int(args.handler(args))
    except KeyboardInterrupt:
        print("interrupted", file=sys.stderr)
        return 130
    except SystemExit:
        raise
    except Exception as exc:
        print(f"internal error: {type(exc).__name__}: {exc}", file=sys.stderr)
        return 1
