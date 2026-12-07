"""Shipped mesh-representation cache index (`MattekarMeshRepCacheIndexV1`, issue #1182).

The runtime generates each static mesh's distance field and Lumen cards on first visit and
keeps them in a persist-once local cache (ADR 0041 s4). The `AcBridgeEditor.AcMeshRepPrecompute`
commandlet authors the same files ahead of time into the SHIPPED tier, a read-only directory the
runtime reads below its local cache: `<Content>/Mattekar/Rendition/MeshRepCache/<hash>.mkrep`.

The shipped tier is a Base release artifact (ADR 0004 "Base technical-data tiers": a quantized
signed-distance grid plus card bounding boxes is Mattekar technical data, not a Turbine asset).
It is bound to the Base identity by ONE loose sidecar, `rendition_meshrep_cache.json` in the Base
directory, which enumerates every file with its byte length and SHA-256. Listing the ~17k files
directly in the Base manifest is not an option: the runtime bootstrap caps Base loose rows at 256
and hashes every row at boot. The index is that one row; its digest changes when any cache file
changes, so a content change or a `GMeshRepBuilderVersion` bump replaces the tier as a unit.

Validation split: the installer (`production_pack_v1.validate_installed_base_release`, the
cookless release gate) hashes every listed file once at install time and rejects unlisted files;
the runtime bootstrap validates the sidecar through the Base manifest; each `.mkrep` carries its
own payload checksum, so a damaged shipped file is a per-file miss at read time.

Version marker: a passing COMPLETE props run leaves `meshrep_tier_version.txt` beside the files,
recording the builder version folded into every hash, the file format version, and the tier
name; a smoke run or a size projection writes no marker (and removes an old one), and the
commandlet refuses to aim such a run at the shipped directory. The staging step refuses a
directory without a marker or whose marker disagrees with the source constants, so a tier
authored before a builder bump, or an incomplete one, never ships.
"""

from __future__ import annotations

import os
import re
import shutil
import stat
from dataclasses import dataclass
from pathlib import Path

from tools.rendition import artifact_v1 as artifact
from tools.rendition import strict_json
from tools.rendition import tier_files_v1 as tier_files


SCHEMA = "mattekar.meshrep-cache-index.v1"
# Base loose sidecar name; lives in <Content>/Mattekar/Rendition/Base beside the manifest.
SIDECAR_NAME = "rendition_meshrep_cache.json"
# The cache directory, a sibling of the Base sidecar directory under Mattekar/Rendition.
DIRECTORY_NAME = "MeshRepCache"
# Written by AcMeshRepPrecompute::Run (AcMeshRepPrecompute.cpp, GetShippedTierVersionFileName).
VERSION_MARKER_NAME = "meshrep_tier_version.txt"
# The index lists tens of thousands of slots: bounded well above the ~2.5 MB a props tier needs
# and far below anything a release would legitimately carry.
MAX_INDEX_BYTES = 64 * 1024 * 1024
MAX_ENTRIES = artifact.MAX_ARTIFACTS

# Cache files are named by the runtime's 64-bit geometry hash (MkRepresentationDiskCache.cpp
# CacheFileName: "%016llx.mkrep").
_ENTRY_NAME = re.compile(r"[0-9a-f]{16}\.mkrep\Z")
# The temporary name mirror() copies through: an interrupted copy leaves one behind, and the
# next mirror sweeps exactly these before it enumerates (anything else is still foreign).
_TEMPORARY_NAME = re.compile(
    r"\.(?:[0-9a-f]{16}\.mkrep|meshrep_tier_version\.txt)\.[0-9a-f]{32}\.tmp\Z")
_MARKER_LINE = re.compile(r"(builder|file)=(0|[1-9][0-9]{0,9})\Z")
# The third marker line: only a complete props run (AcMeshRepPrecompute::IsShippableTier)
# writes a marker at all, and it names the tier so a marker from another kind of run can
# never be mistaken for one.
_MARKER_TIER_LINE = "tier=props"
_FIELDS = {"schema", "builder_version", "file_version", "directory", "entries"}
_SLOT_FIELDS = {"name", "bytes", "sha256"}

# Source of truth for the versions the marker must match (see source_versions).
_DISK_CACHE_SOURCE = Path("ue") / "Plugins" / "AcBridge" / "Source" / \
    "MattekarMeshRepresentation" / "Private" / "MkRepresentationDiskCache.cpp"
_BUILDER_CONSTANT = re.compile(r"constexpr uint32 GMeshRepBuilderVersion = ([0-9]+);")
_FILE_CONSTANT = re.compile(r"constexpr uint32 GMeshRepFileVersion = ([0-9]+);")


