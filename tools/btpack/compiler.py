# SPDX-License-Identifier: GPL-3.0-only
"""Compile BedrockThrow throw packs without third-party dependencies."""
from __future__ import annotations

from copy import deepcopy
from dataclasses import dataclass, field
from functools import total_ordering
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import stat
import sys
import tempfile
from typing import Any, Iterable, Mapping, Sequence
import uuid
import zipfile

FORMAT_VERSION = 1
COMPILER_CACHE_TAG = "btpack-compiler-v3"
DEFAULT_CONTENT_VERSION = "0.3.0"
MAX_SOURCE_FILES = 8192
MAX_FILE_BYTES = 64 * 1024 * 1024
MAX_TOTAL_BYTES = 256 * 1024 * 1024
MAX_COMPRESSION_RATIO = 200
RATIO_CHECK_FLOOR = 1024 * 1024

PACK_ID_RE = re.compile(r"^[a-z][a-z0-9_]{0,31}$")
ITEM_ID_RE = re.compile(r"^[a-z][a-z0-9_]*:[a-z][a-z0-9_]*$")
VERSION_RE = re.compile(
    r"^v?(?P<core>\d+(?:\.\d+)*)(?:-(?P<pre>[0-9A-Za-z-]+(?:\.[0-9A-Za-z-]+)*))?"
    r"(?:\+(?P<build>[0-9A-Za-z-]+(?:\.[0-9A-Za-z-]+)*))?$"
)
_RANGE_TOKEN_RE = re.compile(
    r"(?P<op>\^|~|>=|<=|>|<|=)?"
    r"(?P<ver>v?\d+(?:\.(?:\d+|[*xX]))*(?:-[0-9A-Za-z.-]+)?(?:\+[0-9A-Za-z.-]+)?|\*)"
)
_WINDOWS_RESERVED = {"con", "prn", "aux", "nul", *(f"com{i}" for i in range(1, 10)), *(f"lpt{i}" for i in range(1, 10))}
PACK_TYPES = frozenset({"content", "patch", "resource"})
KINDS = frozenset({"frag", "smoke", "flash", "bottle"})
LEGACY_FLIGHT_IDS = {
    "bedrock_throw:m67_frag": "bedrock_throw:m67_flight",
    "bedrock_throw:m18_smoke": "bedrock_throw:m18_flight",
    "bedrock_throw:m84_flash": "bedrock_throw:m84_flight",
    "bedrock_throw:molotov": "bedrock_throw:molotov_flight",
}
DEBUG_RULE_KEYS = frozenset({"unlimited", "noCooldown", "trail", "range", "testShield", "numbers"})
PROTECTED_PATCH_ROOTS = frozenset({"id", "extends", "pack", "flight", "smoke_particle", "sounds", "debug", "config", "global", "settings"})


@dataclass(frozen=True)
class Diagnostic:
    """A stable, path-aware compiler message."""
    severity: str
    code: str
    message: str
    path: str | None = None
    line: int | None = None
    column: int | None = None
    pack: str | None = None
    field: str | None = None

    @property
    def is_error(self) -> bool:
        return self.severity == "error"

    def to_dict(self) -> dict[str, Any]:
        result: dict[str, Any] = {"severity": self.severity, "code": self.code, "message": self.message}
        for name in ("path", "line", "column", "pack", "field"):
            value = getattr(self, name)
            if value is not None:
                result[name] = value
        return result

    def format(self) -> str:
        location = self.path or "<input>"
        if self.line is not None:
            location += f":{self.line}"
            if self.column is not None:
                location += f":{self.column}"
        prefix = f"{location}: {self.severity} {self.code}"
        if self.pack:
            prefix += f" [{self.pack}]"
        detail = self.message + (f" ({self.field})" if self.field else "")
        return f"{prefix}: {detail}"


@dataclass
class DiagnosticBag:
    items: list[Diagnostic] = field(default_factory=list)

    def add(self, severity: str, code: str, message: str, **location: Any) -> None:
        self.items.append(Diagnostic(severity, code, message, **location))

    def error(self, code: str, message: str, **location: Any) -> None:
        self.add("error", code, message, **location)

    def warning(self, code: str, message: str, **location: Any) -> None:
        self.add("warning", code, message, **location)

    def extend(self, values: Iterable[Diagnostic]) -> None:
        self.items.extend(values)

    @property
    def errors(self) -> list[Diagnostic]:
        return [d for d in self.items if d.is_error]

    @property
    def warnings(self) -> list[Diagnostic]:
        return [d for d in self.items if not d.is_error]

    def has_errors(self) -> bool:
        return any(d.is_error for d in self.items)

    def sorted(self) -> list[Diagnostic]:
        order = {"error": 0, "warning": 1}
        return sorted(self.items, key=lambda d: (order.get(d.severity, 2), d.path or "", d.line or 0, d.column or 0, d.code, d.pack or "", d.message))


class BtPackError(Exception):
    def __init__(self, diagnostics: Sequence[Diagnostic]):
        self.diagnostics = list(diagnostics)
        super().__init__(self.diagnostics[0].format() if self.diagnostics else "btpack failed")


class ScanError(ValueError):
    def __init__(self, code: str, message: str, path: str | None = None):
        self.code = code
        self.path = path
        super().__init__(message)


class JsonInputError(ValueError):
    def __init__(self, message: str, line: int | None = None, column: int | None = None):
        self.line = line
        self.column = column
        super().__init__(message)


class _DuplicateKey(ValueError):
    def __init__(self, key: str):
        self.key = key
        super().__init__(f"duplicate JSON key {key!r}")


class _BadConstant(ValueError):
    def __init__(self, value: str):
        self.value = value
        super().__init__(f"non-finite JSON number {value!r}")


def _prerelease_tokens(value: str | None) -> tuple[tuple[int, Any], ...]:
    if not value:
        return ()
    result: list[tuple[int, Any]] = []
    for part in value.split("."):
        result.append((0, int(part)) if part.isdigit() else (1, part))
    return tuple(result)


@total_ordering
class Version:
    __slots__ = ("core", "prerelease", "build", "text")

    def __init__(self, text: str | Sequence[int]):
        if isinstance(text, str):
            raw = text.strip()
            match = VERSION_RE.fullmatch(raw)
            if not match:
                raise ValueError(f"invalid version {text!r}")
            self.core = tuple(int(part) for part in match.group("core").split("."))
            self.prerelease = _prerelease_tokens(match.group("pre"))
            self.build = tuple((match.group("build") or "").split(".")) if match.group("build") else ()
            self.text = raw[1:] if raw.startswith("v") else raw
        else:
            parts = tuple(int(part) for part in text)
            if not parts or any(part < 0 for part in parts):
                raise ValueError(f"invalid numeric version {text!r}")
            self.core, self.prerelease, self.build = parts, (), ()
            self.text = ".".join(str(part) for part in parts)

    @classmethod
    def coerce(cls, value: Any) -> "Version":
        if isinstance(value, cls):
            return value
        if isinstance(value, str):
            return cls(value)
        if isinstance(value, (list, tuple)) and all(isinstance(v, int) and not isinstance(v, bool) for v in value):
            return cls(value)
        raise ValueError(f"invalid version value {value!r}")

    def _normalized_core(self, width: int = 3) -> tuple[int, ...]:
        parts = list(self.core[:width])
        parts.extend([0] * (width - len(parts)))
        return tuple(parts)

    def manifest_list(self, width: int = 3) -> list[int]:
        return list(self._normalized_core(width))

    def _cmp_key(self) -> tuple[Any, ...]:
        core = list(self.core)
        while len(core) < 3:
            core.append(0)
        return (tuple(core), 0, self.prerelease) if self.prerelease else (tuple(core), 1, ())

    def __eq__(self, other: object) -> bool:
        if not isinstance(other, Version):
            try:
                other = Version.coerce(other)
            except (ValueError, TypeError):
                return False
        return self._cmp_key() == other._cmp_key()

    def __lt__(self, other: "Version") -> bool:
        return self._cmp_key() < other._cmp_key()

    def __str__(self) -> str:
        return self.text

    def __repr__(self) -> str:
        return f"Version({self.text!r})"


class VersionRange:
    __slots__ = ("text", "alternatives")

    def __init__(self, text: str, alternatives: Sequence[Sequence[tuple[str, Version]]]):
        self.text = text
        self.alternatives = tuple(tuple(part) for part in alternatives)

    @classmethod
    def parse(cls, text: str) -> "VersionRange":
        if not isinstance(text, str) or not text.strip():
            raise ValueError("version range must be a non-empty string")
        raw = text.strip()
        alternatives = []
        for branch in raw.split("||"):
            if not branch.strip():
                raise ValueError(f"empty alternative in version range {raw!r}")
            alternatives.append(cls._parse_branch(branch, raw))
        return cls(raw, alternatives)

    @staticmethod
    def _parse_branch(branch: str, original: str) -> list[tuple[str, Version]]:
        hyphen = re.fullmatch(r"\s*(\S+)\s+-\s+(\S+)\s*", branch)
        if hyphen:
            return [(">=", Version(hyphen.group(1))), ("<=", Version(hyphen.group(2)))]
        compact = branch.replace(",", " ")
        tokens: list[tuple[str, str]] = []
        position = 0
        for match in _RANGE_TOKEN_RE.finditer(compact):
            if compact[position:match.start()].strip():
                raise ValueError(f"invalid version range {original!r}")
            tokens.append((match.group("op") or "", match.group("ver")))
            position = match.end()
        if compact[position:].strip() or not tokens:
            raise ValueError(f"invalid version range {original!r}")
        comparators: list[tuple[str, Version]] = []
        for op, raw_version in tokens:
            if raw_version == "*":
                if op not in ("", "="):
                    raise ValueError(f"operator {op!r} cannot be applied to * in {original!r}")
                comparators.append((">=", Version("0.0.0")))
                continue
            wildcard = any(part.lower() in ("*", "x") for part in raw_version.replace("v", "").split("-")[0].split("."))
            if wildcard:
                if op not in ("", "="):
                    raise ValueError(f"operator {op!r} cannot be applied to wildcard in {original!r}")
                parts = raw_version.lstrip("v").split(".")
                numeric = []
                for part in parts:
                    if part.lower() in ("*", "x"):
                        break
                    numeric.append(int(part))
                if not numeric:
                    comparators.append((">=", Version("0.0.0")))
                    continue
                lo_parts = numeric + [0] * (3 - len(numeric))
                lo = Version(lo_parts[:3])
                hi = lo_parts[:3]
                index = max(0, len(numeric) - 1)
                hi[index] += 1
                for tail in range(index + 1, 3):
                    hi[tail] = 0
                comparators.extend([(">=", lo), ("<", Version(hi))])
                continue
            version = Version(raw_version)
            if op == "^":
                comparators.append((">=", version))
                core = list(version._normalized_core(3))
                upper = [core[0] + 1, 0, 0] if core[0] > 0 else [0, core[1] + 1, 0] if core[1] > 0 else [0, 0, core[2] + 1]
                comparators.append(("<", Version(upper)))
            elif op == "~":
                comparators.append((">=", version))
                core = list(version._normalized_core(3))
                declared = len(raw_version.lstrip("v").split("+", 1)[0].split("-", 1)[0].split("."))
                upper = [core[0] + 1, 0, 0] if declared <= 1 else [core[0], core[1] + 1, 0]
                comparators.append(("<", Version(upper)))
            else:
                comparators.append((op or "=", version))
        return comparators

    def contains(self, version: Version | str | Sequence[int]) -> bool:
        candidate = Version.coerce(version)
        for comparators in self.alternatives:
            if not self._matches_branch(candidate, comparators):
                continue
            if candidate.prerelease:
                allowed = any(other.prerelease and other._normalized_core(3) == candidate._normalized_core(3) for _, other in comparators)
                if not allowed:
                    continue
            return True
        return False

    @staticmethod
    def _matches_branch(candidate: Version, comparators: Sequence[tuple[str, Version]]) -> bool:
        for op, wanted in comparators:
            if op in ("=", "=="):
                if candidate != wanted:
                    return False
            elif op == ">":
                if not candidate > wanted:
                    return False
            elif op == ">=":
                if not candidate >= wanted:
                    return False
            elif op == "<":
                if not candidate < wanted:
                    return False
            elif op == "<=":
                if not candidate <= wanted:
                    return False
        return True

    def __str__(self) -> str:
        return self.text

