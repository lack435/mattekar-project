"""Shipped Base biome tiers: the shared implementation behind `biome_coverage_tier_v1`
(ACBC compact coverage) and `biome_family_dressing_tier_v1` (ACBK family dressing), issue #1295.

A tier is a directory of regional chunk files, one canonical square region each, beside the
Base sidecars under `<Content>/Mattekar/Rendition/<Directory>/<prefix>_<origin>_<side>.<ext>`,
plus a version marker a complete bake writes last. It is bound to the Base identity by ONE loose
sidecar that enumerates every file with its byte length and SHA-256 (the shape of the shipped
meshrep cache, `meshrep_cache_v1.py`). The installer and the cookless release gate hash every
listed file and reject unlisted files; the runtime bootstrap validates the sidecar through the
Base manifest; each chunk carries its own header, directory and per-block digests, so a damaged
chunk is a per-chunk miss at open time. A tier binds, stages or installs only when its chunks
tile the 255x255 exterior world exactly: the runtime treats an uncovered block as having no
world dressing, so a gap would silently ship as bare ground.

Each concrete tier module builds one `BiomeTier` from a `TierSpec` and re-exports its surface
as module-level names, so `production_pack_v1.BASE_TIERS` and the install, bundle and refresh
call sites see the duck-typed module surface they always did.
"""

from __future__ import annotations

import os
import re
import shutil
import stat
import uuid
from dataclasses import dataclass
from pathlib import Path
from typing import Callable

from tools.rendition import artifact_v1 as artifact
from tools.rendition import strict_json
from tools.rendition import tier_files_v1 as tier_files


# 225 chunks plus the marker for the whole world; bounded far above that.
MAX_INDEX_BYTES = 8 * 1024 * 1024
MAX_ENTRIES = artifact.MAX_ARTIFACTS
# The chunk side the world tiers are cut at: 255 = 15 x 17, so chunks tile the world exactly.
WORLD_CHUNK_SIDE = 17
_MARKER_LINE = re.compile(r"(format|recipe|chunk|fields|towns)=(0|[1-9][0-9]{0,9})\Z")
_FIELDS = {"schema", "format_version", "recipe_revision", "chunk_side", "directory", "entries"}
# Present only in the index of a tier baked against ground-cover regions (ADR 0049), or
# against the world town index (issue #2620).
_OPTIONAL_FIELDS = {"fields_tag", "towns_tag"}
_OPTIONAL_TAGS = ("fields", "towns")
_SLOT_FIELDS = {"name", "bytes", "sha256"}


@dataclass(frozen=True)
class VersionMarker:
    """What a complete bake wrote: producer format, recipe (an integer revision or a 32-bit tag
    of the recipe hash), the chunk side the world was cut at, a nonzero 32-bit tag of the
    ADR 0049 ground-cover bake fields it read, and one of the world town index it read
    (town_index_v1, issue #2620); a tag is 0, with no marker line, when the bake read none."""

    format_version: int
    recipe_revision: int
    chunk_side: int
    fields_tag: int = 0
    towns_tag: int = 0

    def describe(self) -> str:
        fields = f" fields {self.fields_tag}" if self.fields_tag else " no ground-cover fields"
        towns = f" towns {self.towns_tag}" if self.towns_tag else ""
        return (f"format v{self.format_version} recipe {self.recipe_revision} "
                f"chunk {self.chunk_side}{fields}{towns}")


@dataclass(frozen=True)
class TierSpec:
    label: str
    schema: str
    sidecar_name: str
    directory_name: str
    version_marker_name: str
    marker_tier_line: str
    chunk_prefix: str
    chunk_extension: str
    error_class: type
    source_versions: Callable[[], VersionMarker]
    # The side the tier is cut at; 255 makes the whole world one chunk.
    chunk_side: int = WORLD_CHUNK_SIDE


@dataclass(frozen=True)
class MirrorResult:
    copied: int
    kept: int
    removed: int


