# SPDX-License-Identifier: GPL-3.0-only
"""Compile BedrockThrow 0.3.1 Throw Pack definitions into Bedrock BP/RP files.

Only Python's standard library is used. The caller supplies the base BP/RP
template, extracted pack roots keyed by namespace, and normalized item
definitions. This module writes only inside ``output`` and updates
``item["sounds"]`` / ``item["smoke_particle"]`` in place.
"""
from __future__ import annotations

from copy import deepcopy
import json
from pathlib import Path, PurePosixPath
import re
import shutil
from typing import Any, Iterable


FORMAT_VERSION = 1
_ID_RE = re.compile(r"^[a-z0-9_]+:[a-z0-9_]+$")
_NS_RE = re.compile(r"^[a-z0-9_]+$")
_COLOR_RE = re.compile(r"^#([0-9a-fA-F]{3}|[0-9a-fA-F]{6}|[0-9a-fA-F]{8})$")
_IMAGE_EXTENSIONS = {".png", ".tga", ".jpg", ".jpeg"}
_AUDIO_EXTENSIONS = {".ogg", ".wav", ".fsb", ".mp3"}

KINDS = ("frag", "smoke", "flash", "bottle")
DEFAULT_FLIGHT = {
    "bedrock_throw:m67_frag": "bedrock_throw:m67_flight",
    "bedrock_throw:m18_smoke": "bedrock_throw:m18_flight",
    "bedrock_throw:m84_flash": "bedrock_throw:m84_flight",
    "bedrock_throw:molotov": "bedrock_throw:molotov_flight",
}

BASE_DISPLAY = {
    "frag": {
        "icon": "bedrock_throw_m67_frag",
        "texture": "textures/entity/bedrock_throw/m67_frag_default",
        "model": {
            "held": "geometry.bedrock_throw.m67_frag",
            "flight": "geometry.bedrock_throw.m67_flight",
        },
        "animation": {"profile": "frag"},
    },
    "smoke": {
        "icon": "bedrock_throw_m18_smoke",
        "texture": "textures/entity/bedrock_throw/m18_smoke_default",
        "model": {
            "held": "geometry.bedrock_throw.m18_smoke",
            "flight": "geometry.bedrock_throw.m18_flight",
        },
        "animation": {"profile": "smoke"},
    },
    "flash": {
        "icon": "bedrock_throw_m84_flash",
        "texture": "textures/entity/bedrock_throw/m84_flash_default",
        "model": {
            "held": "geometry.bedrock_throw.m84_flash",
            "flight": "geometry.bedrock_throw.m84_flight",
        },
        "animation": {"profile": "flash"},
    },
    "bottle": {
        "icon": "bedrock_throw_molotov",
        "texture": "textures/entity/bedrock_throw/molotov_default",
        "model": {
            "held": "geometry.bedrock_throw.molotov",
            "flight": "geometry.bedrock_throw.molotov_flight",
        },
        "animation": {"profile": "bottle"},
    },
}

KIND_AUDIO = {
    "frag": ("draw_frag", "stow_frag"),
    "smoke": ("draw_smoke", "stow_smoke"),
    "flash": ("draw_flash", "stow_flash"),
    "bottle": ("draw_bottle", "stow_bottle"),
}

COMMON_CUES = (
    "draw_frag", "draw_smoke", "draw_flash", "draw_bottle",
    "stow_frag", "stow_smoke", "stow_flash", "stow_bottle",
    "pull", "insert", "lever", "tink", "jingle", "slosh", "sleeve",
    "toss", "swing", "pass", "stone", "metal", "wood", "soft", "bounce",
    "roll", "splash", "blast", "distant", "bang", "ring", "vent", "hiss",
    "glass", "pour", "spread", "fire", "out", "blow", "open", "strike",
    "spark", "ignite", "close", "crackle",
)


class PackError(ValueError):
    """A pack definition cannot be compiled safely."""


def _read_json(path: Path) -> Any:
    try:
        return json.loads(path.read_text(encoding="utf-8-sig"))
    except (OSError, UnicodeError, json.JSONDecodeError) as exc:
        raise PackError(f"invalid JSON in {path}: {exc}") from exc


def _dump_json(value: Any) -> str:
    return json.dumps(value, ensure_ascii=False, indent=2, sort_keys=False) + "\n"


def _write_json(path: Path, value: Any) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(_dump_json(value).encode("utf-8"))


def _write_text(path: Path, text: str) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    text = text.replace("\r\n", "\n").replace("\r", "\n")
    path.write_bytes(text.encode("utf-8"))


def _copy_file(src: Path, dst: Path) -> None:
    dst.parent.mkdir(parents=True, exist_ok=True)
    shutil.copyfile(src, dst)


def _safe_ident(value: Any, what: str) -> tuple[str, str]:
    if not isinstance(value, str) or not _ID_RE.fullmatch(value):
        raise PackError(f"{what} must be namespace:key ({value!r})")
    return value.split(":", 1)


def _safe_rel(value: str, what: str) -> PurePosixPath:
    if not isinstance(value, str) or not value or "\\" in value or "\x00" in value:
        raise PackError(f"invalid {what}: {value!r}")
    path = PurePosixPath(value)
    if path.is_absolute() or any(part in ("", ".", "..") for part in path.parts):
        raise PackError(f"unsafe {what}: {value!r}")
    return path


def _deep_merge(base: Any, patch: Any) -> Any:
    if isinstance(base, dict) and isinstance(patch, dict):
        result = deepcopy(base)
        for key, value in patch.items():
            result[key] = _deep_merge(result.get(key), value)
        return result
    return deepcopy(patch)


def _flatten_files(root: Path) -> list[Path]:
    if not root.is_dir():
        return []
    return sorted((p for p in root.rglob("*") if p.is_file()), key=lambda p: p.as_posix().lower())


def _flatten_name(rel: PurePosixPath) -> str:
    parts = [part for part in rel.parts if part not in ("entity", "entities")]
    return "_".join(parts)


def _namespace_of(item: dict[str, Any]) -> tuple[str, str, str]:
    ns, key = _safe_ident(item.get("id"), "item id")
    return ns, key, item.get("pack") or ("default" if ns == "bedrock_throw" else ns)


def _normalize_event_ref(value: str, known: dict[str, Any]) -> str:
    value = value.strip()
    if value in known:
        return value
    if ":" in value:
        ns, event = value.split(":", 1)
        dotted = f"{ns}.{event}"
        if dotted in known:
            return dotted
    return value