# ---------------------------------------------------------------------------
# Bounded folder and ZIP scanning


@dataclass(frozen=True)
class ScanLimits:
    max_files: int = MAX_SOURCE_FILES
    max_file_bytes: int = MAX_FILE_BYTES
    max_total_bytes: int = MAX_TOTAL_BYTES
    max_compression_ratio: int = MAX_COMPRESSION_RATIO


@dataclass(frozen=True)
class ScannedTree:
    files: Mapping[str, bytes]
    kind: str
    origin: str


def _check_safe_relative(path: str) -> str:
    if not isinstance(path, str) or not path:
        raise ScanError("E_UNSAFE_PATH", "empty archive path")
    if "\x00" in path or any(ord(ch) < 32 for ch in path):
        raise ScanError("E_UNSAFE_PATH", f"control character in path {path!r}", path)
    if "\\" in path:
        raise ScanError("E_UNSAFE_PATH", f"backslash is not allowed in archive path {path!r}", path)
    if path.startswith("/") or re.match(r"^[A-Za-z]:", path):
        raise ScanError("E_UNSAFE_PATH", f"absolute path is not allowed: {path!r}", path)
    if len(path) > 1024:
        raise ScanError("E_UNSAFE_PATH", "path is too long", path)
    for part in path.split("/"):
        if not part or part in (".", ".."):
            raise ScanError("E_UNSAFE_PATH", f"unsafe path segment in {path!r}", path)
        if len(part) > 255 or part.endswith((".", " ")):
            raise ScanError("E_UNSAFE_PATH", f"non-portable path segment {part!r}", path)
        if part.split(".", 1)[0].lower() in _WINDOWS_RESERVED:
            raise ScanError("E_UNSAFE_PATH", f"reserved path segment {part!r}", path)
    return path


def _track_path(seen: dict[str, str], path: str) -> None:
    folded = path.casefold()
    if folded in seen:
        other = seen[folded]
        if other == path:
            raise ScanError("E_DUPLICATE_PATH", f"duplicate archive entry {path!r}", path)
        raise ScanError("E_PATH_COLLISION", f"paths collide on case-insensitive filesystems: {other!r} and {path!r}", path)
    seen[folded] = path


def scan_folder(path: str | os.PathLike[str], *, limits: ScanLimits | None = None) -> ScannedTree:
    """Read a regular directory without following symlinks."""
    limits = limits or ScanLimits()
    root = Path(path)
    try:
        root_stat = root.lstat()
    except OSError as exc:
        raise ScanError("E_SOURCE_MISSING", f"cannot inspect source: {exc}", str(root)) from exc
    if stat.S_ISLNK(root_stat.st_mode) or not stat.S_ISDIR(root_stat.st_mode):
        raise ScanError("E_SOURCE_TYPE", "source folder must be a real directory", str(root))
    files: dict[str, bytes] = {}
    seen: dict[str, str] = {}
    total = 0
    pending: list[tuple[Path, str]] = [(root, "")]
    while pending:
        directory, prefix = pending.pop()
        try:
            entries = sorted(os.scandir(directory), key=lambda e: e.name, reverse=True)
        except OSError as exc:
            raise ScanError("E_SOURCE_READ", f"cannot list directory: {exc}", prefix or ".") from exc
        for entry in entries:
            rel = f"{prefix}/{entry.name}" if prefix else entry.name
            _check_safe_relative(rel)
            try:
                if entry.is_symlink():
                    raise ScanError("E_SYMLINK", "symlinks are not allowed in pack sources", rel)
                if entry.is_dir(follow_symlinks=False):
                    pending.append((Path(entry.path), rel))
                    continue
                if not entry.is_file(follow_symlinks=False):
                    raise ScanError("E_SOURCE_TYPE", "only regular files and directories are allowed", rel)
                _track_path(seen, rel)
                if len(files) + 1 > limits.max_files:
                    raise ScanError("E_TOO_MANY_FILES", "source contains too many files", rel)
                size = entry.stat(follow_symlinks=False).st_size
                if size > limits.max_file_bytes:
                    raise ScanError("E_FILE_TOO_LARGE", f"file exceeds {limits.max_file_bytes} byte limit", rel)
                total += size
                if total > limits.max_total_bytes:
                    raise ScanError("E_SOURCE_TOO_LARGE", f"source exceeds {limits.max_total_bytes} byte limit", rel)
                with open(entry.path, "rb") as handle:
                    data = handle.read(limits.max_file_bytes + 1)
                if len(data) > limits.max_file_bytes or len(data) != size:
                    raise ScanError("E_SOURCE_CHANGED", "file changed while scanning or exceeds limits", rel)
                files[rel] = data
            except OSError as exc:
                raise ScanError("E_SOURCE_READ", f"cannot read source entry: {exc}", rel) from exc
    return ScannedTree(files=dict(sorted(files.items())), kind="folder", origin=str(root))


def scan_zip(path: str | os.PathLike[str], *, limits: ScanLimits | None = None) -> ScannedTree:
    """Safely read a ZIP without extracting or trusting ZIP metadata."""
    limits = limits or ScanLimits()
    archive = Path(path)
    files: dict[str, bytes] = {}
    seen: dict[str, str] = {}
    total = 0
    try:
        with zipfile.ZipFile(archive, "r") as zf:
            infos = zf.infolist()
            if len(infos) > limits.max_files * 2:
                raise ScanError("E_TOO_MANY_FILES", "archive contains too many entries", archive.name)
            file_infos: list[tuple[zipfile.ZipInfo, str]] = []
            for info in infos:
                raw = info.filename
                if raw.endswith("/"):
                    _check_safe_relative(raw.rstrip("/"))
                    if info.flag_bits & 0x1:
                        raise ScanError("E_ZIP_ENCRYPTED", "encrypted archive entries are not allowed", raw)
                    continue
                rel = _check_safe_relative(raw)
                if info.flag_bits & 0x1:
                    raise ScanError("E_ZIP_ENCRYPTED", "encrypted archive entries are not allowed", rel)
                mode = info.external_attr >> 16
                file_type = stat.S_IFMT(mode)
                if file_type:
                    if stat.S_ISLNK(mode):
                        raise ScanError("E_SYMLINK", "ZIP symlinks are not allowed", rel)
                    if not (stat.S_ISREG(mode) or stat.S_ISDIR(mode)):
                        raise ScanError("E_SOURCE_TYPE", "ZIP special files are not allowed", rel)
                if info.compress_type not in (zipfile.ZIP_STORED, zipfile.ZIP_DEFLATED, zipfile.ZIP_BZIP2, zipfile.ZIP_LZMA):
                    raise ScanError("E_ZIP_METHOD", f"unsupported ZIP compression method {info.compress_type}", rel)
                if info.file_size < 0 or info.compress_size < 0:
                    raise ScanError("E_ZIP_CORRUPT", "invalid ZIP size metadata", rel)
                if info.file_size > limits.max_file_bytes:
                    raise ScanError("E_FILE_TOO_LARGE", f"archive entry exceeds {limits.max_file_bytes} byte limit", rel)
                if info.file_size >= RATIO_CHECK_FLOOR:
                    if info.compress_size == 0 or info.file_size / info.compress_size > limits.max_compression_ratio:
                        raise ScanError("E_ZIP_BOMB", "archive entry exceeds compression ratio limit", rel)
                total += info.file_size
                if total > limits.max_total_bytes:
                    raise ScanError("E_SOURCE_TOO_LARGE", f"archive exceeds {limits.max_total_bytes} byte limit", rel)
                _track_path(seen, rel)
                file_infos.append((info, rel))
            if len(file_infos) > limits.max_files:
                raise ScanError("E_TOO_MANY_FILES", "archive contains too many files", archive.name)
            actual_total = 0
            for info, rel in sorted(file_infos, key=lambda pair: pair[1]):
                chunks: list[bytes] = []
                actual_size = 0
                try:
                    with zf.open(info, "r") as handle:
                        while True:
                            chunk = handle.read(min(65536, limits.max_file_bytes + 1))
                            if not chunk:
                                break
                            actual_size += len(chunk)
                            actual_total += len(chunk)
                            if actual_size > limits.max_file_bytes:
                                raise ScanError("E_FILE_TOO_LARGE", "archive entry exceeds uncompressed limit", rel)
                            if actual_total > limits.max_total_bytes:
                                raise ScanError("E_SOURCE_TOO_LARGE", "archive exceeds uncompressed byte limit", rel)
                            chunks.append(chunk)
                except ScanError:
                    raise
                except (OSError, zipfile.BadZipFile, RuntimeError, NotImplementedError) as exc:
                    raise ScanError("E_ZIP_CORRUPT", f"cannot read ZIP entry: {exc}", rel) from exc
                if actual_size != info.file_size:
                    raise ScanError("E_ZIP_CORRUPT", "ZIP entry size does not match its directory record", rel)
                files[rel] = b"".join(chunks)
    except ScanError:
        raise
    except (OSError, zipfile.BadZipFile) as exc:
        raise ScanError("E_ZIP_CORRUPT", f"invalid ZIP archive: {exc}", archive.name) from exc
    return ScannedTree(files=dict(sorted(files.items())), kind="zip", origin=str(archive))