class MeshRepCacheError(ValueError):
    """The shipped meshrep cache directory or its index is malformed or does not bind."""


def _error(message):
    raise MeshRepCacheError(message)


@dataclass(frozen=True)
class VersionMarker:
    builder_version: int
    file_version: int

    def to_text(self) -> str:
        return f"builder={self.builder_version}\nfile={self.file_version}\n{_MARKER_TIER_LINE}\n"


def parse_version_marker(data: bytes) -> VersionMarker:
    """Parse the three-line ASCII marker a complete props precompute run writes."""
    try:
        text = bytes(data).decode("ascii")
    except UnicodeDecodeError as exc:
        _error(f"version marker is not ASCII: {exc}")
    lines = text.split("\n")
    if len(lines) != 4 or lines[3] != "":
        _error("version marker must be exactly three LF-terminated lines")
    if lines[2] != _MARKER_TIER_LINE:
        _error(f"version marker does not name the shippable tier ({_MARKER_TIER_LINE})")
    values = {}
    for line in lines[:2]:
        match = _MARKER_LINE.fullmatch(line)
        if match is None:
            _error(f"version marker line is malformed: {line!r}")
        values[match.group(1)] = int(match.group(2))
    if set(values) != {"builder", "file"}:
        _error("version marker must carry one builder= and one file= line")
    return VersionMarker(values["builder"], values["file"])


def read_version_marker(directory: Path) -> VersionMarker:
    path = Path(directory) / VERSION_MARKER_NAME
    _require_ordinary_file(path, Path(directory), "version marker")
    return parse_version_marker(path.read_bytes())


def source_versions(repo: Path) -> VersionMarker:
    """The builder and file versions the checked-out runtime compiles in."""
    source = Path(repo) / _DISK_CACHE_SOURCE
    try:
        text = source.read_text(encoding="ascii")
    except OSError as exc:
        _error(f"runtime disk-cache source is unavailable: {source}: {exc}")
    builder = _BUILDER_CONSTANT.search(text)
    file_version = _FILE_CONSTANT.search(text)
    if builder is None or file_version is None:
        _error(f"cannot find the meshrep version constants in {source}")
    return VersionMarker(int(builder.group(1)), int(file_version.group(1)))


def _require_ordinary_file(path: Path, trust_root: Path, label: str) -> None:
    try:
        metadata = path.lstat()
        resolved = path.resolve(strict=True)
        root = Path(trust_root).resolve(strict=True)
    except (OSError, RuntimeError) as exc:
        _error(f"{label} is unavailable: {path}: {exc}")
    reparse = getattr(stat, "FILE_ATTRIBUTE_REPARSE_POINT", 0x400)
    if (stat.S_ISLNK(metadata.st_mode) or not stat.S_ISREG(metadata.st_mode) or
            getattr(metadata, "st_file_attributes", 0) & reparse or
            not resolved.is_relative_to(root)):
        _error(f"{label} is not an ordinary contained file: {path}")


def _require_ordinary_directory(path: Path, trust_root: Path, label: str) -> None:
    try:
        metadata = path.lstat()
        resolved = path.resolve(strict=True)
        root = Path(trust_root).resolve(strict=True)
    except (OSError, RuntimeError) as exc:
        _error(f"{label} is unavailable: {path}: {exc}")
    reparse = getattr(stat, "FILE_ATTRIBUTE_REPARSE_POINT", 0x400)
    if (stat.S_ISLNK(metadata.st_mode) or not stat.S_ISDIR(metadata.st_mode) or
            getattr(metadata, "st_file_attributes", 0) & reparse or
            not resolved.is_relative_to(root)):
        _error(f"{label} is not an ordinary contained directory: {path}")


def is_cache_entry_name(name: str) -> bool:
    return _ENTRY_NAME.fullmatch(name) is not None or name == VERSION_MARKER_NAME


def list_cache_files(directory: Path) -> list[str]:
    """Names of the files in a cache directory; anything but cache files is an error."""
    directory = Path(directory)
    _require_ordinary_directory(directory, directory.parent, "meshrep cache directory")
    names = []
    with os.scandir(directory) as entries:
        for entry in entries:
            if not is_cache_entry_name(entry.name):
                _error(f"meshrep cache directory holds a foreign entry: {entry.name}")
            if not tier_files.is_ordinary_file(entry):
                _error(f"meshrep cache file is not an ordinary contained file: {directory / entry.name}")
            names.append(entry.name)
    names.sort(key=lambda name: name.encode("ascii"))
    return names