def _normalize_texture_ref(value: Any, ns: str) -> str:
    if isinstance(value, dict):
        value = value.get("path") or value.get("default") or value.get("texture")
    if not isinstance(value, str) or not value.strip():
        return ""
    ref = value.strip().replace("\\", "/")
    if ref.startswith("resource_pack/"):
        ref = ref[len("resource_pack/"):]
    if ref.lower().endswith((".png", ".tga", ".jpg", ".jpeg")):
        ref = ref.rsplit(".", 1)[0]
    if ref.startswith("textures/"):
        return ref
    if ":" in ref:
        ref_ns, rest = ref.split(":", 1)
        rest = rest.lstrip("/")
        if rest.startswith("textures/"):
            return rest
        if rest.startswith("icon/"):
            tail = rest[len("icon/"):]
            return f"textures/items/{ref_ns}/{tail}" if ref_ns == "bedrock_throw" else f"textures/{ref_ns}/items/{tail}"
        if ref_ns == "bedrock_throw" and rest.startswith("entity/"):
            return f"textures/entity/bedrock_throw/{rest[len('entity/'):]}"
        if ref_ns == "bedrock_throw":
            return f"textures/{rest}"
        return f"textures/{ref_ns}/{rest}"
    return f"textures/{ns}/{ref}"


def _normalize_model_ref(value: Any, default: str) -> str:
    if isinstance(value, dict):
        value = value.get("identifier") or value.get("geometry") or value.get("model")
    if not isinstance(value, str) or not value.strip():
        return default
    ref = value.strip().replace("\\", "/")
    if ref.startswith("geometry."):
        return ref
    if ":" in ref:
        ns, rest = ref.split(":", 1)
        if rest.startswith("geometry."):
            return rest
        return f"geometry.{ns}.{rest}"
    return f"geometry.{ref}"


def _find_geometry_ids(resource_pack: Path) -> set[str]:
    found: set[str] = set()
    for path in (resource_pack / "models").rglob("*.json"):
        try:
            data = json.loads(path.read_text(encoding="utf-8-sig"))
        except (OSError, UnicodeError, json.JSONDecodeError):
            continue
        geometries = data.get("minecraft:geometry", []) if isinstance(data, dict) else []
        if isinstance(geometries, list):
            for geo in geometries:
                if isinstance(geo, dict):
                    ident = geo.get("description", {}).get("identifier")
                    if isinstance(ident, str):
                        found.add(ident)
    return found


def _find_animation_ids(resource_pack: Path) -> set[str]:
    found: set[str] = set()
    for path in (resource_pack / "animations").rglob("*.json"):
        try:
            data = json.loads(path.read_text(encoding="utf-8-sig"))
        except (OSError, UnicodeError, json.JSONDecodeError):
            continue
        if isinstance(data, dict) and isinstance(data.get("animations"), dict):
            found.update(k for k in data["animations"] if isinstance(k, str))
    return found


def _find_particle_ids(resource_pack: Path) -> set[str]:
    found: set[str] = set()
    for path in (resource_pack / "particles").rglob("*.json"):
        try:
            data = json.loads(path.read_text(encoding="utf-8-sig"))
        except (OSError, UnicodeError, json.JSONDecodeError):
            continue
        if isinstance(data, dict):
            ident = data.get("particle_effect", {}).get("description", {}).get("identifier")
            if isinstance(ident, str):
                found.add(ident)
    return found