def scan_source(path: str | os.PathLike[str], *, limits: ScanLimits | None = None) -> ScannedTree:
    source = Path(path)
    return scan_zip(source, limits=limits) if source.suffix.lower() == ".zip" else scan_folder(source, limits=limits)


def write_scanned_tree(tree: ScannedTree, destination: Path) -> None:
    destination.mkdir(parents=True, exist_ok=True)
    for rel in sorted(tree.files):
        _check_safe_relative(rel)
        target = destination.joinpath(*rel.split("/"))
        target.parent.mkdir(parents=True, exist_ok=True)
        with open(target, "wb") as handle:
            handle.write(tree.files[rel])


# ---------------------------------------------------------------------------
# JSON parsing and deterministic publication


def _find_key_location(text: str, key: str, occurrence: int = 1) -> tuple[int, int] | None:
    needle = json.dumps(key, ensure_ascii=False)
    start = 0
    index = -1
    for _ in range(occurrence):
        index = text.find(needle, start)
        if index < 0:
            return None
        start = index + len(needle)
    before = text[:index]
    return before.count("\n") + 1, index - before.rfind("\n")


def _unique_object(pairs: list[tuple[str, Any]]) -> dict[str, Any]:
    result: dict[str, Any] = {}
    for key, value in pairs:
        if key in result:
            raise _DuplicateKey(key)
        result[key] = value
    return result


def parse_json_bytes(data: bytes) -> Any:
    try:
        text = data.decode("utf-8-sig")
    except UnicodeDecodeError as exc:
        raise JsonInputError(f"file is not valid UTF-8: {exc}") from exc
    try:
        return json.loads(text, object_pairs_hook=_unique_object, parse_constant=lambda value: (_ for _ in ()).throw(_BadConstant(value)))
    except _DuplicateKey as exc:
        location = _find_key_location(text, exc.key, 2)
        raise JsonInputError(str(exc), *(location or (None, None))) from exc
    except _BadConstant as exc:
        raise JsonInputError(str(exc)) from exc
    except json.JSONDecodeError as exc:
        raise JsonInputError(exc.msg, exc.lineno, exc.colno) from exc


def _json_bytes(value: Any) -> bytes:
    return (json.dumps(value, ensure_ascii=False, indent=2, sort_keys=True, allow_nan=False) + "\n").encode("utf-8")


def atomic_write_bytes(path: Path, data: bytes) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    temp = path.parent / f".{path.name}.{uuid.uuid4().hex}.tmp"
    try:
        with open(temp, "wb") as handle:
            handle.write(data)
            handle.flush()
            os.fsync(handle.fileno())
        os.replace(temp, path)
    finally:
        if temp.exists():
            temp.unlink()


def _tree_file_digest(root: Path) -> str:
    digest = hashlib.sha256()
    if not root.exists():
        digest.update(b"<missing>")
        return digest.hexdigest()
    for directory, dirnames, filenames in os.walk(root, followlinks=False):
        dirnames.sort()
        filenames.sort()
        base = Path(directory)
        for dirname in dirnames:
            candidate = base / dirname
            if candidate.is_symlink():
                raise ValueError(f"symlink not allowed in tree: {candidate}")
        for filename in filenames:
            candidate = base / filename
            if candidate.is_symlink() or not candidate.is_file():
                raise ValueError(f"non-regular file in tree: {candidate}")
            rel = candidate.relative_to(root).as_posix()
            data = candidate.read_bytes()
            digest.update(rel.encode("utf-8"))
            digest.update(b"\0")
            digest.update(str(len(data)).encode("ascii"))
            digest.update(b"\0")
            digest.update(data)
            digest.update(b"\0")
    return digest.hexdigest()


def _copy_tree(source: Path, destination: Path) -> None:
    if destination.exists():
        raise FileExistsError(destination)
    destination.mkdir(parents=True)
    for directory, dirnames, filenames in os.walk(source, followlinks=False):
        dirnames.sort()
        filenames.sort()
        base = Path(directory)
        rel = base.relative_to(source)
        for dirname in dirnames:
            candidate = base / dirname
            if candidate.is_symlink():
                raise ValueError(f"symlink not allowed in tree: {candidate}")
            (destination / rel / dirname).mkdir(parents=True, exist_ok=True)
        for filename in filenames:
            candidate = base / filename
            if candidate.is_symlink() or not candidate.is_file():
                raise ValueError(f"non-regular file in tree: {candidate}")
            target = destination / rel / filename
            target.parent.mkdir(parents=True, exist_ok=True)
            shutil.copy2(candidate, target)


def _remove_tree(path: Path) -> None:
    if path.is_symlink():
        path.unlink()
    elif path.exists():
        shutil.rmtree(path)


def _fsync_directory(path: Path) -> None:
    try:
        fd = os.open(path, os.O_RDONLY)
    except OSError:
        return
    try:
        os.fsync(fd)
    except OSError:
        pass
    finally:
        os.close(fd)


def publish_tree(source: str | os.PathLike[str], destination: str | os.PathLike[str]) -> None:
    """Publish a complete directory atomically and restore the old copy on error."""
    source_path = Path(source)
    destination_path = Path(destination)
    if not source_path.is_dir() or source_path.is_symlink():
        raise ValueError("publish source must be a real directory")
    source_resolved = source_path.resolve()
    destination_resolved = destination_path.resolve(strict=False)
    if destination_resolved == source_resolved or destination_resolved in source_resolved.parents:
        raise ValueError("publish source and destination overlap")
    if destination_path.exists() and (destination_path.is_symlink() or not destination_path.is_dir()):
        raise ValueError("publish destination must be a directory")
    destination_path.parent.mkdir(parents=True, exist_ok=True)
    backup = destination_path.parent / f".{destination_path.name}.old-{uuid.uuid4().hex}"
    moved_old = False
    try:
        if destination_path.exists():
            os.replace(destination_path, backup)
            moved_old = True
        os.replace(source_path, destination_path)
        _fsync_directory(destination_path.parent)
    except Exception:
        if moved_old and backup.exists() and not destination_path.exists():
            os.replace(backup, destination_path)
        raise
    finally:
        if backup.exists():
            shutil.rmtree(backup)


def publish_staging(staging: Path, destination: Path, *, cache_dir: Path | None = None, cache_key: str | None = None) -> Path:
    if cache_dir is not None and cache_key:
        cached = cache_dir / "v1" / cache_key
        if not cached.exists():
            cache_temp = cache_dir / "v1" / f".{cache_key}.tmp-{uuid.uuid4().hex}"
            cache_temp.parent.mkdir(parents=True, exist_ok=True)
            try:
                _copy_tree(staging, cache_temp)
                publish_tree(cache_temp, cached)
            finally:
                if cache_temp.exists():
                    shutil.rmtree(cache_temp)
    publish_tree(staging, destination)
    return destination

# ---------------------------------------------------------------------------
# Pack model and dependency resolution


@dataclass
class PackSpec:
    id: str
    name: str
    version: Version
    authors: list[str]
    description: str
    type: str
    requires: dict[str, str]
    dependencies: dict[str, str]
    namespace: str
    source_name: str
    tree: ScannedTree
    prefix: str
    manifest_rel: str

    def source_path(self, rel: str) -> str:
        inner = f"{self.prefix}/{rel}" if self.prefix and rel else (self.prefix or rel)
        return f"packs/{self.source_name}!/{inner}" if self.tree.kind == "zip" else f"packs/{self.source_name}/{inner}"

    def file_bytes(self, rel: str) -> bytes:
        inner = f"{self.prefix}/{rel}" if self.prefix and rel else (self.prefix or rel)
        return self.tree.files[inner]

    def files_under(self, prefix: str) -> Iterable[tuple[str, bytes]]:
        combined = f"{self.prefix}/{prefix}" if self.prefix else prefix
        stem = combined.rstrip("/") + "/"
        for path in sorted(self.tree.files):
            if path.startswith(stem):
                yield path[len(combined):].lstrip("/"), self.tree.files[path]

    @property
    def manifest_location(self) -> str:
        return self.source_path("pack.json")

    @property
    def registry_info(self) -> dict[str, Any]:
        return {
            "id": self.id,
            "name": self.name,
            "version": str(self.version),
            "authors": list(self.authors),
            "description": self.description,
            "dependencies": {key: self.dependencies[key] for key in sorted(self.dependencies)},
        }


@dataclass
class RawDefinition:
    id: str
    spec: PackSpec
    rel_path: str
    data: dict[str, Any]

    @property
    def location(self) -> str:
        return self.spec.source_path(self.rel_path)


@dataclass
class DisplayDefinition:
    id: str
    spec: PackSpec
    rel_path: str
    data: dict[str, Any]

    @property
    def location(self) -> str:
        return self.spec.source_path(self.rel_path)


@dataclass
class PatchOperation:
    spec: PackSpec
    rel_path: str
    target: str
    replace: dict[str, Any]

    @property
    def location(self) -> str:
        return self.spec.source_path(self.rel_path)


@dataclass
class Preparation:
    root: Path
    base: Path
    packs: list[PackSpec]
    items: list[dict[str, Any]]
    warnings: list[str]
    diagnostics: list[Diagnostic]
    active_namespaces: list[str]


@dataclass
class CompilationResult:
    success: bool
    root: Path
    output: Path | None
    registry: dict[str, Any] | None
    diagnostics: list[Diagnostic]
    packs: list[PackSpec] = field(default_factory=list)
    items: list[dict[str, Any]] = field(default_factory=list)
    cache_key: str | None = None
    cache_hit: bool = False

    @property
    def warnings(self) -> list[str]:
        return [d.message for d in self.diagnostics if not d.is_error]


def _display_location(tree_or_spec: Any, rel: str, source_name: str | None = None, prefix: str = "", kind: str | None = None) -> str:
    if isinstance(tree_or_spec, PackSpec):
        return tree_or_spec.source_path(rel)
    assert source_name is not None and kind is not None
    inner = f"{prefix}/{rel}" if prefix and rel else (prefix or rel)
    return f"packs/{source_name}!/{inner}" if kind == "zip" else f"packs/{source_name}/{inner}"