@dataclass(frozen=True)
class TierIndex:
    spec: TierSpec
    value: dict[str, object]
    entries: tuple[artifact.ArtifactEntry, ...]

    @property
    def versions(self) -> VersionMarker:
        return VersionMarker(
            self.value["format_version"], self.value["recipe_revision"], self.value["chunk_side"],
            self.value.get("fields_tag", 0), self.value.get("towns_tag", 0))

    def canonical_json(self) -> bytes:
        return strict_json.canonical_bytes(
            self.value, max_bytes=MAX_INDEX_BYTES, label=f"{self.spec.label} index")

    def publish(self, path: Path) -> None:
        strict_json.publish(
            path, self.value, max_bytes=MAX_INDEX_BYTES, label=f"{self.spec.label} index")


def world_chunk_origins(side: int = WORLD_CHUNK_SIDE) -> tuple[int, ...]:
    """Origins of the chunks that tile the 255x255 exterior world at `side`; exact tiling only."""
    if side <= 0 or 255 % side != 0:
        raise ValueError(f"chunk side {side} does not tile the 255-block world exactly")
    return tuple((x << 8) | y for x in range(0, 255, side) for y in range(0, 255, side))


class BiomeTier:
    """One shipped tier's naming, marker, index, validation, mirroring and staging."""

    def __init__(self, spec: TierSpec):
        self.spec = spec
        self._entry_name = re.compile(
            rf"{re.escape(spec.chunk_prefix)}_([0-9a-f]{{4}})_([1-9][0-9]{{0,2}})"
            rf"\.{re.escape(spec.chunk_extension)}\Z")
        self._temporary_name = re.compile(
            rf"\.(?:{re.escape(spec.chunk_prefix)}_[0-9a-f]{{4}}_[0-9]{{1,3}}"
            rf"\.{re.escape(spec.chunk_extension)}|{re.escape(spec.version_marker_name)})"
            r"\.[0-9a-f]{32}\.tmp\Z")
        self.staging_directory_name = f".{spec.directory_name}.staging"
        self.previous_directory_name = f".{spec.directory_name}.previous"

    def _error(self, message):
        raise self.spec.error_class(message)

    # -- version marker ----------------------------------------------------------------------

    def marker_text(self, marker: VersionMarker) -> str:
        fields = f"fields={marker.fields_tag}\n" if marker.fields_tag else ""
        towns = f"towns={marker.towns_tag}\n" if marker.towns_tag else ""
        return (f"format={marker.format_version}\nrecipe={marker.recipe_revision}\n"
                f"chunk={marker.chunk_side}\n{fields}{towns}{self.spec.marker_tier_line}\n")

    def parse_version_marker(self, data: bytes) -> VersionMarker:
        """Parse the four-line ASCII marker a complete tier bake writes; a bake against
        ground-cover regions adds `fields=`, and one against the town index `towns=`, in that
        order before the tier line."""
        try:
            text = bytes(data).decode("ascii")
        except UnicodeDecodeError as exc:
            self._error(f"version marker is not ASCII: {exc}")
        lines = text.split("\n")
        if len(lines) not in (5, 6, 7) or lines[-1] != "":
            self._error("version marker must be four to six LF-terminated lines")
        if lines[-2] != self.spec.marker_tier_line:
            self._error(
                f"version marker does not name the shippable tier ({self.spec.marker_tier_line})")
        values = {}
        names = []
        for line in lines[:-2]:
            match = _MARKER_LINE.fullmatch(line)
            if match is None:
                self._error(f"version marker line is malformed: {line!r}")
            names.append(match.group(1))
            values[match.group(1)] = int(match.group(2))
        tags = names[3:]
        if names[:3] != ["format", "recipe", "chunk"] or tags not in (
                [], ["fields"], ["towns"], ["fields", "towns"]):
            self._error("version marker must carry format=, recipe= and chunk= lines, in that "
                        "order, then at most one fields= and one towns= line, in that order")
        if not 1 <= values["chunk"] <= 255:
            self._error("version marker chunk side is outside [1, 255]")
        for tag in tags:
            if not 1 <= values[tag] <= 0xFFFF_FFFF:
                self._error(f"version marker {tag} tag must be a nonzero 32-bit value")
        return VersionMarker(values["format"], values["recipe"], values["chunk"],
                             values.get("fields", 0), values.get("towns", 0))

    def read_version_marker(self, directory: Path) -> VersionMarker:
        path = Path(directory) / self.spec.version_marker_name
        self._require_ordinary_file(path, Path(directory), "version marker")
        return self.parse_version_marker(path.read_bytes())

    def source_versions(self, repo: Path | None = None) -> VersionMarker:
        """The format, recipe, and chunk side the checked-out producer bakes."""
        del repo
        return self.spec.source_versions()

    def write_version_marker(self, directory: Path, marker: VersionMarker | None = None) -> Path:
        marker = marker or self.source_versions()
        path = Path(directory) / self.spec.version_marker_name
        temporary = Path(directory) / f".{self.spec.version_marker_name}.{uuid.uuid4().hex}.tmp"
        try:
            temporary.write_text(self.marker_text(marker), encoding="ascii", newline="\n")
            os.replace(temporary, path)
        finally:
            # An interrupted write must not leave residue the next bake reads as foreign.
            temporary.unlink(missing_ok=True)
        return path

    # -- files -------------------------------------------------------------------------------

    def _require_ordinary_file(self, path: Path, trust_root: Path, label: str) -> None:
        try:
            metadata = path.lstat()
            resolved = path.resolve(strict=True)
            root = Path(trust_root).resolve(strict=True)
        except (OSError, RuntimeError) as exc:
            self._error(f"{label} is unavailable: {path}: {exc}")
        reparse = getattr(stat, "FILE_ATTRIBUTE_REPARSE_POINT", 0x400)
        if (stat.S_ISLNK(metadata.st_mode) or not stat.S_ISREG(metadata.st_mode) or
                getattr(metadata, "st_file_attributes", 0) & reparse or
                not resolved.is_relative_to(root)):
            self._error(f"{label} is not an ordinary contained file: {path}")

    def _require_ordinary_directory(self, path: Path, trust_root: Path, label: str) -> None:
        try:
            metadata = path.lstat()
            resolved = path.resolve(strict=True)
            root = Path(trust_root).resolve(strict=True)
        except (OSError, RuntimeError) as exc:
            self._error(f"{label} is unavailable: {path}: {exc}")
        reparse = getattr(stat, "FILE_ATTRIBUTE_REPARSE_POINT", 0x400)
        if (stat.S_ISLNK(metadata.st_mode) or not stat.S_ISDIR(metadata.st_mode) or
                getattr(metadata, "st_file_attributes", 0) & reparse or
                not resolved.is_relative_to(root)):
            self._error(f"{label} is not an ordinary contained directory: {path}")

    def chunk_file_name(self, origin_word: int, side: int) -> str:
        if not 0 <= origin_word <= 0xFEFE or not 1 <= side <= 255:
            self._error("chunk origin or side is outside the world")
        return f"{self.spec.chunk_prefix}_{origin_word:04x}_{side}.{self.spec.chunk_extension}"

    def parse_chunk_file_name(self, name: str) -> tuple[int, int] | None:
        """(origin_word, side) for a chunk file name, or None for anything else."""
        match = self._entry_name.fullmatch(name)
        if match is None:
            return None
        origin, side = int(match.group(1), 16), int(match.group(2))
        if (origin > 0xFEFE or side > 255 or (origin >> 8) + side > 255
                or (origin & 0xFF) + side > 255):
            return None
        if name != self.chunk_file_name(origin, side):
            return None
        return origin, side

    def is_tier_entry_name(self, name: str) -> bool:
        return self.parse_chunk_file_name(name) is not None or name == self.spec.version_marker_name

    def world_chunk_origins(self, side: int | None = None) -> tuple[int, ...]:
        try:
            return world_chunk_origins(side or self.spec.chunk_side)
        except ValueError as exc:
            self._error(str(exc))

    def list_tier_files(self, directory: Path) -> list[str]:
        """Names of the files in a tier directory; anything but tier files is an error."""
        directory = Path(directory)
        self._require_ordinary_directory(directory, directory.parent, f"{self.spec.label} directory")
        names = []
        with os.scandir(directory) as entries:
            for entry in entries:
                if not self.is_tier_entry_name(entry.name):
                    self._error(f"{self.spec.label} directory holds a foreign entry: {entry.name}")
                if not tier_files.is_ordinary_file(entry):
                    self._error(f"{self.spec.label} file is not an ordinary contained file: "
                                f"{directory / entry.name}")
                names.append(entry.name)
        names.sort(key=lambda name: name.encode("ascii"))
        return names

    # -- index -------------------------------------------------------------------------------

    @staticmethod
    def _slot_to_json(entry: artifact.ArtifactEntry):
        return {"name": entry.relative_name, "bytes": entry.bytes, "sha256": entry.sha256.hex()}

    def _slot_from_json(self, value, label):
        strict_json.require_members(value, _SLOT_FIELDS, label)
        name = value["name"]
        if not isinstance(name, str) or not self.is_tier_entry_name(name):
            self._error(f"{label} name is not a {self.spec.label} tier file name")
        size = strict_json.uint(value["bytes"], f"{label} bytes", strict_json.U64_MAX)
        digest = strict_json.hex32(value["sha256"], f"{label} sha256")
        return artifact.ArtifactEntry(name, size, digest)

    def create_index(self, *, versions: VersionMarker, entries) -> TierIndex:
        entries = tuple(sorted(entries, key=lambda entry: entry.relative_name.encode("ascii")))
        self._validate_entries(entries, versions)
        value = {
            "schema": self.spec.schema,
            "format_version": strict_json.uint(versions.format_version, "format version"),
            "recipe_revision": strict_json.uint(versions.recipe_revision, "recipe revision"),
            "chunk_side": strict_json.uint(versions.chunk_side, "chunk side"),
            "directory": self.spec.directory_name,
            "entries": [self._slot_to_json(entry) for entry in entries],
        }
        for tag in _OPTIONAL_TAGS:
            if getattr(versions, f"{tag}_tag"):
                value[f"{tag}_tag"] = strict_json.uint(getattr(versions, f"{tag}_tag"), f"{tag} tag")
        return TierIndex(self.spec, value, entries)

    def _validate_entries(self, entries, versions: VersionMarker) -> None:
        label = self.spec.label
        if len(entries) > MAX_ENTRIES:
            self._error(f"{label} index exceeds the artifact count bound")
        names = [entry.relative_name for entry in entries]
        if names != sorted(set(names), key=lambda name: name.encode("ascii")):
            self._error(f"{label} index entries are duplicate or unsorted")
        if self.spec.version_marker_name not in names:
            self._error(f"{label} index must list the version marker")
        origins: set[int] = set()
        for entry in entries:
            if not self.is_tier_entry_name(entry.relative_name):
                self._error(f"{label} index lists a foreign name: {entry.relative_name}")
            entry.validate()
            region = self.parse_chunk_file_name(entry.relative_name)
            if region is None:
                continue
            origin, side = region
            if side != versions.chunk_side:
                self._error(
                    f"chunk {entry.relative_name} does not use the tier chunk side {versions.chunk_side}")
            if (origin >> 8) % side or (origin & 0xFF) % side:
                self._error(f"chunk {entry.relative_name} is not aligned to the tier chunk grid")
            if origin in origins:
                self._error(f"chunk {entry.relative_name} overlaps another chunk")
            origins.add(origin)
        # A shippable tier covers the whole exterior world exactly: a marker-only or partial
        # directory must never bind, stage, or install (the runtime treats an uncovered block
        # as having no world dressing, so a gap would silently ship as bare ground). Aligned,
        # same-side chunks cannot overlap, so exact origin equality is the test.
        expected = set(self.world_chunk_origins(versions.chunk_side))
        if origins != expected:
            missing = sorted(expected - origins)
            extra = sorted(origins - expected)
            self._error(f"{label} tier does not cover the world exactly"
                        f" (missing {len(missing)} chunk(s), e.g. {[f'0x{o:04X}' for o in missing[:3]]};"
                        f" extra {len(extra)})")

    def build_index(self, directory: Path) -> TierIndex:
        """Enumerate and hash a tier directory into its index."""
        directory = Path(directory)
        names = self.list_tier_files(directory)
        if self.spec.version_marker_name not in names:
            self._error(f"{self.spec.label} directory has no {self.spec.version_marker_name}: "
                        "re-run the tier bake")
        versions = self.read_version_marker(directory)
        paths = [directory / name for name in names]
        entries = tuple(
            artifact.ArtifactEntry(name, path.stat().st_size, digest)
            for name, path, digest in zip(names, paths, tier_files.sha256_files(paths)))
        return self.create_index(versions=versions, entries=entries)

    def parse(self, data: bytes) -> TierIndex:
        label = self.spec.label
        try:
            value = strict_json.loads(data, max_bytes=MAX_INDEX_BYTES)
            optional = _OPTIONAL_FIELDS & set(value) if isinstance(value, dict) else set()
            strict_json.require_members(value, _FIELDS | optional, f"{label} index")
            if value["schema"] != self.spec.schema:
                self._error(f"{label} index schema is unsupported")
            versions = VersionMarker(
                strict_json.uint(value["format_version"], "format version"),
                strict_json.uint(value["recipe_revision"], "recipe revision"),
                strict_json.uint(value["chunk_side"], "chunk side"),
                strict_json.uint(value.get("fields_tag", 0), "fields tag", 0xFFFF_FFFF),
                strict_json.uint(value.get("towns_tag", 0), "towns tag", 0xFFFF_FFFF))
            for tag in _OPTIONAL_TAGS:
                if f"{tag}_tag" in value and not getattr(versions, f"{tag}_tag"):
                    self._error(f"{label} index {tag} tag must be nonzero when present")
            if not 1 <= versions.chunk_side <= 255:
                self._error(f"{label} index chunk side is outside [1, 255]")
            if value["directory"] != self.spec.directory_name:
                self._error(f"{label} index names an unexpected directory")
            if not isinstance(value["entries"], list):
                self._error(f"{label} index entries is not an array")
            entries = tuple(self._slot_from_json(row, f"{label} index entry")
                            for row in value["entries"])
        except strict_json.StrictJsonError as exc:
            raise self.spec.error_class(str(exc)) from exc
        self._validate_entries(entries, versions)
        return TierIndex(self.spec, value, entries)

    def validate_directory(self, directory: Path, index: TierIndex) -> None:
        """Prove the directory holds exactly the indexed files, byte for byte."""
        label = self.spec.label
        directory = Path(directory)
        names = self.list_tier_files(directory)
        indexed = [entry.relative_name for entry in index.entries]
        if names != indexed:
            extra = sorted(set(names) - set(indexed))
            missing = sorted(set(indexed) - set(names))
            self._error(f"{label} directory does not match its index"
                        f" (unlisted: {extra[:5]}, missing: {missing[:5]})")
        if self.read_version_marker(directory) != index.versions:
            self._error(f"{label} version marker disagrees with its index")
        paths = [directory / entry.relative_name for entry in index.entries]
        for entry, path in zip(index.entries, paths):
            if path.stat().st_size != entry.bytes:
                self._error(f"{label} file byte length mismatch: {entry.relative_name}")
        for entry, digest in zip(index.entries, tier_files.sha256_files(paths)):
            if digest != entry.sha256:
                self._error(f"{label} file digest mismatch: {entry.relative_name}")

    # -- mirroring and staging -----------------------------------------------------------------

    def mirror(self, source: Path, destination: Path) -> MirrorResult:
        """Make `destination` hold exactly the tier files of `source` (see meshrep_cache_v1.mirror)."""
        source = Path(source)
        destination = Path(destination)
        if not os.path.lexists(source):
            removed = 0
            if os.path.lexists(destination):
                self.sweep_temporaries(destination)
                removed = len(self.list_tier_files(destination))
                shutil.rmtree(destination)
            return MirrorResult(0, 0, removed)
        wanted = self.list_tier_files(source)
        if os.path.lexists(destination):
            self.sweep_temporaries(destination)
            present = self.list_tier_files(destination)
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

    def sweep_temporaries(self, directory: Path) -> None:
        """Remove the temporaries an interrupted mirror or marker write left behind (owned names only)."""
        directory = Path(directory)
        self._require_ordinary_directory(directory, directory.parent, f"{self.spec.label} directory")
        with os.scandir(directory) as entries:
            leftovers = [entry.name for entry in entries if self._temporary_name.fullmatch(entry.name)]
        for name in leftovers:
            path = directory / name
            if not path.is_symlink() and path.is_file():
                path.unlink()

    def project_cache_directory(self, repo: Path) -> Path:
        """Where the tier bake writes and the editor reads the shipped tier."""
        return Path(repo) / "ue" / "Content" / "Mattekar" / "Rendition" / self.spec.directory_name

    def installed_cache_directory(self, content_root: Path) -> Path:
        return Path(content_root) / "Mattekar" / "Rendition" / self.spec.directory_name

    def staging_directory(self, content_root: Path) -> Path:
        return Path(content_root) / "Mattekar" / "Rendition" / self.staging_directory_name

    def stage(self, repo: Path, content_root: Path) -> MirrorResult:
        """Mirror the project's tier bake into the Content root's staging sibling.

        Refuses a tier whose marker disagrees with the producer constants (a tier that would bind
        and install cleanly and then be rejected by every chunk open) or with the ground-cover
        fields the checked-out regions rasterize to (a tier baked against other regions)."""
        source = self.project_cache_directory(repo)
        if os.path.lexists(source):
            marker = self.read_version_marker(source)
            expected = self.source_versions(repo)
            if marker != expected:
                self._error(
                    f"{self.spec.label} tier at {source} was baked as {marker.describe()}; the "
                    f"producer and regions give {expected.describe()}. Re-run the tier bake "
                    "before staging.")
            # Exact contents, not just the marker: a partial or padded tier must fail here, at the
            # stage, rather than later in publish against a half-mirrored staging sibling.
            self.build_index(source)
        return self.mirror(source, self.staging_directory(content_root))