def _slot_to_json(entry: artifact.ArtifactEntry):
    return {"name": entry.relative_name, "bytes": entry.bytes, "sha256": entry.sha256.hex()}


def _slot_from_json(value, label):
    strict_json.require_members(value, _SLOT_FIELDS, label)
    name = value["name"]
    if not isinstance(name, str) or not is_cache_entry_name(name):
        _error(f"{label} name is not a meshrep cache file name")
    size = strict_json.uint(value["bytes"], f"{label} bytes", strict_json.U64_MAX)
    digest = strict_json.hex32(value["sha256"], f"{label} sha256")
    return artifact.ArtifactEntry(name, size, digest)


@dataclass(frozen=True)
class CacheIndex:
    value: dict[str, object]
    entries: tuple[artifact.ArtifactEntry, ...]

    @property
    def builder_version(self) -> int:
        return self.value["builder_version"]

    @property
    def file_version(self) -> int:
        return self.value["file_version"]

    @staticmethod
    def create(*, versions: VersionMarker, entries) -> "CacheIndex":
        entries = tuple(sorted(entries, key=lambda entry: entry.relative_name.encode("ascii")))
        _validate_entries(entries)
        value = {
            "schema": SCHEMA,
            "builder_version": strict_json.uint(versions.builder_version, "builder version"),
            "file_version": strict_json.uint(versions.file_version, "file version"),
            "directory": DIRECTORY_NAME,
            "entries": [_slot_to_json(entry) for entry in entries],
        }
        return CacheIndex(value, entries)

    def canonical_json(self) -> bytes:
        return strict_json.canonical_bytes(
            self.value, max_bytes=MAX_INDEX_BYTES, label="meshrep cache index")

    def publish(self, path: Path) -> None:
        strict_json.publish(
            path, self.value, max_bytes=MAX_INDEX_BYTES, label="meshrep cache index")


def _validate_entries(entries) -> None:
    if len(entries) > MAX_ENTRIES:
        _error("meshrep cache index exceeds the artifact count bound")
    names = [entry.relative_name for entry in entries]
    if names != sorted(set(names), key=lambda name: name.encode("ascii")):
        _error("meshrep cache index entries are duplicate or unsorted")
    if VERSION_MARKER_NAME not in names:
        _error("meshrep cache index must list the version marker")
    for entry in entries:
        if not is_cache_entry_name(entry.relative_name):
            _error(f"meshrep cache index lists a foreign name: {entry.relative_name}")
        entry.validate()


def build_index(directory: Path) -> CacheIndex:
    """Enumerate and hash a precompute output directory into its index."""
    directory = Path(directory)
    names = list_cache_files(directory)
    if VERSION_MARKER_NAME not in names:
        _error(f"meshrep cache directory has no {VERSION_MARKER_NAME}: re-run the precompute")
    versions = read_version_marker(directory)
    paths = [directory / name for name in names]
    entries = tuple(
        artifact.ArtifactEntry(name, path.stat().st_size, digest)
        for name, path, digest in zip(names, paths, tier_files.sha256_files(paths)))
    return CacheIndex.create(versions=versions, entries=entries)


def parse(data: bytes) -> CacheIndex:
    try:
        value = strict_json.loads(data, max_bytes=MAX_INDEX_BYTES)
        strict_json.require_members(value, _FIELDS, "meshrep cache index")
        if value["schema"] != SCHEMA:
            _error("meshrep cache index schema is unsupported")
        builder = strict_json.uint(value["builder_version"], "builder version")
        file_version = strict_json.uint(value["file_version"], "file version")
        if value["directory"] != DIRECTORY_NAME:
            _error("meshrep cache index names an unexpected directory")
        if not isinstance(value["entries"], list):
            _error("meshrep cache index entries is not an array")
        entries = tuple(_slot_from_json(row, "meshrep cache index entry")
                        for row in value["entries"])
    except strict_json.StrictJsonError as exc:
        raise MeshRepCacheError(str(exc)) from exc
    _validate_entries(entries)
    del builder, file_version
    return CacheIndex(value, entries)