def _manifest_prefix(tree: ScannedTree, bag: DiagnosticBag, label: str) -> tuple[str, str] | None:
    if "pack.json" in tree.files:
        return "", "pack.json"
    candidates = sorted(path for path in tree.files if path.endswith("/pack.json") and path.count("/") == 1)
    if len(candidates) == 1:
        return candidates[0][:-len("/pack.json")], candidates[0]
    if not candidates:
        bag.error("E_MISSING_MANIFEST", "pack source has no pack.json at its root", path=label)
    else:
        bag.error("E_MANIFEST_AMBIGUOUS", "source contains multiple top-level pack.json files", path=label)
    return None


def _load_json_file(tree_or_spec: Any, rel: str, display_path: str, bag: DiagnosticBag, *, pack: str | None = None) -> Any | None:
    try:
        data = tree_or_spec.file_bytes(rel) if isinstance(tree_or_spec, PackSpec) else tree_or_spec.files[rel]
        return parse_json_bytes(data)
    except JsonInputError as exc:
        bag.error("E_JSON", str(exc), path=display_path, line=exc.line, column=exc.column, pack=pack)
    except KeyError:
        bag.error("E_MISSING_FILE", f"missing file {rel}", path=display_path, pack=pack)
    return None


def _load_config(root: Path, bag: DiagnosticBag) -> tuple[list[str], list[str]]:
    path = root / "config" / "packs.json"
    if not path.exists():
        return [], []
    if not path.is_file() or path.is_symlink():
        bag.error("E_CONFIG", "config/packs.json must be a regular file", path="config/packs.json")
        return [], []
    try:
        data = parse_json_bytes(path.read_bytes())
    except (OSError, JsonInputError) as exc:
        if isinstance(exc, JsonInputError):
            bag.error("E_JSON", str(exc), path="config/packs.json", line=exc.line, column=exc.column)
        else:
            bag.error("E_CONFIG", f"cannot read config/packs.json: {exc}", path="config/packs.json")
        return [], []
    if not isinstance(data, dict):
        bag.error("E_CONFIG", "config/packs.json must be a JSON object", path="config/packs.json")
        return [], []
    result: list[list[str]] = []
    for key in ("disabled", "order"):
        value = data.get(key, [])
        if value is None:
            value = []
        if not isinstance(value, list) or not all(isinstance(v, str) for v in value):
            bag.error("E_CONFIG", f"{key} must be an array of pack IDs", path="config/packs.json", field=key)
            value = []
        seen: set[str] = set()
        clean: list[str] = []
        for item in value:
            if item in seen:
                bag.warning("W_CONFIG_DUPLICATE", f"duplicate pack ID {item!r} in {key}", path="config/packs.json", field=key)
                continue
            seen.add(item)
            clean.append(item)
        result.append(clean)
    return result[0], result[1]


def _validate_pack_manifest(data: Any, *, tree: ScannedTree, source_name: str, prefix: str,
                            manifest_rel: str, bag: DiagnosticBag) -> PackSpec | None:
    location = _display_location(tree, manifest_rel, source_name, prefix, tree.kind)
    if not isinstance(data, dict):
        bag.error("E_MANIFEST_TYPE", "pack.json must contain a JSON object", path=location)
        return None
    pack_id = data.get("id")
    pack_label = pack_id if isinstance(pack_id, str) else None
    start_errors = len(bag.errors)

    def fail(code: str, message: str, field_name: str | None = None) -> None:
        bag.error(code, message, path=location, pack=pack_label, field=field_name)

    if "format_version" not in data:
        fail("E_MANIFEST_FIELD", "format_version is required", "format_version")
    elif type(data.get("format_version")) is not int or data.get("format_version") != FORMAT_VERSION:
        fail("E_MANIFEST_VERSION", f"format_version must be {FORMAT_VERSION}", "format_version")
    if not isinstance(pack_id, str) or not PACK_ID_RE.fullmatch(pack_id):
        fail("E_PACK_ID", "id must match ^[a-z][a-z0-9_]{0,31}$", "id")
    name = data.get("name")
    if not isinstance(name, str) or not name.strip() or len(name) > 128:
        fail("E_PACK_FIELD", "name must be a non-empty string of at most 128 characters", "name")
    description = data.get("description", "")
    if not isinstance(description, str) or len(description) > 4096:
        fail("E_PACK_FIELD", "description must be a string of at most 4096 characters", "description")
    version_obj = None
    try:
        version_obj = Version.coerce(data.get("version"))
    except (ValueError, TypeError):
        fail("E_PACK_VERSION", "version must be a semantic version string", "version")
    authors = data.get("authors")
    if not isinstance(authors, list) or not authors or not all(isinstance(a, str) and a.strip() for a in authors):
        fail("E_PACK_FIELD", "authors must be a non-empty array of strings", "authors")
        authors = []
    pack_type = data.get("type")
    if pack_type not in PACK_TYPES:
        fail("E_PACK_TYPE", "type must be content, patch, or resource", "type")

    def string_map(field_name: str) -> dict[str, str]:
        raw = data.get(field_name, {})
        if not isinstance(raw, dict):
            fail("E_PACK_FIELD", f"{field_name} must be an object", field_name)
            return {}
        clean: dict[str, str] = {}
        for dep, constraint in raw.items():
            if not isinstance(dep, str) or not dep:
                fail("E_PACK_FIELD", f"{field_name} keys must be pack IDs", field_name)
                continue
            if not isinstance(constraint, str):
                fail("E_PACK_FIELD", f"{field_name}.{dep} must be a version range string", f"{field_name}.{dep}")
                continue
            try:
                VersionRange.parse(constraint)
            except ValueError as exc:
                fail("E_VERSION_RANGE", str(exc), f"{field_name}.{dep}")
                continue
            clean[dep] = constraint.strip()
        return clean

    requires = string_map("requires")
    dependencies = string_map("dependencies")
    if len(bag.errors) != start_errors:
        return None
    assert isinstance(pack_id, str) and isinstance(name, str) and version_obj is not None and isinstance(pack_type, str)
    namespace = "bedrock_throw" if pack_id == "default" else pack_id
    return PackSpec(pack_id, name.strip(), version_obj, [a.strip() for a in authors], description,
                    pack_type, requires, dependencies, namespace, source_name, tree, prefix, manifest_rel)


def _raw_manifest_id(tree: ScannedTree, prefix: str) -> str | None:
    rel = f"{prefix}/pack.json" if prefix else "pack.json"
    try:
        data = parse_json_bytes(tree.files[rel])
    except (KeyError, JsonInputError):
        return None
    return data.get("id") if isinstance(data, dict) and isinstance(data.get("id"), str) else None


def _bundled_root() -> Path:
    meipass = getattr(sys, "_MEIPASS", None)
    return Path(meipass) if isinstance(meipass, str) and meipass else Path(__file__).resolve().parents[2]


def discover_packs(root: Path, bag: DiagnosticBag) -> tuple[list[PackSpec], list[str], list[str]]:
    disabled, order = _load_config(root, bag)
    packs_dir = root / "packs"
    discovered: list[PackSpec] = []
    disabled_seen: set[str] = set()
    frozen = bool(getattr(sys, "frozen", False))
    valid_packs_dir = packs_dir.exists() and packs_dir.is_dir() and not packs_dir.is_symlink()
    if not valid_packs_dir and not frozen:
        bag.error("E_PACKS_DIR", "root must contain a real packs/ directory", path="packs")
        return [], disabled, order
    entries = []
    if valid_packs_dir:
        try:
            entries = sorted(os.scandir(packs_dir), key=lambda entry: entry.name)
        except OSError as exc:
            bag.error("E_PACKS_DIR", f"cannot read packs/: {exc}", path="packs")
            return [], disabled, order
    disabled_set = set(disabled)

    def scan_entry(entry: Any, *, name: str | None = None, source: Path | None = None,
                   label_name: str | None = None) -> None:
        entry_name = name if name is not None else entry.name
        if entry_name.startswith("."):
            return
        if source is None:
            is_zip = entry.is_file(follow_symlinks=False) and entry_name.lower().endswith(".zip")
            is_dir = entry.is_dir(follow_symlinks=False)
            if entry.is_symlink() or not (is_zip or is_dir):
                bag.error("E_PACK_SOURCE", "packs/ may contain only directories and .zip files", path=f"packs/{entry_name}")
                return
            source_path = Path(entry.path)
        else:
            source_path = source
            is_zip = entry_name.lower().endswith(".zip")
        label = f"packs/{label_name or entry_name}"
        try:
            tree = scan_zip(source_path) if is_zip else scan_folder(source_path)
        except ScanError as exc:
            location = f"{label}!/{exc.path}" if is_zip and exc.path else f"{label}/{exc.path}" if exc.path else label
            bag.error(exc.code, str(exc), path=location)
            return
        manifest = _manifest_prefix(tree, bag, label)
        if manifest is None:
            return
        prefix, manifest_rel = manifest
        raw_id = _raw_manifest_id(tree, prefix)
        stem = Path(entry_name).stem
        if (raw_id in disabled_set) or (raw_id is None and stem in disabled_set):
            matched = raw_id or stem
            disabled_seen.add(matched)
            bag.warning("W_PACK_DISABLED", f"pack {matched!r} is disabled", path=_display_location(tree, manifest_rel, entry_name, prefix, tree.kind), pack=raw_id)
            return
        manifest_rel_full = f"{prefix}/{manifest_rel}" if prefix else manifest_rel
        manifest_loc = _display_location(tree, manifest_rel_full, entry_name, "", tree.kind)
        data = _load_json_file(tree, manifest_rel_full, manifest_loc, bag)
        if data is None:
            return
        spec = _validate_pack_manifest(data, tree=tree, source_name=entry_name, prefix=prefix, manifest_rel=manifest_rel, bag=bag)
        if spec is not None:
            if spec.id in disabled_set:
                disabled_seen.add(spec.id)
            discovered.append(spec)

    for entry in entries:
        scan_entry(entry)

    local_default = any(
        not entry.name.startswith(".") and entry.name.casefold() in ("default", "default.zip")
        for entry in entries
    )
    if frozen and not local_default and not any(spec.id == "default" for spec in discovered):
        bundled_default = _bundled_root() / "packs" / "default"
        if bundled_default.is_dir() and not bundled_default.is_symlink():
            scan_entry(None, name="default", source=bundled_default, label_name="default")
    for requested in disabled:
        if requested not in disabled_seen:
            bag.warning("W_UNKNOWN_DISABLED", f"disabled pack {requested!r} was not found")
    seen_ids: dict[str, PackSpec] = {}
    unique: list[PackSpec] = []
    for spec in discovered:
        if spec.id in seen_ids:
            other = seen_ids[spec.id]
            bag.error("E_DUPLICATE_PACK", f"duplicate pack id {spec.id!r}; first declared by packs/{other.source_name}", path=spec.manifest_location, pack=spec.id, field="id")
            continue
        seen_ids[spec.id] = spec
        unique.append(spec)
    return unique, disabled, order