class _Compiler:
    def __init__(self, base: Path, roots: dict[str, Path], items: list[dict[str, Any]], output: Path):
        self.base = Path(base)
        self.roots = {str(ns): Path(root) for ns, root in roots.items()}
        self.items = items
        self.output = Path(output)
        self.base_bp = self.base / "behavior_pack"
        self.base_rp = self.base / "resource_pack"
        if not self.base_bp.is_dir() or not self.base_rp.is_dir():
            raise PackError("base must contain behavior_pack/ and resource_pack/")
        self.out_bp = self.output / "behavior_pack"
        self.out_rp = self.output / "resource_pack"
        self.item_texture: dict[str, Any] = {}
        self.terrain_texture: dict[str, Any] = {}
        self.sound_defs: dict[str, Any] = {}
        self.language_lines: dict[str, dict[str, str]] = {}
        self._audio_refs: dict[str, str] = {}
        self._langs_seen: set[str] = set()
        self._pack_infos: list[dict[str, Any]] = []
        self._custom_particle_paths: list[tuple[Path, str]] = []
        self._recipe_paths: list[tuple[Path, str]] = []
        self._model_ids: set[str] = set()
        self._animation_ids: set[str] = set()
        self._particle_ids: set[str] = set()

    def run(self) -> None:
        if not isinstance(self.items, list):
            raise PackError("items must be a list")
        self._validate_items()
        self._prepare_output()
        self._merge_base_json()
        self._ingest_roots()
        self._compile_items()
        self._purge_inactive_defaults()
        self._write_atlases()
        self._write_sounds()
        self._write_languages()
        self._patch_player_conditions()
        self._write_registry()

    def _validate_items(self) -> None:
        seen: set[str] = set()
        for item in self.items:
            if not isinstance(item, dict):
                raise PackError("every item must be an object")
            ident = item.get("id")
            ns, key = _safe_ident(ident, "item id")
            if ident in seen:
                raise PackError(f"duplicate item id: {ident}")
            seen.add(ident)
            kind = item.get("kind")
            if kind not in KINDS:
                raise PackError(f"{ident}: unsupported kind {kind!r}")
            flight = item.get("flight")
            if flight is not None:
                _safe_ident(flight, f"{ident}.flight")
            elif ident in DEFAULT_FLIGHT:
                item["flight"] = DEFAULT_FLIGHT[ident]
            else:
                item["flight"] = f"{ns}:{key}_flight"
            if "pack" not in item or not item["pack"]:
                item["pack"] = "default" if ns == "bedrock_throw" else ns
            for field in ("rules", "effects", "display", "item", "menu"):
                if field in item and item[field] is not None and not isinstance(item[field], dict):
                    raise PackError(f"{ident}.{field} must be an object")

    def _prepare_output(self) -> None:
        self.output.mkdir(parents=True, exist_ok=True)
        shutil.copytree(self.base_bp, self.out_bp, dirs_exist_ok=True)
        shutil.copytree(self.base_rp, self.out_rp, dirs_exist_ok=True)

    def _merge_base_json(self) -> None:
        atlas_path = self.out_rp / "textures/item_texture.json"
        if atlas_path.is_file():
            data = _read_json(atlas_path)
            self.item_texture = data if isinstance(data, dict) else {}
            self.item_texture.setdefault("texture_data", {})
        else:
            self.item_texture = {
                "resource_pack_name": "bedrock_throw",
                "texture_name": "atlas.items",
                "texture_data": {},
            }
        terrain_path = self.out_rp / "textures/terrain_texture.json"
        if terrain_path.is_file():
            data = _read_json(terrain_path)
            self.terrain_texture = data if isinstance(data, dict) else {}
            self.terrain_texture.setdefault("texture_data", {})
        sounds_path = self.out_rp / "sounds/sound_definitions.json"
        if sounds_path.is_file():
            data = _read_json(sounds_path)
            self.sound_defs = data if isinstance(data, dict) else {"format_version": "1.14.0", "sound_definitions": {}}
            self.sound_defs.setdefault("sound_definitions", {})
        else:
            self.sound_defs = {"format_version": "1.14.0", "sound_definitions": {}}

    def _read_pack_meta(self, ns: str, root: Path) -> dict[str, Any]:
        meta_path = root / "pack.json"
        meta = _read_json(meta_path) if meta_path.is_file() else {}
        if not isinstance(meta, dict):
            raise PackError(f"{meta_path}: pack.json must be an object")
        pack_id = str(meta.get("id") or ("default" if ns == "bedrock_throw" else ns))
        authors = meta.get("authors", [])
        if isinstance(authors, str):
            authors = [authors]
        if not isinstance(authors, list) or not all(isinstance(a, str) for a in authors):
            authors = []
        deps = meta.get("dependencies", {})
        return {
            "id": pack_id,
            "name": str(meta.get("name") or ("官方默认包" if pack_id == "default" else pack_id)),
            "version": str(meta.get("version") or "1.0.0"),
            "authors": list(authors),
            "description": str(meta.get("description") or ""),
            "dependencies": deepcopy(deps) if isinstance(deps, dict) else {},
            "_namespace": ns,
            "_type": str(meta.get("type") or "content"),
            "_requires": deepcopy(meta.get("requires", {})) if isinstance(meta.get("requires", {}), dict) else {},
        }

    def _ingest_roots(self) -> None:
        seen_pack_ids: set[str] = set()
        for ns, root in self.roots.items():
            if not _NS_RE.fullmatch(ns):
                raise PackError(f"invalid namespace key: {ns!r}")
            if not root.is_dir():
                raise PackError(f"pack root does not exist: {root}")
            info = self._read_pack_meta(ns, root)
            if info["id"] in seen_pack_ids:
                raise PackError(f"duplicate pack id: {info['id']}")
            seen_pack_ids.add(info["id"])
            self._pack_infos.append(info)
            assets = root / "assets" / ns
            data = root / "data" / ns
            if assets.is_dir():
                self._ingest_assets(ns, assets)
            if data.is_dir():
                self._ingest_data(ns, data)

    def _ingest_assets(self, ns: str, assets: Path) -> None:
        models = assets / "models"
        for src in _flatten_files(models):
            if src.suffix.lower() != ".json":
                continue
            rel = PurePosixPath(src.relative_to(models).as_posix())
            name = _flatten_name(rel)
            if not name.startswith(ns + "_"):
                name = f"{ns}_{name}"
            _copy_file(src, self.out_rp / "models/entity" / name)

        textures = assets / "textures"
        for src in _flatten_files(textures):
            rel = PurePosixPath(src.relative_to(textures).as_posix())
            low = src.name.lower()
            if src.suffix.lower() == ".json":
                if low == "item_texture.json":
                    self._merge_atlas_payload(self.item_texture, _read_json(src), ns)
                elif low == "terrain_texture.json":
                    self._merge_atlas_payload(self.terrain_texture, _read_json(src), ns)
                elif low == "flipbook_textures.json":
                    _copy_file(src, self.out_rp / "textures" / ns / rel)
                continue
            if src.suffix.lower() in _IMAGE_EXTENSIONS:
                _copy_file(src, self.out_rp / "textures" / ns / rel)

        sounds = assets / "sounds"
        for src in _flatten_files(sounds):
            rel = PurePosixPath(src.relative_to(sounds).as_posix())
            if src.suffix.lower() in _AUDIO_EXTENSIONS:
                dest_rel = f"sounds/{ns}/{rel.as_posix()}"
                _copy_file(src, self.out_rp / dest_rel)
                stem = ".".join(rel.with_suffix("").parts)
                event_name = f"{ns}.{stem}"
                self.sound_defs["sound_definitions"][event_name] = {
                    "category": "player",
                    "sounds": [dest_rel.rsplit(".", 1)[0]],
                }
                self._audio_refs[f"{ns}:{stem}"] = event_name
                self._audio_refs[event_name] = event_name
            elif src.suffix.lower() == ".json":
                self._merge_sound_payload(_read_json(src))

        animations = assets / "animations"
        for src in _flatten_files(animations):
            if src.suffix.lower() != ".json":
                continue
            rel = PurePosixPath(src.relative_to(animations).as_posix())
            name = _flatten_name(rel)
            if not name.startswith(ns + "_"):
                name = f"{ns}_{name}"
            dest = self.out_rp / "animations" / name
            data = _read_json(src)
            if dest.is_file() and isinstance(data, dict) and "animations" in data:
                old = _read_json(dest)
                if isinstance(old, dict) and isinstance(old.get("animations"), dict):
                    merged = deepcopy(old)
                    merged["animations"].update(data["animations"])
                    _write_json(dest, merged)
                    continue
            _write_json(dest, data)

        particles = assets / "particles"
        for src in _flatten_files(particles):
            if src.suffix.lower() != ".json":
                continue
            rel = PurePosixPath(src.relative_to(particles).as_posix())
            name = _flatten_name(rel)
            if not name.startswith(ns + "_"):
                name = f"{ns}_{name}"
            self._custom_particle_paths.append((src, name))

        lang = assets / "lang"
        for src in _flatten_files(lang):
            if src.suffix.lower() == ".lang":
                self._merge_lang_file(src.stem, src.read_text(encoding="utf-8-sig"))
            elif src.suffix.lower() == ".json":
                data = _read_json(src)
                if isinstance(data, dict):
                    if len(data) == 1 and isinstance(next(iter(data.values())), dict):
                        code, table = next(iter(data.items()))
                        self._merge_lang_table(str(code), table)
                    else:
                        self._merge_lang_table(src.stem, {str(k): str(v) for k, v in data.items()})

        for subdir in ("render_controllers", "animation_controllers", "attachables", "entity"):
            root_dir = assets / subdir
            for src in _flatten_files(root_dir):
                rel = PurePosixPath(src.relative_to(root_dir).as_posix())
                _copy_file(src, self.out_rp / subdir / ns / rel)
    def _merge_atlas_payload(self, atlas: dict[str, Any], payload: Any, ns: str) -> None:
        if not isinstance(payload, dict):
            return
        table = payload.get("texture_data", payload)
        if not isinstance(table, dict):
            return
        for key, value in table.items():
            if not isinstance(key, str) or not isinstance(value, dict):
                continue
            entry = deepcopy(value)
            tex = entry.get("textures")
            if isinstance(tex, list):
                entry["textures"] = [
                    _normalize_texture_ref(one, ns) if isinstance(one, str) else one
                    for one in tex
                ]
            elif isinstance(tex, str):
                entry["textures"] = _normalize_texture_ref(tex, ns)
            atlas["texture_data"][key] = entry

    def _merge_sound_payload(self, payload: Any) -> None:
        if not isinstance(payload, dict):
            return
        definitions = payload.get("sound_definitions", payload)
        if not isinstance(definitions, dict):
            return
        for name, entry in definitions.items():
            if isinstance(name, str) and isinstance(entry, dict):
                self.sound_defs["sound_definitions"][name] = deepcopy(entry)

    def _merge_lang_file(self, code: str, text: str) -> None:
        self._langs_seen.add(code)
        lines = self.language_lines.setdefault(code, {})
        for raw in text.replace("\r\n", "\n").replace("\r", "\n").split("\n"):
            if not raw.strip() or raw.lstrip().startswith("#") or "=" not in raw:
                continue
            key, value = raw.split("=", 1)
            lines[key.strip()] = value.strip()

    def _merge_lang_table(self, code: str, table: Any) -> None:
        if not isinstance(table, dict):
            return
        self._langs_seen.add(code)
        lines = self.language_lines.setdefault(code, {})
        for key, value in table.items():
            lines[str(key)] = str(value)

    def _ingest_data(self, ns: str, data: Path) -> None:
        recipes = data / "recipes"
        for src in _flatten_files(recipes):
            if src.suffix.lower() != ".json":
                continue
            rel = PurePosixPath(src.relative_to(recipes).as_posix())
            name = _flatten_name(rel)
            if ns != "bedrock_throw" and not name.startswith(ns + "_"):
                name = f"{ns}_{name}"
            self._recipe_paths.append((src, name))

    def _item_files(self, ns: str, key: str) -> tuple[str, str, str, str]:
        flight = self._flight_for(ns, key)
        _, flight_key = _safe_ident(flight, "flight id")
        if ns == "bedrock_throw":
            return (f"{key}.json", f"{flight_key}.json",
                    f"bedrock_throw_{key}.json", f"{flight_key}.entity.json")
        prefix = f"{ns}_{key}"
        return (f"{prefix}.json", f"{prefix}_flight.json",
                f"{prefix}.json", f"{prefix}_flight.entity.json")

    def _flight_for(self, ns: str, key: str) -> str:
        ident = f"{ns}:{key}"
        for item in self.items:
            if item.get("id") == ident:
                return str(item.get("flight"))
        return f"{ns}:{key}_flight"

    def _default_display(self, item: dict[str, Any]) -> dict[str, Any]:
        return deepcopy(BASE_DISPLAY[item["kind"]])

    def _compile_items(self) -> None:
        for src, name in self._custom_particle_paths:
            _write_json(self.out_rp / "particles" / name, _read_json(src))
        for src, name in self._recipe_paths:
            _write_json(self.out_bp / "recipes" / name, _read_json(src))
        self._refresh_asset_ids()

        for item in self.items:
            ns, key, pack_id = _namespace_of(item)
            ident = item["id"]
            kind = item["kind"]
            item["pack"] = pack_id
            if not item.get("flight"):
                item["flight"] = DEFAULT_FLIGHT.get(ident, f"{ns}:{key}_flight")
            display = self._default_display(item)
            if isinstance(item.get("display"), dict):
                display = _deep_merge(display, item["display"])
            item["display"] = display

            icon_key, icon_path = self._resolve_icon(item, ns, key, kind, display.get("icon"))
            if icon_path:
                self.item_texture["texture_data"][icon_key] = {"textures": icon_path}

            texture = _normalize_texture_ref(display.get("texture"), ns)
            if not texture:
                texture = BASE_DISPLAY[kind]["texture"]
            if not self._texture_exists(texture):
                default_variant = texture + "_default"
                if self._texture_exists(default_variant):
                    texture = default_variant
                else:
                    raise PackError(f"{ident}: texture {texture!r} does not exist in compiled resource pack")
            display["texture"] = texture
            display["icon"] = icon_key

            raw_models = display.get("model") if isinstance(display.get("model"), dict) else {}
            held_model = _normalize_model_ref(raw_models.get("held"), BASE_DISPLAY[kind]["model"]["held"])
            flight_model = _normalize_model_ref(raw_models.get("flight"), BASE_DISPLAY[kind]["model"]["flight"])
            if held_model not in self._model_ids:
                held_model = self._resolve_model_path(held_model)
            if flight_model not in self._model_ids:
                flight_model = self._resolve_model_path(flight_model)
            if held_model not in self._model_ids:
                raise PackError(f"{ident}: held model {held_model!r} is not available")
            if flight_model not in self._model_ids:
                raise PackError(f"{ident}: flight model {flight_model!r} is not available")
            display["model"] = {"held": held_model, "flight": flight_model}

            profile = self._resolve_animation_profile(item, kind, display.get("animation"))
            # Keep the schema-facing animation.profile in the registry; the
            # expanded clip map is only used to emit attachable/entity files.
            item["smoke_particle"] = self._resolve_smoke(item, ns, key, kind, display)
            sounds = self._resolve_sounds(item, ns, kind, display)
            item["sounds"] = sounds
            display["sounds"] = deepcopy(sounds)

            self._write_item_files(item, ns, key, icon_key, texture, held_model, flight_model, profile, sounds)

    def _refresh_asset_ids(self) -> None:
        self._model_ids = _find_geometry_ids(self.out_rp)
        self._animation_ids = _find_animation_ids(self.out_rp)
        self._particle_ids = _find_particle_ids(self.out_rp)

    def _texture_exists(self, ref: str) -> bool:
        return any((self.out_rp / (ref + ext)).is_file() for ext in _IMAGE_EXTENSIONS)

    def _resolve_model_path(self, model: str) -> str:
        # Resolve a path-like geometry reference by parsing copied model JSON.
        rel = model.replace("\\", "/")
        if rel.startswith("resource_pack/"):
            rel = rel[len("resource_pack/"):]
        candidates = []
        if "/" in rel:
            candidates.append(self.out_rp / (rel if rel.endswith(".json") else rel + ".json"))
        if model.startswith("geometry."):
            parts = model.split(".")
            if len(parts) >= 3:
                candidates.extend((
                    self.out_rp / "models/entity" / f"{parts[1]}_{parts[2]}.json",
                    self.out_rp / "models/entity" / f"{parts[2]}.json",
                ))
        for candidate in candidates:
            if not candidate.is_file():
                continue
            data = _read_json(candidate)
            geometries = data.get("minecraft:geometry", []) if isinstance(data, dict) else []
            if geometries and isinstance(geometries[0], dict):
                ident = geometries[0].get("description", {}).get("identifier")
                if isinstance(ident, str):
                    return ident
        return model

    def _resolve_icon(self, item: dict[str, Any], ns: str, key: str, kind: str, icon: Any) -> tuple[str, str | None]:
        ident = item["id"]
        table = self.item_texture["texture_data"]
        if icon is None or icon == "":
            icon = BASE_DISPLAY[kind]["icon"]
        if isinstance(icon, dict):
            atlas_key = icon.get("atlas") or icon.get("key")
            tex = icon.get("texture") or icon.get("path")
            if atlas_key:
                if tex:
                    return str(atlas_key), _normalize_texture_ref(tex, ns)
                if str(atlas_key) in table:
                    return str(atlas_key), None
                raise PackError(f"{ident}: unknown icon key {atlas_key!r}")
            icon = tex or icon.get("name") or ""
        if not isinstance(icon, str) or not icon.strip():
            raise PackError(f"{ident}: invalid icon reference")
        raw = icon.strip()
        if raw in table:
            return raw, None
        if raw.startswith("textures/") or raw.lower().endswith(tuple(_IMAGE_EXTENSIONS)):
            path = _normalize_texture_ref(raw, ns)
            atlas_key = self._atlas_key_for_path(path)
            if atlas_key:
                return atlas_key, None
            if self._texture_exists(path):
                return f"{ns}_{key}", path
            raise PackError(f"{ident}: icon texture {path!r} does not exist")
        if ":" in raw:
            ref_ns, rest = raw.split(":", 1)
            if rest.startswith("textures/"):
                path = _normalize_texture_ref(raw, ns)
            elif rest.startswith("icon/"):
                tail = rest[len("icon/"):]
                path = (f"textures/items/bedrock_throw/{tail}" if ref_ns == "bedrock_throw"
                        else f"textures/{ref_ns}/items/{tail}")
                preferred = f"bedrock_throw_{tail}" if ref_ns == "bedrock_throw" else f"{ref_ns}_{tail}"
                if preferred in table:
                    return preferred, None
            elif rest.startswith("entity/") and ref_ns == "bedrock_throw":
                path = _normalize_texture_ref(raw, ns)
            elif "/" in rest:
                path = f"textures/{ref_ns}/{rest}"
            else:
                path = f"textures/{ref_ns}/items/{rest}"
            atlas_key = self._atlas_key_for_path(path)
            if atlas_key:
                return atlas_key, None
            for candidate in (path, f"textures/{ref_ns}/items/{key}"):
                if self._texture_exists(candidate):
                    return (f"bedrock_throw_{candidate.rsplit('/', 1)[-1]}"
                            if ref_ns == "bedrock_throw" else f"{ref_ns}_{candidate.rsplit('/', 1)[-1]}"), candidate
            raise PackError(f"{ident}: icon {raw!r} not found")
        for candidate_path in (f"textures/{ns}/items/{raw}", f"textures/items/{ns}/{raw}"):
            if self._texture_exists(candidate_path):
                return self._atlas_key_for_path(candidate_path) or f"{ns}_{raw}", candidate_path
        raise PackError(f"{ident}: icon {raw!r} is not in item_texture.json and no texture was found")

    def _atlas_key_for_path(self, path: str) -> str | None:
        for key, entry in self.item_texture.get("texture_data", {}).items():
            if not isinstance(entry, dict):
                continue
            tex = entry.get("textures")
            if isinstance(tex, list):
                tex = tex[0] if tex else None
            if isinstance(tex, str) and _normalize_texture_ref(tex, str(key).split("_")[0]) == path:
                return str(key)
        return None
    def _resolve_animation_profile(self, item: dict[str, Any], kind: str, animation: Any) -> dict[str, Any]:
        defaults = {
            "frag": {
                "first": "animation.bedrock_throw.hold_first",
                "third": "animation.bedrock_throw.hold_third",
                "lever": "animation.bedrock_throw.lever",
            },
            "smoke": {
                "first": "animation.bedrock_throw.hold_first.m18_smoke",
                "third": "animation.bedrock_throw.hold_third.m18_smoke",
                "lever": "animation.bedrock_throw.lever",
            },
            "flash": {
                "first": "animation.bedrock_throw.hold_first.m84_flash",
                "third": "animation.bedrock_throw.hold_third.m84_flash",
                "lever": "animation.bedrock_throw.lever",
            },
            "bottle": {
                "first": "animation.bedrock_throw.hold_first.molotov",
                "third": "animation.bedrock_throw.hold_third.molotov",
                "flicker": "animation.bedrock_throw.molotov.movement",
                "flight": "animation.bedrock_throw.molotov.air",
            },
        }
        clips: dict[str, str] = {}
        profile_name: Any = None
        if isinstance(animation, str):
            profile_name = animation
        elif isinstance(animation, dict):
            profile_name = animation.get("profile")
            source = animation.get("clips") if isinstance(animation.get("clips"), dict) else animation
            for key in ("first", "third", "lever", "flicker", "flight", "air"):
                value = source.get(key)
                if isinstance(value, str) and value.strip():
                    clips["flight" if key == "air" else key] = value.strip()

        chosen = kind
        if isinstance(profile_name, str) and profile_name.strip():
            p = profile_name.strip()
            canonical = p[len("bedrock_throw:"):] if p.startswith("bedrock_throw:") else ""
            if p in KINDS:
                chosen = p
            elif canonical in KINDS:
                chosen = canonical
            elif p in ("default", "custom", "bedrock_throw:item"):
                chosen = kind
            else:
                prefix = p if p.startswith("animation.") else "animation." + p.replace(":", ".")
                found = False
                for suffix, key in ((".first", "first"), (".third", "third"),
                                    (".lever", "lever"), (".flicker", "flicker"),
                                    (".movement", "flicker"), (".air", "flight")):
                    candidate = prefix + suffix
                    if candidate in self._animation_ids:
                        clips.setdefault(key, candidate)
                        found = True
                if found:
                    chosen = kind
                elif p.startswith("bedrock_throw:"):
                    chosen = kind
                else:
                    raise PackError(f"{item['id']}: animation profile {p!r} was not found")

        result = deepcopy(defaults[chosen])
        if chosen != kind:
            # Defaults for clips that only exist in the item's own kind remain
            # available when the selected template does not define them.
            own = defaults[kind]
            for key, value in own.items():
                result.setdefault(key, value)
        result.update(clips)
        for key, value in list(result.items()):
            if not isinstance(value, str) or value not in self._animation_ids:
                raise PackError(f"{item['id']}: animation {value!r} ({key}) is not available")
        if "first" not in result or "third" not in result:
            raise PackError(f"{item['id']}: animation profile must provide first and third clips")
        return result

    def _resolve_smoke(self, item: dict[str, Any], ns: str, key: str, kind: str, display: dict[str, Any]) -> str:
        effects = item.get("effects") if isinstance(item.get("effects"), dict) else {}
        smoke = effects.get("smoke") if isinstance(effects.get("smoke"), dict) else {}
        explicit = smoke.get("particle")
        if not explicit:
            explicit = display.get("smoke_particle")
        if isinstance(explicit, str) and explicit:
            ref = explicit if ":" in explicit else f"{ns}:{explicit}"
            if ref not in self._particle_ids and ref not in _find_particle_ids(self.out_rp):
                raise PackError(f"{item['id']}: smoke_particle {ref!r} does not exist")
            return ref
        color = smoke.get("color")
        if isinstance(color, str) and color:
            if not _COLOR_RE.fullmatch(color.strip()):
                raise PackError(f"{item['id']}: invalid smoke color {color!r}")
            particle_id = f"{ns}:{key}_smoke"
            self._write_colored_smoke(particle_id, ns, key, color.strip())
            return particle_id
        # Empty means the world can still select any built-in tint in Alt+B.
        # Only an explicit particle or authored color locks this control.
        return ""

    def _write_colored_smoke(self, particle_id: str, ns: str, key: str, color: str) -> None:
        hexpart = color[1:]
        if len(hexpart) == 3:
            hexpart = "".join(c * 2 for c in hexpart)
        hexpart = hexpart[:6]
        values = [round(int(hexpart[i:i + 2], 16) / 255.0, 4) for i in (0, 2, 4)]
        # The server samples custom smoke every 6 ticks. Emit a bounded spread of
        # soft multi-peak puffs per sample so coverage survives the sparse
        # cadence, while the sub-hold lifetime lets a carved tunnel clear before
        # the 0.6 s carve hold ends instead of lingering as a 1.7 s wall.
        fade = (
            "math.min(1, variable.particle_age * 12) * "
            "math.min(1, (1 - variable.particle_age / variable.particle_lifetime) * 3)"
        )
        data = {
            "format_version": "1.10.0",
            "particle_effect": {
                "description": {
                    "identifier": particle_id,
                    "basic_render_parameters": {
                        "material": "particles_blend",
                        "texture": "textures/particle/bt_smoke_volume",
                    },
                },
                "components": {
                    "minecraft:emitter_rate_instant": {"num_particles": 8},
                    "minecraft:emitter_lifetime_once": {"active_time": 0.05},
                    "minecraft:emitter_shape_sphere": {"radius": 0.9, "direction": "outwards"},
                    "minecraft:particle_lifetime_expression": {"max_lifetime": 0.46},
                    "minecraft:particle_initial_speed": 0.06,
                    "minecraft:particle_motion_dynamic": {
                        "linear_acceleration": [0, 0.1, 0],
                        "linear_drag_coefficient": 0.38,
                    },
                    "minecraft:particle_initial_spin": {
                        "rotation": "math.random(-24, 24)",
                        "rotation_rate": "math.random(-8, 8)",
                    },
                    "minecraft:particle_appearance_billboard": {
                        "size": [
                            "1.55 + 1.2 * (variable.particle_age / variable.particle_lifetime)",
                            "1.55 + 1.2 * (variable.particle_age / variable.particle_lifetime)",
                        ],
                        "facing_camera_mode": "lookat_xyz",
                        "uv": {
                            "texture_width": 32,
                            "texture_height": 32,
                            "uv": [0, 0],
                            "uv_size": [32, 32],
                        },
                    },
                    "minecraft:particle_appearance_tinting": {
                        "color": [*values, f"0.48 * ({fade})"],
                    },
                },
            },
        }
        _write_json(self.out_rp / "particles" / f"{ns}_{key}_smoke.particle.json", data)
        self._particle_ids.add(particle_id)

    def _resolve_sounds(self, item: dict[str, Any], ns: str, kind: str, display: dict[str, Any]) -> dict[str, str]:
        draw_cue, stow_cue = KIND_AUDIO[kind]
        known = self.sound_defs["sound_definitions"]
        mapping = {cue: f"bedrock_throw.{cue}" for cue in COMMON_CUES}
        mapping["equip"] = f"bedrock_throw.{draw_cue}"
        mapping["stow"] = f"bedrock_throw.{stow_cue}"
        explicit = display.get("sounds")
        if explicit is not None and not isinstance(explicit, dict):
            raise PackError(f"{item['id']}: display.sounds must be an object")
        if isinstance(explicit, dict):
            for key, raw in explicit.items():
                if not isinstance(key, str) or not isinstance(raw, str) or not raw.strip():
                    raise PackError(f"{item['id']}: invalid display.sounds entry {key!r}")
                event = _normalize_event_ref(raw, known)
                if event not in known:
                    alt = self._audio_refs.get(raw.strip())
                    if alt and alt in known:
                        event = alt
                    else:
                        raise PackError(f"{item['id']}: sound event {raw!r} is not defined")
                mapping[key] = event
                if key == "equip":
                    mapping[draw_cue] = event
                elif key == "stow":
                    mapping[stow_cue] = event
                elif key == draw_cue:
                    mapping["equip"] = event
                elif key == stow_cue:
                    mapping["stow"] = event
        for key, event in list(mapping.items()):
            if event not in known:
                if key in ("draw_frag", "draw_smoke", "draw_flash", "draw_bottle"):
                    fallback = f"bedrock_throw.{draw_cue}"
                elif key in ("stow_frag", "stow_smoke", "stow_flash", "stow_bottle"):
                    fallback = f"bedrock_throw.{stow_cue}"
                else:
                    fallback = ""
                if fallback in known:
                    mapping[key] = fallback
                else:
                    raise PackError(f"{item['id']}: unresolved sound event {event!r}")
        return mapping
    def _write_item_files(self, item: dict[str, Any], ns: str, key: str, icon_key: str,
                          texture: str, held: str, flight_model: str,
                          animation: dict[str, str], sounds: dict[str, str]) -> None:
        item_file, entity_file, attach_file, client_entity_file = self._item_files(ns, key)
        item_cfg = item.get("item") if isinstance(item.get("item"), dict) else {}
        stack = item_cfg.get("max_stack_size", item_cfg.get("maxStackSize", 8))
        if not isinstance(stack, int) or isinstance(stack, bool) or not 1 <= stack <= 64:
            raise PackError(f"{item['id']}: max_stack_size must be an integer from 1 to 64")
        category = item_cfg.get("creative_group", item_cfg.get("category", "equipment"))
        if not isinstance(category, str):
            category = "equipment"
        bp_item = {
            "format_version": "1.21.100",
            "minecraft:item": {
                "description": {
                    "identifier": item["id"],
                    "menu_category": {"category": category},
                },
                "components": {
                    "minecraft:display_name": {"value": f"item.{item['id']}.name"},
                    "minecraft:icon": {"textures": {"default": icon_key}},
                    "minecraft:max_stack_size": stack,
                    "minecraft:hand_equipped": True,
                },
            },
        }
        _write_json(self.out_bp / "items" / item_file, bp_item)

        flight = item["flight"]
        flight_ns, _ = _safe_ident(flight, "flight id")
        expire_event = f"{flight_ns}:expire"
        expired_group = f"{flight_ns}:expired"
        bp_entity = {
            "format_version": "1.21.100",
            "minecraft:entity": {
                "description": {
                    "identifier": flight,
                    "is_spawnable": False,
                    "is_summonable": True,
                    "is_experimental": False,
                },
                "component_groups": {expired_group: {"minecraft:instant_despawn": {}}},
                "components": {
                    "minecraft:physics": {"has_collision": False, "has_gravity": False},
                    "minecraft:collision_box": {"width": 0, "height": 0},
                    "minecraft:pushable": {"is_pushable": False, "is_pushable_by_piston": False},
                    "minecraft:damage_sensor": {"triggers": [{"cause": "all", "deals_damage": "no"}]},
                    "minecraft:timer": {
                        "time": 100 if item["kind"] == "smoke" else 12,
                        "looping": False,
                        "time_down_event": {"event": expire_event, "target": "self"},
                    },
                },
                "events": {expire_event: {"add": {"component_groups": [expired_group]}}},
            },
        }
        _write_json(self.out_bp / "entities" / entity_file, bp_entity)

        is_bottle = item["kind"] == "bottle"
        materials = {"default": "entity_alphatest"}
        controller = "controller.render.bedrock_throw"
        if is_bottle:
            materials.update({"glass": "entity_alphablend", "light": "entity_emissive_alpha"})
            controller = "controller.render.bedrock_throw.molotov"
        attachable = {
            "format_version": "1.10.0",
            "minecraft:attachable": {
                "description": {
                    "identifier": item["id"],
                    "materials": materials,
                    "textures": {"default": texture},
                    "geometry": {"default": held},
                    "animations": self._attachable_animations(animation),
                    "scripts": {
                        "animate": self._attachable_animate(animation),
                        "pre_animation": self._pre_animation(is_bottle),
                    },
                    "render_controllers": [controller],
                }
            },
        }
        _write_json(self.out_rp / "attachables" / attach_file, attachable)

        client_desc: dict[str, Any] = {
            "identifier": flight,
            "materials": deepcopy(materials),
            "textures": {"default": texture},
            "geometry": {"default": flight_model},
            "scripts": {"scale": "0.395"},
            "render_controllers": [controller],
        }
        if "flight" in animation:
            # Preserve the legacy bottle slot. Other kinds animate only when
            # the selected profile supplies an explicit air/flight clip.
            slot = "flicker" if is_bottle else "flight"
            client_desc["scripts"]["animate"] = [slot]
            client_desc["animations"] = {slot: animation["flight"]}
        _write_json(self.out_rp / "entity" / client_entity_file, {
            "format_version": "1.10.0",
            "minecraft:client_entity": {"description": client_desc},
        })

    def _attachable_animations(self, animation: dict[str, str]) -> dict[str, str]:
        return {key: animation[key] for key in ("first", "third", "lever", "flicker") if key in animation}

    def _attachable_animate(self, animation: dict[str, str]) -> list[Any]:
        result: list[Any] = [
            {"first": "c.is_first_person"},
            {"third": "!c.is_first_person"},
        ]
        if "flicker" in animation:
            result.append("flicker")
        elif "lever" in animation:
            result.append("lever")
        return result

    def _pre_animation(self, is_bottle: bool) -> list[str]:
        if is_bottle:
            return [
                "v.bt_pose = c.owning_entity->v.bt_clock ?? 0.0;",
                "v.bt_side = c.owning_entity->v.bt_wave_x ?? 0.0;",
                "v.bt_forward = c.owning_entity->v.bt_wave_z ?? 0.0;",
                "v.bt_extinguish = c.owning_entity->v.bt_cancel ?? 0.0;",
            ]
        return [
            "v.bt_pose = c.owning_entity->v.bt_clock ?? 0.0;",
            "v.bt_ring_angle = c.owning_entity->v.bt_ring ?? 0.0;",
            "v.bt_armed = v.bt_pose < 0.7 ? 0 : (v.bt_pose < 1.0 ? 1 : (v.bt_armed ?? 0));",
            "v.bt_lever = !v.bt_armed && v.bt_pose >= 1.0 && v.bt_pose < 1.12 ? 0.7 + (v.bt_pose - 1.0) * 1.65 : v.bt_pose;",
        ]

    def _write_atlases(self) -> None:
        _write_json(self.out_rp / "textures/item_texture.json", self.item_texture)
        if self.terrain_texture:
            _write_json(self.out_rp / "textures/terrain_texture.json", self.terrain_texture)

    def _write_sounds(self) -> None:
        _write_json(self.out_rp / "sounds/sound_definitions.json", self.sound_defs)

    def _write_languages(self) -> None:
        texts = self.out_rp / "texts"
        langs = {p.stem for p in texts.glob("*.lang")} | self._langs_seen
        for lang in sorted(langs):
            if lang == "languages":
                continue
            lines = self.language_lines.setdefault(lang, {})
            existing = texts / f"{lang}.lang"
            if existing.is_file():
                for raw in existing.read_text(encoding="utf-8-sig").splitlines():
                    if raw and not raw.lstrip().startswith("#") and "=" in raw:
                        key, value = raw.split("=", 1)
                        lines.setdefault(key.strip(), value.strip())
            present_ids = {item.get("id") for item in self.items}
            for ident, flight in DEFAULT_FLIGHT.items():
                if ident not in present_ids:
                    lines.pop(f"item.{ident}.name", None)
                    lines.pop(f"entity.{flight}.name", None)
            for item in self.items:
                display_name = str(item.get("name") or item["id"].split(":", 1)[1])
                lines[f"item.{item['id']}.name"] = display_name
                flight = item.get("flight")
                if isinstance(flight, str) and flight:
                    lines[f"entity.{flight}.name"] = display_name
            _write_text(texts / f"{lang}.lang", "".join(f"{k}={lines[k]}\n" for k in sorted(lines)))
        languages_path = texts / "languages.json"
        languages: list[str] = []
        if languages_path.is_file():
            data = _read_json(languages_path)
            if isinstance(data, list):
                languages = [str(x) for x in data]
        for lang in sorted(self._langs_seen):
            if lang not in languages:
                languages.append(lang)
        if languages:
            _write_json(languages_path, sorted(set(languages)))

    def _purge_inactive_defaults(self) -> None:
        present = {item.get("id") for item in self.items}
        used_icons = {item.get("display", {}).get("icon") for item in self.items}
        for ident, flight in DEFAULT_FLIGHT.items():
            if ident in present:
                continue
            _, key = _safe_ident(ident, "default item id")
            _, flight_key = _safe_ident(flight, "default flight id")
            for path in (
                self.out_bp / "items" / f"{key}.json",
                self.out_bp / "recipes" / f"{key}.json",
                self.out_bp / "entities" / f"{flight_key}.json",
                self.out_rp / "attachables" / f"bedrock_throw_{key}.json",
                self.out_rp / "entity" / f"{flight_key}.entity.json",
            ):
                try:
                    path.unlink()
                except FileNotFoundError:
                    pass
            icon_key = f"bedrock_throw_{key}"
            if icon_key not in used_icons:
                self.item_texture.get("texture_data", {}).pop(icon_key, None)

    def _patch_player_conditions(self) -> None:
        all_base = ["bedrock_throw:m67_frag", "bedrock_throw:m18_smoke",
                    "bedrock_throw:m84_flash", "bedrock_throw:molotov"]
        present = {item.get("id") for item in self.items}
        base_ids = [ident for ident in all_base if ident in present]
        item_ids = list(base_ids)
        bottle_ids = [ident for ident in base_ids if ident == "bedrock_throw:molotov"]
        for item in self.items:
            ident = item.get("id")
            if isinstance(ident, str) and ident not in item_ids:
                item_ids.append(ident)
            if isinstance(ident, str) and item.get("kind") == "bottle" and ident not in bottle_ids:
                bottle_ids.append(ident)
        general_old = "q.is_item_name_any('slot.weapon.mainhand', 0, " + ", ".join(
            f"'{x}'" for x in all_base
        ) + ")"
        general_new = ("q.is_item_name_any('slot.weapon.mainhand', 0, " + ", ".join(
            f"'{x}'" for x in item_ids
        ) + ")") if item_ids else "0"
        bottle_old = "q.is_item_name_any('slot.weapon.mainhand', 0, 'bedrock_throw:molotov')"
        bottle_new = ("q.is_item_name_any('slot.weapon.mainhand', 0, " + ", ".join(
            f"'{x}'" for x in bottle_ids
        ) + ")") if bottle_ids else "0"
        for rel in ("animations/hold.animation.json", "render_controllers/player_arms.json"):
            path = self.out_rp / rel
            if not path.is_file():
                continue
            text = path.read_text(encoding="utf-8-sig")
            text = text.replace(general_old, general_new).replace(bottle_old, bottle_new)
            _write_text(path, text)

    def _write_registry(self) -> None:
        public_packs = [{
            "id": info["id"],
            "name": info["name"],
            "version": info["version"],
            "authors": info["authors"],
            "description": info["description"],
            "dependencies": info["dependencies"],
        } for info in self._pack_infos]
        _write_json(self.output / "registry.json", {
            "format_version": FORMAT_VERSION,
            "packs": public_packs,
            "items": deepcopy(self.items),
            "warnings": [],
        })


def generate(base: Path, roots: dict[str, Path], items: list[dict[str, Any]], output: Path) -> None:
    """Compile packs into ``output/{registry.json,behavior_pack,resource_pack}``.

    ``items`` is updated in place with canonical ``pack``, ``flight``,
    ``display``, ``sounds`` and ``smoke_particle`` fields.
    """
    try:
        _Compiler(Path(base), roots, items, Path(output)).run()
    except PackError:
        raise
    except (OSError, ValueError, TypeError, KeyError) as exc:
        raise PackError(f"resource compilation failed: {exc}") from exc