def validate_directory(directory: Path, index: CacheIndex) -> None:
    """Prove the directory holds exactly the indexed files, byte for byte."""
    directory = Path(directory)
    names = list_cache_files(directory)
    indexed = [entry.relative_name for entry in index.entries]
    if names != indexed:
        extra = sorted(set(names) - set(indexed))
        missing = sorted(set(indexed) - set(names))
        _error("meshrep cache directory does not match its index"
               f" (unlisted: {extra[:5]}, missing: {missing[:5]})")
    marker = read_version_marker(directory)
    if (marker.builder_version, marker.file_version) != (
            index.builder_version, index.file_version):
        _error("meshrep cache version marker disagrees with its index")
    paths = [directory / entry.relative_name for entry in index.entries]
    for entry, path in zip(index.entries, paths):
        if path.stat().st_size != entry.bytes:
            _error(f"meshrep cache file byte length mismatch: {entry.relative_name}")
    for entry, digest in zip(index.entries, tier_files.sha256_files(paths)):
        if digest != entry.sha256:
            _error(f"meshrep cache file digest mismatch: {entry.relative_name}")


@dataclass(frozen=True)
class MirrorResult:
    copied: int
    kept: int
    removed: int


def mirror(source: Path, destination: Path) -> MirrorResult:
    """Make `destination` hold exactly the cache files of `source`.

    Files whose bytes already match (same size and SHA-256) are kept; every other listed file
    is copied through a temporary name and atomically replaced; cache files not in the source
    are removed. An absent source removes the destination directory (a stage or install carries
    no shipped tier). Foreign entries on either side fail the mirror rather than being touched.
    """
    source = Path(source)
    destination = Path(destination)
    if not os.path.lexists(source):
        removed = 0
        if os.path.lexists(destination):
            _sweep_temporaries(destination)
            removed = len(list_cache_files(destination))
            shutil.rmtree(destination)
        return MirrorResult(0, 0, removed)
    wanted = list_cache_files(source)
    if os.path.lexists(destination):
        _sweep_temporaries(destination)
        present = list_cache_files(destination)
    else:
        destination.parent.mkdir(parents=True, exist_ok=True)
        destination.mkdir()
        present = []
    removed = 0
    wanted_names = set(wanted)
    for name in present:
        if name not in wanted_names:
            (destination / name).unlink()
            removed += 1
    present_names = set(present)

    def place(name: str) -> bool:
        source_path = source / name
        target = destination / name
        if (name in present_names and target.stat().st_size == source_path.stat().st_size
                and tier_files.sha256(target) == tier_files.sha256(source_path)):
            return False
        tier_files.copy_replacing(source_path, target)
        return True

    placed = tier_files.thread_map(place, wanted)
    copied = sum(placed)
    return MirrorResult(copied, len(placed) - copied, removed)


def _sweep_temporaries(directory: Path) -> None:
    """Remove the temporaries an interrupted mirror left behind (owned names only)."""
    _require_ordinary_directory(directory, directory.parent, "meshrep cache directory")
    with os.scandir(directory) as entries:
        leftovers = [entry.name for entry in entries if _TEMPORARY_NAME.fullmatch(entry.name)]
    for name in leftovers:
        path = directory / name
        if not path.is_symlink() and path.is_file():
            path.unlink()


def project_cache_directory(repo: Path) -> Path:
    """Where the commandlet writes and the editor reads the shipped tier."""
    return Path(repo) / "ue" / "Content" / "Mattekar" / "Rendition" / DIRECTORY_NAME


def installed_cache_directory(content_root: Path) -> Path:
    return Path(content_root) / "Mattekar" / "Rendition" / DIRECTORY_NAME


# Sibling names publish_base_identity uses to swap a staged cache into place transactionally:
# the staging directory a mirror fills, and the retained previous tier during the swap.
STAGING_DIRECTORY_NAME = f".{DIRECTORY_NAME}.staging"
PREVIOUS_DIRECTORY_NAME = f".{DIRECTORY_NAME}.previous"


def staging_directory(content_root: Path) -> Path:
    return Path(content_root) / "Mattekar" / "Rendition" / STAGING_DIRECTORY_NAME


def stage(repo: Path, content_root: Path) -> MirrorResult:
    """Mirror the project's precompute output into the Content root's staging sibling.

    The live directory is never written here: publish_base_identity swaps the staging sibling
    into place in the same transaction that binds it, so an interrupted stage or publish leaves
    the installed cache and its Base sidecar consistent. Refuses a tier whose version marker
    disagrees with the compiled-in constants: such a tier would bind and install cleanly and
    then miss on every lookup.
    """
    source = project_cache_directory(repo)
    if os.path.lexists(source):
        marker = read_version_marker(source)
        expected = source_versions(repo)
        if marker != expected:
            _error(
                f"meshrep cache at {source} was authored for builder v{marker.builder_version} "
                f"file v{marker.file_version}; the source compiles builder v"
                f"{expected.builder_version} file v{expected.file_version}. Re-run "
                "AcBridgeEditor.AcMeshRepPrecompute before staging.")
    return mirror(source, staging_directory(content_root))