def default_host_version(root: Path, base: Path, override: str | None = None) -> Version | None:
    if override:
        return Version(override)
    candidates = [root / "version.lua", base / "version.lua", _bundled_root() / "version.lua"]
    for candidate in candidates:
        try:
            text = candidate.read_text(encoding="utf-8")
        except OSError:
            continue
        match = re.search(r"BT_VERSION\s*=\s*[\"']([^\"']+)[\"']", text)
        if match:
            try:
                return Version(match.group(1))
            except ValueError:
                continue
    return None


def order_packs(packs: Sequence[PackSpec], order: Sequence[str], bag: DiagnosticBag, *,
                host_version: Version | None = None, host_version_error: str | None = None) -> list[PackSpec]:
    by_id = {pack.id: pack for pack in packs}
    order_index = {pack_id: index for index, pack_id in enumerate(order)}
    def rank(pack_id: str) -> tuple[int, int, str]:
        return (0, order_index[pack_id], pack_id) if pack_id in order_index else (1, 0, pack_id)
    ranked = sorted(packs, key=lambda spec: rank(spec.id))
    state = {pack.id: 0 for pack in packs}
    stack: list[str] = []
    result: list[PackSpec] = []
    for pack in packs:
        for required, expression in sorted(pack.requires.items()):
            if required != "bedrock_throw":
                bag.warning("W_REQUIRE_UNKNOWN", f"unknown runtime requirement {required!r}", path=pack.manifest_location, pack=pack.id, field=f"requires.{required}")
                continue
            if host_version is None:
                bag.error("E_HOST_VERSION", host_version_error or "host version is unknown; pass --host-version", path=pack.manifest_location, pack=pack.id, field=f"requires.{required}")
                continue
            if not VersionRange.parse(expression).contains(host_version):
                bag.error("E_RUNTIME_VERSION", f"requires bedrock_throw {expression}, host is {host_version}", path=pack.manifest_location, pack=pack.id, field=f"requires.{required}")
    def visit(pack: PackSpec) -> None:
        state[pack.id] = 1
        stack.append(pack.id)
        for dep_id, expression in sorted(pack.dependencies.items(), key=lambda pair: rank(pair[0])):
            dep = by_id.get(dep_id)
            if dep is None:
                bag.error("E_DEPENDENCY_MISSING", f"dependency {dep_id!r} is not an enabled pack", path=pack.manifest_location, pack=pack.id, field=f"dependencies.{dep_id}")
                continue
            if not VersionRange.parse(expression).contains(dep.version):
                bag.error("E_DEPENDENCY_VERSION", f"requires {dep_id} {expression}, found {dep.version}", path=pack.manifest_location, pack=pack.id, field=f"dependencies.{dep_id}")
            if state[dep.id] == 1:
                start = stack.index(dep.id) if dep.id in stack else 0
                bag.error("E_DEPENDENCY_CYCLE", f"dependency cycle: {' -> '.join(stack[start:] + [dep.id])}", path=pack.manifest_location, pack=pack.id, field=f"dependencies.{dep_id}")
            elif state[dep.id] == 0:
                visit(dep)
        stack.pop()
        state[pack.id] = 2
        result.append(pack)
    for pack in ranked:
        if state[pack.id] == 0:
            visit(pack)
    unique: list[PackSpec] = []
    seen: set[str] = set()
    for pack in result:
        if pack.id not in seen:
            seen.add(pack.id)
            unique.append(pack)
    return unique

# ---------------------------------------------------------------------------
# Definitions, display catalogs, inheritance, and patches


def flight_for(item_id: str) -> str:
    if item_id in LEGACY_FLIGHT_IDS:
        return LEGACY_FLIGHT_IDS[item_id]
    namespace, key = item_id.split(":", 1)
    return f"{namespace}:{key}_flight"


def _deep_merge(base: Any, override: Any) -> Any:
    if isinstance(base, dict) and isinstance(override, dict):
        result = deepcopy(base)
        for key, value in override.items():
            result[key] = _deep_merge(result.get(key), value) if key in result else deepcopy(value)
        return result
    return deepcopy(override)


def _discover_raw_definitions(spec: PackSpec, bag: DiagnosticBag) -> list[RawDefinition]:
    found: list[RawDefinition] = []
    expected = spec.namespace
    for rel, data_bytes in spec.files_under("data"):
        bits = rel.split("/")
        if len(bits) < 3 or bits[1] != "throwables":
            continue
        namespace = bits[0]
        rel_path = f"data/{rel}"
        location = spec.source_path(rel_path)
        if namespace != expected:
            bag.error("E_NAMESPACE", f"definition namespace {namespace!r} must be {expected!r}", path=location, pack=spec.id)
            continue
        if spec.type != "content":
            bag.error("E_PACK_TYPE_CONTENT", f"pack type {spec.type!r} cannot declare throwables", path=location, pack=spec.id)
            continue
        if not rel_path.lower().endswith(".json"):
            bag.error("E_DEFINITION_FILE", "throwable definitions must use .json files", path=location, pack=spec.id)
            continue
        data = _load_json_file(spec, rel_path, location, bag, pack=spec.id)
        if data is None:
            continue
        if not isinstance(data, dict):
            bag.error("E_DEFINITION_TYPE", "throwable definition must be a JSON object", path=location, pack=spec.id)
            continue
        item_id = data.get("id")
        if not isinstance(item_id, str) or not ITEM_ID_RE.fullmatch(item_id):
            bag.error("E_ITEM_ID", "id must be a namespaced lowercase identifier", path=location, pack=spec.id, field="id")
            continue
        if item_id.split(":", 1)[0] != expected:
            bag.error("E_ITEM_NAMESPACE", f"item id namespace must be {expected!r}", path=location, pack=spec.id, field="id")
            continue
        extends = data.get("extends")
        if extends is not None:
            if not isinstance(extends, str) or not ITEM_ID_RE.fullmatch(extends):
                bag.error("E_EXTENDS", "extends must be a namespaced item id", path=location, pack=spec.id, field="extends")
                continue
            if extends == item_id:
                bag.error("E_INHERIT_CYCLE", "an item cannot extend itself", path=location, pack=spec.id, field="extends")
                continue
        else:
            if not isinstance(data.get("name"), str) or not data.get("name", "").strip():
                bag.error("E_DEFINITION_FIELD", "root definitions require name", path=location, pack=spec.id, field="name")
            if data.get("kind") not in KINDS:
                bag.error("E_KIND", "root definitions require kind frag, smoke, flash, or bottle", path=location, pack=spec.id, field="kind")
        found.append(RawDefinition(item_id, spec, rel_path, data))
    return found


def _discover_displays(spec: PackSpec, bag: DiagnosticBag) -> list[DisplayDefinition]:
    found: list[DisplayDefinition] = []
    expected = spec.namespace
    for rel, data_bytes in spec.files_under("assets"):
        bits = rel.split("/")
        if len(bits) < 3 or bits[1] != "display" or not rel.lower().endswith(".json"):
            continue
        namespace = bits[0]
        rel_path = f"assets/{rel}"
        location = spec.source_path(rel_path)
        if namespace != expected:
            bag.error("E_DISPLAY_NAMESPACE", f"display namespace {namespace!r} must be {expected!r}", path=location, pack=spec.id)
            continue
        data = _load_json_file(spec, rel_path, location, bag, pack=spec.id)
        if data is None:
            continue
        if not isinstance(data, dict):
            bag.error("E_DISPLAY_TYPE", "display asset must be a JSON object", path=location, pack=spec.id)
            continue
        display_id = data.get("id")
        if display_id is None:
            display_id = f"{expected}:{Path(bits[2]).stem}"
        if not isinstance(display_id, str) or not ITEM_ID_RE.fullmatch(display_id):
            bag.error("E_DISPLAY_ID", "display id must be a namespaced lowercase identifier", path=location, pack=spec.id, field="id")
            continue
        if display_id.split(":", 1)[0] != expected:
            bag.error("E_DISPLAY_NAMESPACE", f"display id namespace must be {expected!r}", path=location, pack=spec.id, field="id")
            continue
        extends = data.get("extends")
        if extends is not None and (not isinstance(extends, str) or not ITEM_ID_RE.fullmatch(extends) or extends == display_id):
            bag.error("E_DISPLAY_EXTENDS", "display extends must be another namespaced display id", path=location, pack=spec.id, field="extends")
            continue
        found.append(DisplayDefinition(display_id, spec, rel_path, data))
    return found


def _unique_definitions(definitions: Sequence[Any], label: str, bag: DiagnosticBag) -> dict[str, Any]:
    result: dict[str, Any] = {}
    for definition in definitions:
        if definition.id in result:
            first = result[definition.id]
            bag.error("E_DUPLICATE_ITEM" if label == "item" else "E_DUPLICATE_DISPLAY",
                      f"duplicate {label} id {definition.id!r}; first declared at {first.location}",
                      path=definition.location, pack=definition.spec.id, field="id")
            continue
        result[definition.id] = definition
    return result