def export_surface(tier: BiomeTier, namespace: dict) -> None:
    """Bind the duck-typed module surface the Base tier call sites use onto a facade module."""
    spec = tier.spec
    namespace.update(
        SCHEMA=spec.schema,
        SIDECAR_NAME=spec.sidecar_name,
        DIRECTORY_NAME=spec.directory_name,
        VERSION_MARKER_NAME=spec.version_marker_name,
        MAX_INDEX_BYTES=MAX_INDEX_BYTES,
        MAX_ENTRIES=MAX_ENTRIES,
        WORLD_CHUNK_SIDE=spec.chunk_side,
        STAGING_DIRECTORY_NAME=tier.staging_directory_name,
        PREVIOUS_DIRECTORY_NAME=tier.previous_directory_name,
        VersionMarker=VersionMarker,
        TierIndex=TierIndex,
        MirrorResult=MirrorResult,
        parse_version_marker=tier.parse_version_marker,
        read_version_marker=tier.read_version_marker,
        source_versions=tier.source_versions,
        marker_text=tier.marker_text,
        write_version_marker=tier.write_version_marker,
        chunk_file_name=tier.chunk_file_name,
        parse_chunk_file_name=tier.parse_chunk_file_name,
        is_tier_entry_name=tier.is_tier_entry_name,
        world_chunk_origins=tier.world_chunk_origins,
        list_tier_files=tier.list_tier_files,
        build_index=tier.build_index,
        parse=tier.parse,
        validate_directory=tier.validate_directory,
        mirror=tier.mirror,
        sweep_temporaries=tier.sweep_temporaries,
        project_cache_directory=tier.project_cache_directory,
        installed_cache_directory=tier.installed_cache_directory,
        staging_directory=tier.staging_directory,
        stage=tier.stage,
    )