def _resolve_catalog(definitions: dict[str, Any], label: str, bag: DiagnosticBag, *, is_item: bool) -> dict[str, dict[str, Any]]:
    state: dict[str, int] = {}
    resolved: dict[str, dict[str, Any]] = {}
    stack: list[str] = []

    def visit(def_id: str) -> None:
        if state.get(def_id) == 2:
            return
        definition = definitions[def_id]
        if state.get(def_id) == 1:
            return
        state[def_id] = 1
        stack.append(def_id)
        parent_id = definition.data.get("extends")
        parent: dict[str, Any] | None = None
        if isinstance(parent_id, str):
            if parent_id not in definitions:
                bag.error("E_EXTENDS_MISSING", f"{label} {def_id!r} extends unknown {parent_id!r}", path=definition.location, pack=definition.spec.id, field="extends")
            elif state.get(parent_id) == 1:
                start = stack.index(parent_id) if parent_id in stack else 0
                bag.error("E_INHERIT_CYCLE", f"{label} inheritance cycle: {' -> '.join(stack[start:] + [parent_id])}", path=definition.location, pack=definition.spec.id, field="extends")
            else:
                visit(parent_id)
                parent = resolved.get(parent_id)
        if parent is not None:
            parent = deepcopy(parent)
            if is_item:
                for inherited_key in ("id", "extends", "pack", "flight", "sounds", "smoke_particle"):
                    parent.pop(inherited_key, None)
            else:
                parent.pop("id", None)
                parent.pop("extends", None)
        merged = parent if parent is not None else {}
        own = deepcopy(definition.data)
        own.pop("extends", None)
        if is_item and parent_id is not None and "flight" in own:
            inherited_flight = flight_for(parent_id) if isinstance(parent_id, str) and ITEM_ID_RE.fullmatch(parent_id) else None
            if own["flight"] == inherited_flight:
                bag.error("E_INHERIT_FLIGHT", "a child definition cannot reuse its parent flight id", path=definition.location, pack=definition.spec.id, field="flight")
            elif own["flight"] != flight_for(def_id):
                bag.error("E_FLIGHT", f"explicit flight must be {flight_for(def_id)!r}", path=definition.location, pack=definition.spec.id, field="flight")
            own.pop("flight", None)
        if is_item and own.get("id") != def_id:
            own["id"] = def_id
        if not is_item:
            own.pop("id", None)
        merged = _deep_merge(merged, own)
        if is_item:
            merged["id"] = def_id
            merged.pop("extends", None)
        else:
            merged.pop("id", None)
            merged.pop("extends", None)
        resolved[def_id] = merged
        stack.pop()
        state[def_id] = 2

    for dep_id in definitions:
        if state.get(dep_id, 0) == 0:
            visit(dep_id)
    return resolved


def _discover_patches(spec: PackSpec, bag: DiagnosticBag) -> list[PatchOperation]:
    found: list[PatchOperation] = []
    for rel, _ in spec.files_under("patches"):
        if not rel.lower().endswith(".json"):
            continue
        rel_path = f"patches/{rel}"
        location = spec.source_path(rel_path)
        data = _load_json_file(spec, rel_path, location, bag, pack=spec.id)
        if data is None:
            continue
        if not isinstance(data, dict):
            bag.error("E_PATCH_TYPE", "patch file must be a JSON object", path=location, pack=spec.id)
            continue
        target = data.get("target")
        replace = data.get("replace")
        if not isinstance(target, str) or not ITEM_ID_RE.fullmatch(target):
            bag.error("E_PATCH_TARGET", "target must be a namespaced item id", path=location, pack=spec.id, field="target")
            continue
        if not isinstance(replace, dict) or not replace:
            bag.error("E_PATCH_REPLACE", "replace must be a non-empty object", path=location, pack=spec.id, field="replace")
            continue
        extras = set(data) - {"target", "replace"}
        if extras:
            bag.warning("W_PATCH_FIELD", f"unknown patch fields ignored: {', '.join(sorted(extras))}", path=location, pack=spec.id)
        valid = True
        for raw_path in replace:
            if not isinstance(raw_path, str):
                bag.error("E_PATCH_PATH", "patch paths must be strings", path=location, pack=spec.id, field="replace")
                valid = False
                continue
            parts = raw_path.split(".")
            if not raw_path or any(not part for part in parts):
                bag.error("E_PATCH_PATH", f"invalid dotted patch path {raw_path!r}", path=location, pack=spec.id, field=f"replace.{raw_path}")
                valid = False
                continue
            if parts[0] in PROTECTED_PATCH_ROOTS:
                code = "E_PATCH_GLOBAL" if parts[0] in {"debug", "config", "global", "settings"} else "E_PATCH_PROTECTED"
                bag.error(code, f"patch may not modify {raw_path!r}", path=location, pack=spec.id, field=f"replace.{raw_path}")
                valid = False
                continue
            if len(parts) > 1 and parts[0] == "rules" and parts[1] in DEBUG_RULE_KEYS:
                bag.error("E_PATCH_DEBUG", f"patch may not modify debug rule {raw_path!r}", path=location, pack=spec.id, field=f"replace.{raw_path}")
                valid = False
                continue
            if spec.type == "resource" and parts[0] != "display":
                bag.error("E_RESOURCE_PATCH", "resource packs may only patch display fields", path=location, pack=spec.id, field=f"replace.{raw_path}")
                valid = False
        if valid:
            found.append(PatchOperation(spec, rel_path, target, replace))
    return found


def _flatten_patch(parts: tuple[str, ...], value: Any) -> Iterable[tuple[tuple[str, ...], Any]]:
    if isinstance(value, dict) and value:
        for key in sorted(value):
            yield from _flatten_patch(parts + tuple(key.split(".")), value[key])
    else:
        yield parts, value


def _set_path(target: dict[str, Any], parts: tuple[str, ...], value: Any) -> None:
    node: dict[str, Any] = target
    for part in parts[:-1]:
        existing = node.get(part)
        if existing is None:
            existing = {}
            node[part] = existing
        if not isinstance(existing, dict):
            raise TypeError(f"{'.'.join(parts)} crosses non-object field {part!r}")
        node = existing
    node[parts[-1]] = deepcopy(value)


def _apply_patches(items: dict[str, dict[str, Any]], patches: Sequence[PatchOperation], bag: DiagnosticBag) -> None:
    applied: dict[str, dict[tuple[str, ...], tuple[str, str]]] = {}
    for patch in patches:
        if patch.target not in items:
            bag.error("E_PATCH_TARGET_MISSING", f"patch target {patch.target!r} does not exist", path=patch.location, pack=patch.spec.id, field="target")
            continue
        target_key = patch.spec.id + ":" + patch.rel_path
        target_applied = applied.setdefault(patch.target, {})
        pending: list[tuple[tuple[str, ...], Any, str]] = []
        conflict = False
        for raw_path in sorted(patch.replace):
            value = patch.replace[raw_path]
            logical_parts = tuple(raw_path.split("."))
            leaves = list(_flatten_patch(logical_parts, value))
            for parts, leaf_value in leaves:
                canonical = json.dumps(leaf_value, ensure_ascii=False, sort_keys=True, separators=(",", ":"), allow_nan=False)
                for existing_parts, (existing_value, existing_origin) in target_applied.items():
                    overlapping = (parts == existing_parts or parts[:len(existing_parts)] == existing_parts or existing_parts[:len(parts)] == parts)
                    if overlapping and existing_value != canonical:
                        bag.error("E_PATCH_CONFLICT", f"conflicting patches for {patch.target}.{'.'.join(parts)}: {existing_origin} and {target_key}", path=patch.location, pack=patch.spec.id, field=f"replace.{raw_path}")
                        conflict = True
                for existing_parts, existing_leaf, existing_canonical in pending:
                    overlapping = (parts == existing_parts or parts[:len(existing_parts)] == existing_parts or existing_parts[:len(parts)] == parts)
                    if overlapping and existing_canonical != canonical:
                        bag.error("E_PATCH_CONFLICT", f"conflicting fields in patch for {patch.target}.{'.'.join(parts)}: {existing_origin} and {target_key}", path=patch.location, pack=patch.spec.id, field=f"replace.{raw_path}")
                        conflict = True
                pending.append((parts, leaf_value, canonical))
        if conflict:
            continue
        try:
            for parts, leaf_value, canonical in pending:
                _set_path(items[patch.target], parts, leaf_value)
                target_applied[parts] = (canonical, target_key)
        except TypeError as exc:
            bag.error("E_PATCH_SHAPE", str(exc), path=patch.location, pack=patch.spec.id, field="replace")


def _attach_displays(items: Mapping[str, dict[str, Any]], owners: Mapping[str, RawDefinition],
                     displays: Mapping[str, dict[str, Any]], bag: DiagnosticBag) -> None:
    for item_id, item in items.items():
        reference = item.get("display")
        if isinstance(reference, str):
            resolved = displays.get(reference)
            if resolved is None:
                bag.error("E_DISPLAY_MISSING", f"display asset {reference!r} was not found", path=owners[item_id].location, pack=owners[item_id].spec.id, field="display")
            else:
                item["display"] = deepcopy(resolved)
        elif isinstance(reference, dict):
            item["display"] = deepcopy(reference)

# ---------------------------------------------------------------------------
# Preparation, manifest aggregation, cache, and compile


def _load_normalize() -> Callable[[dict[str, Any]], None]:
    from .fields import normalize
    return normalize


def _load_generate() -> Callable[..., None]:
    from .resources import generate
    return generate


def resolve_base(root: Path, base: Path | None) -> Path:
    candidates = [base] if base is not None else [root / "base", root, _bundled_root()]
    for candidate in candidates:
        if candidate is None:
            continue
        path = Path(candidate)
        if (path / "behavior_pack").is_dir() and (path / "resource_pack").is_dir():
            return path
    raise FileNotFoundError("base directory with behavior_pack and resource_pack was not found")


def prepare_project(root: str | os.PathLike[str], *, base: str | os.PathLike[str] | None = None,
                    host_version: str | None = None,
                    normalize_fn: Callable[[dict[str, Any]], None] | None = None) -> Preparation:
    root_path = Path(root)
    bag = DiagnosticBag()
    packs, _disabled, order = discover_packs(root_path, bag)
    try:
        base_path = resolve_base(root_path, Path(base) if base is not None else None)
    except FileNotFoundError as exc:
        bag.error("E_BASE_MISSING", str(exc), path="base")
        base_path = root_path
    try:
        effective_host = default_host_version(root_path, base_path, host_version)
        host_error = None
    except ValueError as exc:
        effective_host, host_error = None, str(exc)
    ordered = order_packs(packs, order, bag, host_version=effective_host, host_version_error=host_error)
    namespaces: dict[str, PackSpec] = {}
    for spec in ordered:
        if spec.namespace in namespaces:
            other = namespaces[spec.namespace]
            bag.error("E_NAMESPACE_COLLISION", f"namespace {spec.namespace!r} is already provided by pack {other.id!r}", path=spec.manifest_location, pack=spec.id)
        else:
            namespaces[spec.namespace] = spec

    raw_defs: list[RawDefinition] = []
    display_defs: list[DisplayDefinition] = []
    patches: list[PatchOperation] = []
    for spec in ordered:
        raw_defs.extend(_discover_raw_definitions(spec, bag))
        display_defs.extend(_discover_displays(spec, bag))
        patches.extend(_discover_patches(spec, bag))
    raw_by_id = _unique_definitions(raw_defs, "item", bag)
    display_by_id = _unique_definitions(display_defs, "display", bag)
    resolved_items = _resolve_catalog(raw_by_id, "item", bag, is_item=True)
    resolved_displays = _resolve_catalog(display_by_id, "display", bag, is_item=False)
    working_items = {key: deepcopy(value) for key, value in resolved_items.items()}
    _attach_displays(working_items, raw_by_id, resolved_displays, bag)
    _apply_patches(working_items, patches, bag)

    normalize = normalize_fn or _load_normalize()
    final_items: list[tuple[PackSpec, str, dict[str, Any]]] = []
    pack_rank = {pack.id: index for index, pack in enumerate(ordered)}
    for item_id in sorted(working_items, key=lambda key: (pack_rank.get(raw_by_id[key].spec.id, 10**9), key)):
        owner = raw_by_id[item_id]
        item = working_items[item_id]
        item["id"] = item_id
        item["pack"] = owner.spec.id
        item["flight"] = flight_for(item_id)
        if item.get("kind") not in KINDS:
            bag.error("E_KIND", "compiled item must have kind frag, smoke, flash, or bottle", path=owner.location, pack=owner.spec.id, field="kind")
        try:
            normalize(item)
            if not isinstance(item, dict):
                raise ValueError("normalize must mutate the supplied item object")
        except (ValueError, TypeError, KeyError) as exc:
            message = str(exc) or type(exc).__name__
            field_name = message.split(":", 1)[0] if re.fullmatch(r"[A-Za-z0-9_.\[\]-]+", message.split(":", 1)[0]) else None
            bag.error("E_NORMALIZE", message, path=owner.location, pack=owner.spec.id, field=field_name)
            continue
        if item.get("id") != item_id or item.get("pack") != owner.spec.id or item.get("flight") != flight_for(item_id):
            bag.error("E_NORMALIZE_IDENTITY", "normalize changed compiler-owned id, pack, or flight", path=owner.location, pack=owner.spec.id)
            continue
        if not isinstance(item.get("display"), dict):
            bag.error("E_DISPLAY", "compiled item requires a resolved display object", path=owner.location, pack=owner.spec.id, field="display")
            continue
        final_items.append((owner.spec, item_id, deepcopy(item)))

    if not ordered:
        bag.error("E_EMPTY", "no enabled packs to compile", path="packs")
    elif not final_items:
        bag.error("E_EMPTY", "no compiled throwable items were produced", path="packs")

    diagnostics = bag.sorted()
    return Preparation(
        root=root_path,
        base=base_path,
        packs=ordered,
        items=[item for _, _, item in final_items],
        warnings=[d.message for d in diagnostics if not d.is_error],
        diagnostics=diagnostics,
        active_namespaces=[pack.namespace for pack in ordered],
    )


_DEFAULT_NAME_IDS = (
    "bedrock_throw:m67_frag", "bedrock_throw:m67_flight",
    "bedrock_throw:m18_smoke", "bedrock_throw:m18_flight",
    "bedrock_throw:m84_flash", "bedrock_throw:m84_flight",
    "bedrock_throw:molotov", "bedrock_throw:molotov_flight",
)


def _canonical_payload_bytes(rel: str, data: bytes) -> bytes:
    """Normalize formatting and locale ordering so unchanged content stays stable."""
    if rel.lower().endswith(".json"):
        try:
            value = parse_json_bytes(data)
        except JsonInputError:
            return data
        return json.dumps(value, ensure_ascii=False, sort_keys=True, separators=(",", ":"), allow_nan=False).encode("utf-8")
    if rel.lower().endswith(".lang"):
        entries: list[tuple[str, str]] = []
        for raw in data.decode("utf-8-sig").splitlines():
            if not raw or raw.lstrip().startswith("#") or "=" not in raw:
                continue
            key, value = raw.split("=", 1)
            key = key.strip()
            value = value.strip()
            if any(key == f"{prefix}.{ident}.name" for prefix in ("item", "entity") for ident in _DEFAULT_NAME_IDS):
                value = "<default-name>"
            entries.append((key, value))
        return "\n".join(f"{k}={v}" for k, v in sorted(entries)).encode("utf-8")
    return data


def _payload_digest_pair(behavior: Path, resource: Path) -> str:
    digest = hashlib.sha256()
    for label, root in (("behavior_pack", behavior), ("resource_pack", resource)):
        if not root.is_dir():
            raise FileNotFoundError(f"missing {label} directory")
        for directory, dirnames, filenames in os.walk(root, followlinks=False):
            dirnames.sort()
            filenames.sort()
            base_path = Path(directory)
            for dirname in dirnames:
                if (base_path / dirname).is_symlink():
                    raise ValueError(f"symlink not allowed in {label}")
            for filename in filenames:
                candidate = base_path / filename
                if candidate.is_symlink() or not candidate.is_file():
                    raise ValueError(f"non-regular file in {label}")
                rel = candidate.relative_to(root).as_posix()
                if rel == "manifest.json":
                    continue
                data = _canonical_payload_bytes(rel, candidate.read_bytes())
                digest.update(label.encode("ascii"))
                digest.update(b"\0")
                digest.update(rel.encode("utf-8"))
                digest.update(b"\0")
                digest.update(str(len(data)).encode("ascii"))
                digest.update(b"\0")
                digest.update(data)
                digest.update(b"\0")
    return digest.hexdigest()


def _read_manifest(path: Path, label: str) -> dict[str, Any]:
    try:
        value = parse_json_bytes(path.read_bytes())
    except (OSError, JsonInputError) as exc:
        raise ValueError(f"{label}/manifest.json is invalid: {exc}") from exc
    if not isinstance(value, dict):
        raise ValueError(f"{label}/manifest.json must contain an object")
    return value


def _changed_content_version(digest: str) -> Version:
    """Encode a changed payload fingerprint in Bedrock-safe 16-bit segments."""
    fingerprint = int(digest[:8], 16)
    hi = (fingerprint >> 16) & 0xFFFF
    lo = fingerprint & 0xFFFF
    return Version([0, 4 + (hi % 65531), lo])


def versionize_manifests(output: Path, base: Path) -> tuple[str, bool]:
    """Synchronize BP/RP manifest versions from stable exported content."""
    output_behavior = output / "behavior_pack"
    output_resource = output / "resource_pack"
    base_behavior = base / "behavior_pack"
    base_resource = base / "resource_pack"
    base_digest = _payload_digest_pair(base_behavior, base_resource)
    output_digest = _payload_digest_pair(output_behavior, output_resource)
    base_version = Version(DEFAULT_CONTENT_VERSION)
    changed = output_digest != base_digest
    if changed:
        version = _changed_content_version(output_digest)
    else:
        version = base_version
    version_list = version.manifest_list()
    manifests = {
        "behavior_pack": _read_manifest(output_behavior / "manifest.json", "behavior_pack"),
        "resource_pack": _read_manifest(output_resource / "manifest.json", "resource_pack"),
    }
    uuids: dict[str, str | None] = {}
    for label, manifest in manifests.items():
        header = manifest.get("header")
        if not isinstance(header, dict) or not isinstance(header.get("uuid"), str):
            raise ValueError(f"{label}/manifest.json requires header.uuid")
        uuids[label] = header["uuid"]
    for label, manifest in manifests.items():
        other_label = "resource_pack" if label == "behavior_pack" else "behavior_pack"
        other_uuid = uuids[other_label]
        header = manifest["header"]
        header["version"] = list(version_list)
        modules = manifest.get("modules")
        if not isinstance(modules, list) or not modules:
            raise ValueError(f"{label}/manifest.json requires modules")
        for module in modules:
            if not isinstance(module, dict):
                raise ValueError(f"{label}/manifest.json modules must be objects")
            module["version"] = list(version_list)
        dependencies = manifest.get("dependencies")
        if dependencies is not None:
            if not isinstance(dependencies, list):
                raise ValueError(f"{label}/manifest.json dependencies must be an array")
            for dependency in dependencies:
                if isinstance(dependency, dict) and dependency.get("uuid") == other_uuid:
                    dependency["version"] = list(version_list)
        atomic_write_bytes(output / label / "manifest.json", _json_bytes(manifest))
    return str(version), changed


def _materialize_roots(packs: Sequence[PackSpec], directory: Path) -> dict[str, Path]:
    roots: dict[str, Path] = {}
    for pack in packs:
        destination = directory / pack.namespace
        destination.mkdir(parents=True, exist_ok=False)
        combined = f"{pack.prefix}/" if pack.prefix else ""
        for full_path in sorted(pack.tree.files):
            if combined and not full_path.startswith(combined):
                continue
            rel = full_path[len(combined):] if combined else full_path
            _check_safe_relative(rel)
            target = destination.joinpath(*rel.split("/"))
            target.parent.mkdir(parents=True, exist_ok=True)
            target.write_bytes(pack.tree.files[full_path])
        roots[pack.namespace] = destination
    return roots


def _cache_key(prep: Preparation, normalize_fn: Callable[..., Any], generate_fn: Callable[..., Any]) -> str:
    digest = hashlib.sha256()
    digest.update(COMPILER_CACHE_TAG.encode("ascii"))
    digest.update(DEFAULT_CONTENT_VERSION.encode("ascii"))
    digest.update(b"\0")
    config_path = prep.root / "config" / "packs.json"
    if config_path.is_file():
        digest.update(config_path.read_bytes())
    digest.update(b"\0")
    for pack in prep.packs:
        digest.update(pack.id.encode("utf-8"))
        digest.update(b"\0")
        for rel, data in sorted(pack.tree.files.items()):
            digest.update(rel.encode("utf-8"))
            digest.update(b"\0")
            digest.update(str(len(data)).encode("ascii"))
            digest.update(b"\0")
            digest.update(data)
            digest.update(b"\0")
    for path in (prep.base / "behavior_pack", prep.base / "resource_pack"):
        digest.update(_tree_file_digest(path).encode("ascii"))
    for module in (normalize_fn, generate_fn):
        source = getattr(module, "__code__", None)
        module_file = getattr(module, "__module__", "")
        digest.update(str(module_file).encode("utf-8"))
        if source is not None:
            digest.update(source.co_code)
    return digest.hexdigest()


def _validate_output_tree(output: Path) -> None:
    expected = {"registry.json", "behavior_pack", "resource_pack"}
    actual = {entry.name for entry in output.iterdir()}
    if actual != expected:
        missing = sorted(expected - actual)
        extra = sorted(actual - expected)
        detail = []
        if missing:
            detail.append("missing " + ", ".join(missing))
        if extra:
            detail.append("unexpected " + ", ".join(extra))
        raise ValueError("invalid compiler output: " + "; ".join(detail))
    if not (output / "registry.json").is_file() or (output / "registry.json").is_symlink():
        raise ValueError("registry.json must be a regular file")
    for directory in ("behavior_pack", "resource_pack"):
        value = output / directory
        if not value.is_dir() or value.is_symlink():
            raise ValueError(f"{directory} must be a regular directory")


def compile_project(root: str | os.PathLike[str], output: str | os.PathLike[str], *,
                     base: str | os.PathLike[str] | None = None,
                     host_version: str | None = None,
                     cache_dir: str | os.PathLike[str] | None = None,
                     normalize_fn: Callable[[dict[str, Any]], None] | None = None,
                     generate_fn: Callable[..., None] | None = None) -> CompilationResult:
    prep = prepare_project(root, base=base, host_version=host_version, normalize_fn=normalize_fn)
    output_path = Path(output)
    if any(d.is_error for d in prep.diagnostics):
        return CompilationResult(False, prep.root, output_path, None, prep.diagnostics, prep.packs, prep.items)
    normalize = normalize_fn or _load_normalize()
    generate = generate_fn or _load_generate()
    cache_key = _cache_key(prep, normalize, generate)
    cache_root = Path(cache_dir) if cache_dir is not None else None
    cached = cache_root / "v1" / cache_key if cache_root is not None else None
    cache_hit = bool(cached is not None and cached.is_dir())
    output_path.parent.mkdir(parents=True, exist_ok=True)
    staging = Path(tempfile.mkdtemp(prefix=f".{output_path.name}.staging-", dir=output_path.parent))
    roots_dir = Path(tempfile.mkdtemp(prefix=f".{output_path.name}.roots-", dir=output_path.parent))
    diagnostics = list(prep.diagnostics)
    registry: dict[str, Any] | None = None
    items = [deepcopy(item) for item in prep.items]
    try:
        if cache_hit and cached is not None:
            shutil.rmtree(staging)
            _copy_tree(cached, staging)
            try:
                _validate_output_tree(staging)
                loaded = parse_json_bytes((staging / "registry.json").read_bytes())
                if not isinstance(loaded, dict):
                    raise ValueError("cache registry is not an object")
                registry = loaded
                cached_items = registry.get("items")
                if isinstance(cached_items, list):
                    items = cached_items
            except Exception as exc:
                cache_hit = False
                diagnostics.append(Diagnostic("warning", "W_CACHE_INVALID", f"ignored invalid cache entry: {exc}", path="cache"))
                _remove_tree(staging)
                staging.mkdir()
        if not cache_hit:
            try:
                roots = _materialize_roots(prep.packs, roots_dir)
                result = generate(prep.base, roots, items, staging)
                if result is not None:
                    raise ValueError("generate() must return None and write into output")
                version, _changed = versionize_manifests(staging, prep.base)
                registry = {
                    "format_version": FORMAT_VERSION,
                    "packs": [pack.registry_info for pack in prep.packs],
                    "items": items,
                    "warnings": [d.message for d in diagnostics if not d.is_error],
                }
                # Ensure generated values are serializable before publishing anything.
                registry_bytes = _json_bytes(registry)
                atomic_write_bytes(staging / "registry.json", registry_bytes)
                _validate_output_tree(staging)
                registry = parse_json_bytes(registry_bytes)
            except (ValueError, TypeError, OSError, KeyError) as exc:
                diagnostics.append(Diagnostic("error", "E_GENERATE", str(exc), path="output"))
            except Exception as exc:
                diagnostics.append(Diagnostic("error", "E_GENERATE", f"{type(exc).__name__}: {exc}", path="output"))
        diagnostics = DiagnosticBag(diagnostics).sorted()
        if any(d.is_error for d in diagnostics) or registry is None:
            return CompilationResult(False, prep.root, output_path, None, diagnostics, prep.packs, prep.items, cache_key, False)
        publish_staging(staging, output_path, cache_dir=cache_root, cache_key=cache_key)
        return CompilationResult(True, prep.root, output_path, registry, diagnostics, prep.packs, items, cache_key, cache_hit)
    except Exception as exc:
        diagnostics.append(Diagnostic("error", "E_PUBLISH", f"{type(exc).__name__}: {exc}", path="output"))
        diagnostics = DiagnosticBag(diagnostics).sorted()
        return CompilationResult(False, prep.root, output_path, None, diagnostics, prep.packs, prep.items, cache_key, cache_hit)
    finally:
        if staging.exists():
            shutil.rmtree(staging, ignore_errors=True)
        if roots_dir.exists():
            shutil.rmtree(roots_dir, ignore_errors=True)


def validate_project(root: str | os.PathLike[str], *, base: str | os.PathLike[str] | None = None,
                     host_version: str | None = None,
                     normalize_fn: Callable[[dict[str, Any]], None] | None = None,
                     generate_fn: Callable[..., None] | None = None) -> CompilationResult:
    prep = prepare_project(root, base=base, host_version=host_version, normalize_fn=normalize_fn)
    diagnostics = list(prep.diagnostics)
    if not any(d.is_error for d in diagnostics):
        generate = generate_fn or _load_generate()
        items = [deepcopy(item) for item in prep.items]
        temp_root = Path(tempfile.mkdtemp(prefix="btpack-validate-"))
        roots_dir = temp_root / "roots"
        output_dir = temp_root / "output"
        roots_dir.mkdir()
        output_dir.mkdir()
        try:
            roots = _materialize_roots(prep.packs, roots_dir)
            result = generate(prep.base, roots, items, output_dir)
            if result is not None:
                raise ValueError("generate() must return None")
            _validate_output_tree(output_dir)
        except Exception as exc:
            diagnostics.append(Diagnostic("error", "E_RESOURCE_VALIDATE", str(exc) or type(exc).__name__, path="resources"))
        finally:
            shutil.rmtree(temp_root, ignore_errors=True)
    diagnostics = DiagnosticBag(diagnostics).sorted()
    ok = not any(d.is_error for d in diagnostics)
    registry = None
    if ok:
        registry = {
            "format_version": FORMAT_VERSION,
            "packs": [pack.registry_info for pack in prep.packs],
            "items": items,
            "warnings": [d.message for d in diagnostics if not d.is_error],
        }
    return CompilationResult(ok, prep.root, None, registry, diagnostics, prep.packs, items if ok else prep.items)


@dataclass
class PackZipResult:
    success: bool
    pack: Path
    output: Path
    diagnostics: list[Diagnostic]
    manifest: dict[str, Any] | None = None


def build_pack_zip(pack: str | os.PathLike[str], output: str | os.PathLike[str],
                   *, host_version: str | None = None) -> PackZipResult:
    """Validate one pack directory and atomically publish a deterministic ZIP."""
    pack_path = Path(pack)
    output_path = Path(output)
    bag = DiagnosticBag()
    if output_path.suffix.lower() != ".zip":
        bag.error("E_PACK_OUTPUT", "single-pack output must use the .zip extension", path=str(output_path))
    try:
        source_resolved = pack_path.resolve()
        output_resolved = output_path.resolve(strict=False)
        if output_resolved == source_resolved or source_resolved in output_resolved.parents:
            bag.error("E_PACK_OUTPUT", "output ZIP must be outside the pack source directory", path=str(output_path))
    except OSError:
        pass
    try:
        tree = scan_folder(pack_path)
    except ScanError as exc:
        bag.error(exc.code, str(exc), path=exc.path or str(pack_path))
        return PackZipResult(False, pack_path, output_path, bag.sorted())
    manifest = _manifest_prefix(tree, bag, "pack")
    spec: PackSpec | None = None
    raw_manifest: dict[str, Any] | None = None
    if manifest is not None:
        prefix, rel_manifest = manifest
        rel_full = f"{prefix}/{rel_manifest}" if prefix else rel_manifest
        data = _load_json_file(tree, rel_full, rel_full, bag)
        if isinstance(data, dict):
            raw_manifest = data
        spec = _validate_pack_manifest(
            data, tree=tree, source_name=pack_path.name, prefix=prefix,
            manifest_rel=rel_manifest, bag=bag,
        )
        if spec is not None:
            # Validate every JSON document before packaging so corrupt resource files never ship.
            for path, payload in sorted(tree.files.items()):
                if path.lower().endswith(".json"):
                    try:
                        parse_json_bytes(payload)
                    except JsonInputError as exc:
                        bag.error("E_JSON", f"{path}: {exc}", path=path, line=exc.line, column=exc.column, pack=spec.id)
            if any(key in spec.requires for key in ("bedrock_throw",)):
                version = Version(host_version or DEFAULT_CONTENT_VERSION)
                for key, expression in spec.requires.items():
                    if key == "bedrock_throw" and not VersionRange.parse(expression).contains(version):
                        bag.error("E_RUNTIME_VERSION", f"requires bedrock_throw {expression}, host is {version}", path=rel_manifest, pack=spec.id, field=f"requires.{key}")
    diagnostics = bag.sorted()
    if any(d.is_error for d in diagnostics):
        return PackZipResult(False, pack_path, output_path, diagnostics, raw_manifest)
    assert spec is not None
    try:
        output_path.parent.mkdir(parents=True, exist_ok=True)
        temp = output_path.parent / f".{output_path.name}.{uuid.uuid4().hex}.tmp"
        try:
            with zipfile.ZipFile(temp, "w", compression=zipfile.ZIP_DEFLATED, compresslevel=9) as zf:
                for rel, payload in sorted(tree.files.items()):
                    info = zipfile.ZipInfo(rel, date_time=(1980, 1, 1, 0, 0, 0))
                    info.compress_type = zipfile.ZIP_DEFLATED
                    info.create_system = 3
                    info.external_attr = (stat.S_IFREG | 0o644) << 16
                    zf.writestr(info, payload, compress_type=zipfile.ZIP_DEFLATED, compresslevel=9)
            verified = scan_zip(temp)
            if dict(verified.files) != dict(tree.files):
                raise ValueError("published ZIP failed byte-for-byte verification")
            os.replace(temp, output_path)
            _fsync_directory(output_path.parent)
        finally:
            if temp.exists():
                temp.unlink()
    except Exception as exc:
        diagnostics = list(diagnostics) + [Diagnostic("error", "E_PACK_OUTPUT", str(exc), path=str(output_path))]
        return PackZipResult(False, pack_path, output_path, DiagnosticBag(diagnostics).sorted(), raw_manifest)
    return PackZipResult(True, pack_path, output_path, diagnostics, raw_manifest)
