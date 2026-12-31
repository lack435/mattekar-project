"""ADR 0028 P4 production catalog join and Local install assembly."""

from __future__ import annotations

import hashlib
import json
import os
import shutil
import uuid
import contextlib
import ctypes
from dataclasses import dataclass
from pathlib import Path

from tools.rendition import activation_v1 as activation
from tools.rendition import artifact_v1 as artifact
from tools.rendition import authority_v1 as authority
from tools.rendition import base_manifest_v1 as base_manifest
from tools.rendition import catalog_v1 as catalog
from tools.rendition import catalog_v2
from tools.rendition import envelope_v1 as envelope
from tools.rendition import envelope_v2
from tools.rendition import install_record_v1 as install_record
from tools.rendition import biome_coverage_tier_v1 as biome_coverage
from tools.rendition import biome_family_dressing_tier_v1 as biome_family_dressing
from tools.rendition import biome_ground_fields_tier_v1 as biome_ground_fields
from tools.rendition import biome_town_wear_tier_v1 as biome_town_wear
from tools.rendition import meshrep_cache_v1 as meshrep_cache
from tools.rendition import representation_plan_v1 as representation
from tools.rendition import shared_archives_v1 as shared_archives
from tools.rendition import strict_json
from tools.rendition import tier_files_v1 as tier_files


# Local install contract revision 11 drops the install-generated wide Olthoi room file: the rooms
# generate at run time (ADR 0055).
CONTENT_CONTRACT_REVISION = 11
BASE_CONTENT_CONTRACT_REVISION = 8
PACK_ID = "classic-dat-local"
PRODUCER_ID = "mattekar-tools"
PRODUCER_VERSION = "1.0.0"
MAX_PIPELINE_REPORT_BYTES = 64 * 1024 * 1024

# These are the complete production runtime-streamed files for the current Local
# pack. They are explicit by contract: adding a runtime blob requires adding its
# exact relative path here and a focused parser/consumer test. No glob widens the
# installed artifact set. Removing an entry also adds it to
# cookless_content_pack_v1.RETIRED_LOOSE_PATHS, so the export deletes the old copy.
RUNTIME_LOOSE_FILES = (
    "ambient_profiles.json",
    "envcell_shapes.json",
    "landblock_coverage.bin",
    "landblock_coverage.json",
    "landblock_envcell_portals.bin",
    "landblock_envcells.bin",
    "landblock_object_cells.bin",
    "landblock_objects.bin",
    "landblock_scenery.bin",
    "landblock_terrain_cut.bin",
    "particle_programs_v1.json",
    "payload/environment/biome/biome_dressing.bin",
    "payload/environment/biome/biome_exclusions.bin",
    "payload/environment/biome/biome_species_bindings.json",
    "payload/environment/biome/dynamic_bounds.bin",
    "payload/environment/water/water_index.acwb",
    "payload/environment/water/water_masks.acwm",
    "payload/environment/water/water_surface_registry.acwr",
    "payload/environment/water/water_tiles.acwt",
    # Character-creation art option/DID map: a cookless set must present pre-world semantics
    # without a pak-routed imported manifest (Phase 4 WS-A).
    "preworld_art.json",
    "runtime-bound-mesh-corpus.accontent",
    "runtime-celestial-art.accontent",
    "runtime-cursors.accontent",
    "runtime-cursors.json",
    "runtime-envcell-shapes.accontent",
    "runtime-item-icons.accontent",
    "runtime-original-view-entities.accontent",
    "runtime-original-view-scenery.accontent",
    "runtime-original-view-sky.accontent",
    "runtime-particle-meshes.accontent",
    "runtime-preworld-art.accontent",
    "runtime-restored-item-icons.json",
    "runtime-restored-particles.json",
    "runtime-restored-parts.accontent",
    "runtime-restored-parts.json",
    "runtime-restored-sky.json",
    "runtime-restored-spell-icons.json",
    "runtime-restored-textures.accontent",
    "runtime-rig-corpus.accontent",
    "runtime-sounds.accontent",
    "runtime-spell-icons.accontent",
    "runtime-terrain-array-restored.acta",
    "runtime-terrain-array.acta",
    # Particle playback semantics stay DAT-authored, but are now accepted Local artifacts. The
    # imported particle_assets.json payload-path map is intentionally not part of a cookless set.
    "script_particles.json",
    "setup_lights.json",
    "setup_part_defaults.json",
    "setup_particles.json",
    "spell_effects.json",
    "surface_response.json",
    "terrain_control.bin",
    "terrain_world.bin",
    "weather_profiles.json",
)

LOCAL_CONTAINER_FILES = (
    "pakchunk1-Windows.pak",
    "pakchunk1-Windows.utoc",
    "pakchunk1-Windows.ucas",
)
BASE_CONTAINER_FILES = (
    "Mattekar-Windows.pak",
    "Mattekar-Windows.utoc",
    "Mattekar-Windows.ucas",
)
BASE_LOCK_NAME = "install.lock"


class ProductionPackError(RuntimeError):
    """The complete current production outputs cannot form one Local identity."""


@dataclass(frozen=True)
class LocalCandidate:
    install: install_record.InstallRecord
    sources: dict[str, Path]
    envelope_path: Path


def _publish_bytes(path: Path, data: bytes) -> None:
    path = activation._extended(path)
    path.parent.mkdir(parents=True, exist_ok=True)
    temporary = path.with_name(f".{path.name}.{uuid.uuid4().hex}.tmp")
    try:
        with temporary.open("xb") as stream:
            stream.write(data)
            stream.flush()
            os.fsync(stream.fileno())
        activation._replace_write_through(temporary, path)
        with path.open("rb+") as stream:
            os.fsync(stream.fileno())
    finally:
        try:
            temporary.unlink()
        except FileNotFoundError:
            pass


def _entry(path: Path, relative_name: str) -> artifact.ArtifactEntry:
    digest = hashlib.sha256()
    try:
        with path.open("rb") as stream:
            for block in iter(lambda: stream.read(1024 * 1024), b""):
                digest.update(block)
    except OSError as exc:
        raise ProductionPackError(f"artifact is unavailable: {path}") from exc
    return artifact.ArtifactEntry(relative_name, path.stat().st_size, digest.digest())


def _catalog_selection_objects(catalog_bytes: bytes) -> list[dict[str, str]]:
    """Reconstruct the exact path/class roots from canonical MTRD bytes."""
    try:
        schema = int.from_bytes(catalog_bytes[4:6], "little")
        parsed = (catalog_v2.parse_mtrd(catalog_bytes) if schema == 2
                  else catalog.parse_mtrd(catalog_bytes))
        sections = parsed.sections if schema == 1 else parsed.base.sections
    except catalog.CatalogError as exc:
        raise ProductionPackError("joined catalog is invalid during cook verification") from exc
    path_section = sections[catalog.SectionKind.PATH_REFS]
    path_refs = [catalog.PATH_REF_STRUCT.unpack_from(
        path_section.payload, index * catalog.PATH_REF_STRUCT.size)[0]
        for index in range(path_section.count)]
    selected_by_path: dict[str, str] = {}
    record_section = sections[catalog.SectionKind.RECORDS]
    for index in range(record_section.count):
        row = catalog.RECORD_STRUCT.unpack_from(
            record_section.payload, index * catalog.RECORD_STRUCT.size)
        class_index, first_path, path_count = row[7], row[8], row[9]
        expected_class = parsed.strings[class_index]
        for path_index in range(first_path, first_path + path_count):
            object_path = parsed.strings[path_refs[path_index]]
            previous = selected_by_path.setdefault(object_path, expected_class)
            if previous != expected_class:
                raise ProductionPackError(
                    f"joined catalog has conflicting classes for {object_path}")
    return [
        {"object_path": object_path, "expected_class": expected_class}
        for object_path, expected_class in sorted(
            selected_by_path.items(), key=lambda row: row[0].encode("ascii"))
    ]


def corpus_id(dat_root: Path, names: tuple[str, ...]) -> bytes:
    """Hash exact source DAT identities without retaining player file paths."""
    rows = []
    for name in sorted(names, key=lambda value: value.encode("ascii")):
        path = dat_root / name
        entry = _entry(path, name)
        rows.append(entry.canonical_bytes())
    return catalog.canonical_hash("MattekarDatCorpusV1", rows)


def next_generation(local_root: Path) -> int:
    recovery = activation.recover(local_root)
    if recovery.outcome == activation.RecoveryOutcome.REPAIR_REQUIRED:
        raise ProductionPackError(recovery.diagnostic)
    if recovery.active is None:
        return 1
    if recovery.active.commit_generation == 0xFFFFFFFFFFFFFFFF:
        raise ProductionPackError("Local commit generation is exhausted")
    return recovery.active.commit_generation + 1


def retire_fixed_local_containers(installed_paks: Path) -> int:
    """Remove the pre-P4 fixed Local trio before active-pointer publication.

    BuildCookRun must first stage these files at the fixed path so activation can
    validate and copy them. The caller invokes this while holding the activation
    lock, after the immutable set is durable and before active.json commits.
    Partial retirement is safe: startup rejects every nonzero fixed-file count.

    The cookless editor reconcile (reconcile_editor_local_set) binds the checked-in
    Base sidecars with NO cook, so BuildCookRun never stages a Paks directory -- there
    is no cooked Local trio to retire and an absent Paks child is an empty retirement,
    not an error. Validate the Content root FIRST, then probe the Paks child with lstat:
    a missing or redirected Content ancestor still fails the ordinary-directory guard
    (never silently mistaken for "nothing to retire"), while a symlink/reparse point AT
    Paks reaches -- and is rejected by -- the guard below.
    """
    content_root = installed_paks.parent
    _require_ordinary_directory(content_root, content_root.parent, "Content root")
    try:
        installed_paks.lstat()
    except FileNotFoundError:
        return 0
    _require_ordinary_directory(installed_paks, content_root, "installed Paks root")
    removed = 0
    for name in LOCAL_CONTAINER_FILES:
        path = installed_paks / name
        try:
            stat_result = path.lstat()
        except FileNotFoundError:
            continue
        if path.is_symlink() or not path.is_file():
            raise ProductionPackError(
                f"legacy fixed Local container is not a regular file: {path}")
        # Windows reports junctions/symlinks through this flag even when a Python
        # build's is_symlink support does not recognize the reparse subtype.
        if getattr(stat_result, "st_file_attributes", 0) & 0x400:
            raise ProductionPackError(
                f"legacy fixed Local container is a reparse point: {path}")
        path.unlink()
        removed += 1
    return removed


def validated_base_content_id(base_root: Path) -> str:
    """Bind the installed Base sidecars before using their diagnostic identity."""
    try:
        manifest = base_manifest.parse(
            (base_root / base_manifest.MANIFEST_NAME).read_bytes())
        representation_policy_bytes = None
        if manifest.value["content_contract_revision"] == BASE_CONTENT_CONTRACT_REVISION:
            representation_policy_bytes = (
                base_root / representation.SIDECAR_NAME).read_bytes()
        manifest.bind(
            (base_root / base_manifest.ENVELOPE_NAME).read_bytes(),
            (base_root / base_manifest.CATALOG_NAME).read_bytes(),
            (base_root / authority.SIDECAR_NAME).read_bytes(),
            representation_policy_bytes,
          )
    except (OSError, ValueError) as exc:
        raise ProductionPackError("installed Base rendition identity is unavailable") from exc
    return manifest.value["base_content_id"]


def publish_base_identity(*, source_root: Path, installed_paks: Path,
                          destination_root: Path, _lock_held: bool = False,
                          meshrep_cache_source: Path | None = None,
                          biome_coverage_source: Path | None = None,
                          biome_family_dressing_source: Path | None = None,
                          biome_ground_fields_source: Path | None = None,
                          biome_town_wear_source: Path | None = None) -> str:
    """Bind the installed Base container trio to loose Base sidecars after placement.

    Shipped Base tiers (meshrep cache, issue #1182; biome coverage and family dressing, issue
    #1295): each tier
    directory beside the Base sidecars is bound through its own index loose row. With a
    ``*_source`` given, that staged directory (or, when the path does not exist, no tier at all)
    replaces the live directory in the same transaction as the sidecars -- swapped in before the
    Base directory is replaced and swapped back on any failure, so the installed set is always
    consistent. With None, the live directory is bound as it stands (a freshly copied bundle tree).
    """
    if not _lock_held:
        with _exclusive_base_lock(installed_paks.parent):
            return publish_base_identity(
                source_root=source_root,
                installed_paks=installed_paks,
                destination_root=destination_root,
                _lock_held=True,
                meshrep_cache_source=meshrep_cache_source,
                biome_coverage_source=biome_coverage_source,
                biome_family_dressing_source=biome_family_dressing_source,
                biome_ground_fields_source=biome_ground_fields_source,
                biome_town_wear_source=biome_town_wear_source,
            )
    # Recover what an interrupted publish left behind BEFORE anything is read or built from
    # the installed tree: first the sidecar unit (a retained .Base.previous with no current
    # unit is the authoritative Base), then the cache swap, which is judged against the
    # sidecars that are then installed.
    destination_root.parent.mkdir(parents=True, exist_ok=True)
    backup_root = destination_root.with_name(f".{destination_root.name}.previous")
    if destination_root.exists():
        _require_ordinary_directory(
            destination_root, destination_root.parent, "Base identity destination")
    if os.path.lexists(backup_root):
        _require_ordinary_directory(
            backup_root, backup_root.parent, "retained Base sidecar unit")
        if destination_root.exists():
            try:
                validated_base_content_id(destination_root)
            except ProductionPackError:
                raise ProductionPackError(
                    "Base sidecar publication needs repair: current and retained units coexist")
            shutil.rmtree(backup_root)
        else:
            try:
                validated_base_content_id(backup_root)
            except ProductionPackError as exc:
                raise ProductionPackError(
                    "retained Base sidecar unit is corrupt; installer repair is required") from exc
            activation._replace_write_through(backup_root, destination_root)
    for tier in BASE_TIERS:
        _recover_tier_swap(destination_root, tier)
    catalog_path = source_root / base_manifest.CATALOG_NAME
    policy_path = source_root / authority.SIDECAR_NAME
    representation_policy_path = source_root / representation.SIDECAR_NAME
    _require_ordinary_file(catalog_path, source_root, "Base catalog source")
    _require_ordinary_file(policy_path, source_root, "Base authority source")
    _require_ordinary_file(
        representation_policy_path, source_root, "Base representation policy source")
    catalog_bytes = catalog_path.read_bytes()
    policy_bytes = policy_path.read_bytes()
    representation_policy_bytes = representation_policy_path.read_bytes()
    container_sources = tuple(installed_paks / name for name in BASE_CONTAINER_FILES)
    for path in container_sources:
        _require_ordinary_file(path, installed_paks, "installed Base container")
    containers = tuple(_entry(path, path.name) for path in container_sources)
    loose_rows = [
        _entry(policy_path, authority.SIDECAR_NAME),
        _entry(representation_policy_path, representation.SIDECAR_NAME),
    ]
    # Shipped Base tiers (meshrep cache, issue #1182; biome coverage and family dressing, issue
    # #1295): when the installed tree carries a tier directory beside the Base sidecars, its
    # index becomes one more Base loose sidecar, so the Base identity binds every tier file and
    # any change to a tier changes the identity.
    tier_sources = {
        meshrep_cache: meshrep_cache_source,
        biome_coverage: biome_coverage_source,
        biome_family_dressing: biome_family_dressing_source,
        biome_ground_fields: biome_ground_fields_source,
        biome_town_wear: biome_town_wear_source,
    }
    tiers: list[_TierSwap] = []
    for tier in BASE_TIERS:
        source = tier_sources[tier]
        live = destination_root.parent / tier.DIRECTORY_NAME
        directory = live if source is None else Path(os.path.abspath(source))
        index_bytes = None
        if os.path.lexists(directory):
            _require_ordinary_directory(
                directory, destination_root.parent, f"installed {tier.DIRECTORY_NAME} directory")
            try:
                index_bytes = tier.build_index(directory).canonical_json()
            except ValueError as exc:
                raise ProductionPackError(
                    f"installed {tier.DIRECTORY_NAME} tier cannot be bound: {exc}") from exc
            loose_rows.append(_entry_bytes(tier.SIDECAR_NAME, index_bytes))
        tiers.append(_TierSwap(
            tier=tier, source_given=source is not None, live=live, directory=directory,
            previous=destination_root.parent / tier.PREVIOUS_DIRECTORY_NAME,
            index_bytes=index_bytes))
    loose = tuple(sorted(loose_rows, key=lambda row: row.relative_name.encode("ascii")))
    table = artifact.ArtifactTable(catalog.PackRole.BASE, containers, loose)
    pack = envelope_v2.PackEnvelope.create(
        pack_id="mattekar-base",
        role=catalog.PackRole.BASE,
        producer_id=PRODUCER_ID,
        producer_version=PRODUCER_VERSION,
        content_contract_min=BASE_CONTENT_CONTRACT_REVISION,
        content_contract_max=BASE_CONTENT_CONTRACT_REVISION,
        catalog_bytes=catalog_bytes,
        artifact_table_sha256=table.table_hash(),
        provenance=envelope_v2.catalog_provenance(catalog_bytes),
    )
    envelope_bytes = pack.canonical_json()
    manifest = base_manifest.BasePackManifest.create(
        content_contract_revision=BASE_CONTENT_CONTRACT_REVISION,
        content_contract_min=BASE_CONTENT_CONTRACT_REVISION,
        content_contract_max=BASE_CONTENT_CONTRACT_REVISION,
        base_pack_id="mattekar-base",
        base_content_id=pack.value["pack_content_id"],
        envelope=_entry_bytes(base_manifest.ENVELOPE_NAME, envelope_bytes),
        catalog_slot=_entry(catalog_path, base_manifest.CATALOG_NAME),
        containers=containers,
        loose=loose,
    )
    manifest.bind(
        envelope_bytes, catalog_bytes, policy_bytes, representation_policy_bytes)
    staging_root = destination_root.with_name(
        f".{destination_root.name}.{uuid.uuid4().hex}.staging")
    staging_root.mkdir()
    committed = False
    try:
        _publish_bytes(staging_root / base_manifest.CATALOG_NAME, catalog_bytes)
        _publish_bytes(staging_root / authority.SIDECAR_NAME, policy_bytes)
        _publish_bytes(
            staging_root / representation.SIDECAR_NAME, representation_policy_bytes)
        for swap in tiers:
            if swap.index_bytes is not None:
                _publish_bytes(staging_root / swap.tier.SIDECAR_NAME, swap.index_bytes)
        _publish_bytes(staging_root / base_manifest.ENVELOPE_NAME, envelope_bytes)
        _publish_bytes(staging_root / base_manifest.MANIFEST_NAME, manifest.canonical_json())
        if validated_base_content_id(staging_root) != pack.value["pack_content_id"]:
            raise ProductionPackError("staged Base identity failed validation")
        for swap in tiers:
            if not swap.source_given:
                continue
            # Swap the staged tier into place first: two same-volume renames, undone below if
            # anything after them fails, so the sidecars never commit against another directory.
            if os.path.lexists(swap.live):
                _require_ordinary_directory(
                    swap.live, destination_root.parent,
                    f"installed {swap.tier.DIRECTORY_NAME} directory")
                os.rename(swap.live, swap.previous)
            swap.swapped = True
            if os.path.lexists(swap.directory):
                os.rename(swap.directory, swap.live)
                swap.source_moved = True
        if destination_root.exists():
            validated_base_content_id(destination_root)
            activation._replace_write_through(destination_root, backup_root)
        activation._replace_write_through(staging_root, destination_root)
        if validated_base_content_id(destination_root) != pack.value["pack_content_id"]:
            raise ProductionPackError("published Base identity failed validation")
        # From here the new unit is committed and consistent (new sidecars bind the live
        # cache); what follows only discards retained copies, and a failure there must not
        # roll anything back -- the next publish's recovery removes the residue.
        committed = True
        if backup_root.exists():
            shutil.rmtree(backup_root)
        for swap in tiers:
            if swap.swapped and os.path.lexists(swap.previous):
                shutil.rmtree(swap.previous)
    except Exception:
        if committed:
            raise
        # Tiers first (two cheap renames each), then the sidecars, so a Base restore that itself
        # fails still leaves each tier matching the retained sidecars the next publish recovers.
        for swap in reversed(tiers):
            if swap.swapped:
                if swap.source_moved and os.path.lexists(swap.live):
                    os.rename(swap.live, swap.directory)
                if os.path.lexists(swap.previous):
                    os.rename(swap.previous, swap.live)
        # The retained unit is authoritative once it exists: a failure between moving the
        # current sidecars aside and moving the staged ones in leaves no destination at all,
        # and that window must roll back too.
        if backup_root.exists():
            if destination_root.exists():
                shutil.rmtree(destination_root)
            activation._replace_write_through(backup_root, destination_root)
        raise
    finally:
        if staging_root.exists():
            shutil.rmtree(staging_root)
    return pack.value["pack_content_id"]


# The shipped Base tiers: directories beside the Base sidecars, each bound by one index
# sidecar. Every module exposes the same surface (SIDECAR_NAME, DIRECTORY_NAME,
# PREVIOUS_DIRECTORY_NAME, build_index, parse, validate_directory, installed_cache_directory).
BASE_TIERS = (meshrep_cache, biome_coverage, biome_family_dressing, biome_ground_fields,
              biome_town_wear)


class _TierSwap:
    """Per-tier state of one publish_base_identity transaction."""

    def __init__(self, *, tier, source_given: bool, live: Path, directory: Path,
                 previous: Path, index_bytes: bytes | None):
        self.tier = tier
        self.source_given = source_given
        self.live = live
        self.directory = directory
        self.previous = previous
        self.index_bytes = index_bytes
        self.swapped = False
        self.source_moved = False


def _bound_tier_index(base_root: Path, tier):
    """The tier index the installed Base sidecars bind, or None (no sidecars, no row).

    Only an ordinary, contained manifest and index whose bytes match the manifest's own row
    are trusted; anything else is refused rather than allowed to steer recovery."""
    manifest_path = base_root / base_manifest.MANIFEST_NAME
    if not os.path.lexists(manifest_path):
        return None
    _require_ordinary_file(manifest_path, base_root, "installed Base manifest")
    try:
        manifest = base_manifest.parse(manifest_path.read_bytes())
    except (OSError, ValueError) as exc:
        raise ProductionPackError(
            "installed Base manifest is unreadable; installer repair is required") from exc
    row = next((row for row in manifest.loose
                if row.relative_name == tier.SIDECAR_NAME), None)
    if row is None:
        return None
    index_path = base_root / tier.SIDECAR_NAME
    _require_ordinary_file(index_path, base_root, f"installed Base {tier.DIRECTORY_NAME} index")
    data = index_path.read_bytes()
    if len(data) != row.bytes or hashlib.sha256(data).digest() != row.sha256:
        raise ProductionPackError(
            f"installed Base {tier.DIRECTORY_NAME} index does not match its manifest row; "
            "installer repair is required")
    try:
        return tier.parse(data)
    except ValueError as exc:
        raise ProductionPackError(
            f"installed Base {tier.DIRECTORY_NAME} index is unreadable; "
            "installer repair is required") from exc


def _bound_meshrep_index(base_root: Path):
    return _bound_tier_index(base_root, meshrep_cache)


def _tier_directory_matches(directory: Path, index, tier) -> bool:
    try:
        tier.validate_directory(directory, index)
    except (OSError, ValueError):
        return False
    return True


def _meshrep_directory_matches(directory: Path, index) -> bool:
    return _tier_directory_matches(directory, index, meshrep_cache)


def _recover_tier_swap(destination_root: Path, tier) -> None:
    """Finish or undo a tier swap a crashed publish left behind.

    The swap is two renames (live -> previous, staged -> live) made before the sidecars commit,
    so a crash can leave `previous` alone (between the renames) or beside a live directory
    (before, or after, the sidecar commit). The installed sidecars decide: whichever of the two
    directories they bind is kept as live and the other is discarded; when they bind no tier,
    the retained copy is discarded. Neither matching is tampering, not a crash, and is refused.
    """
    rendition_root = destination_root.parent
    live = rendition_root / tier.DIRECTORY_NAME
    previous = rendition_root / tier.PREVIOUS_DIRECTORY_NAME
    if not os.path.lexists(previous):
        return
    _require_ordinary_directory(previous, rendition_root, f"retained {tier.DIRECTORY_NAME}")
    if os.path.lexists(live):
        _require_ordinary_directory(
            live, rendition_root, f"installed {tier.DIRECTORY_NAME} directory")
    bound = _bound_tier_index(destination_root, tier)
    if bound is None:
        shutil.rmtree(previous)
        return
    if os.path.lexists(live) and _tier_directory_matches(live, bound, tier):
        shutil.rmtree(previous)
        return
    if _tier_directory_matches(previous, bound, tier):
        if os.path.lexists(live):
            shutil.rmtree(live)
        os.rename(previous, live)
        return
    raise ProductionPackError(
        f"neither the installed nor the retained {tier.DIRECTORY_NAME} matches the Base "
        "sidecars; installer repair is required")


def _recover_meshrep_cache_swap(destination_root: Path) -> None:
    _recover_tier_swap(destination_root, meshrep_cache)


def _entry_bytes(relative_name: str, data: bytes) -> artifact.ArtifactEntry:
    return artifact.ArtifactEntry(
        relative_name, len(data), hashlib.sha256(data).digest())


def _base_release_targets(content_root: Path):
    base_root = content_root / "Mattekar" / "Rendition" / "Base"
    return tuple((content_root / "Paks" / name, Path("Paks") / name)
                 for name in BASE_CONTAINER_FILES) + tuple(
        (base_root / name, Path("Base") / name) for name in (
            base_manifest.CATALOG_NAME, authority.SIDECAR_NAME,
            representation.SIDECAR_NAME,
            base_manifest.ENVELOPE_NAME, base_manifest.MANIFEST_NAME))


def require_ordinary_file(path: Path, trust_root: Path, label: str) -> None:
    """Reject links/reparse points and paths whose final target escapes trust_root."""
    try:
        stat_result = path.lstat()
        resolved = path.resolve(strict=True)
        root = trust_root.resolve(strict=True)
    except (OSError, RuntimeError) as exc:
        raise ProductionPackError(f"{label} is unavailable: {path}") from exc
    if (path.is_symlink() or not path.is_file() or
            getattr(stat_result, "st_file_attributes", 0) & 0x400 or
            not resolved.is_relative_to(root)):
        raise ProductionPackError(f"{label} is not an ordinary contained file: {path}")


# Kept as a compatibility alias for existing internal callers and focused tests.
_require_ordinary_file = require_ordinary_file


def require_ordinary_directory(path: Path, trust_root: Path, label: str) -> None:
    try:
        stat_result = path.lstat()
        resolved = path.resolve(strict=True)
        root = trust_root.resolve(strict=True)
    except (OSError, RuntimeError) as exc:
        raise ProductionPackError(f"{label} is unavailable: {path}") from exc
    if (path.is_symlink() or not path.is_dir() or
            getattr(stat_result, "st_file_attributes", 0) & 0x400 or
            not resolved.is_relative_to(root)):
        raise ProductionPackError(f"{label} is not an ordinary contained directory: {path}")


# Kept as a compatibility alias for existing internal callers and focused tests.
_require_ordinary_directory = require_ordinary_directory


@contextlib.contextmanager
def _exclusive_base_lock(content_root: Path):
    _require_ordinary_directory(content_root, content_root.parent, "Content root")
    trusted_root = content_root.resolve(strict=True)
    mattekar_root = content_root / "Mattekar"
    if not mattekar_root.exists():
        mattekar_root.mkdir()
    _require_ordinary_directory(mattekar_root, content_root, "Mattekar content root")
    lock_root = content_root / "Mattekar" / "Rendition"
    if not lock_root.exists():
        lock_root.mkdir()
    _require_ordinary_directory(lock_root, content_root, "rendition lock root")
    lock_path = lock_root / BASE_LOCK_NAME
    if os.name != "nt":
        with lock_path.open("a+b"):
            yield
        return
    create_file = ctypes.windll.kernel32.CreateFileW
    create_file.argtypes = [ctypes.c_wchar_p, ctypes.c_uint32, ctypes.c_uint32,
                           ctypes.c_void_p, ctypes.c_uint32, ctypes.c_uint32,
                           ctypes.c_void_p]
    create_file.restype = ctypes.c_void_p
    handle = create_file(
        str(lock_path), 0xC0000000, 0, None, 4, 0x80 | 0x200000, None)
    if handle == ctypes.c_void_p(-1).value:
        raise ProductionPackError("Base install is in use by Mattekar or another installer")
    try:
        stat_result = lock_path.lstat()
        if (lock_path.is_symlink() or
                getattr(stat_result, "st_file_attributes", 0) & 0x400):
            raise ProductionPackError("Base install lock is a reparse point")
        final_path_name = ctypes.windll.kernel32.GetFinalPathNameByHandleW
        final_path_name.argtypes = [ctypes.c_void_p, ctypes.c_wchar_p,
                                    ctypes.c_uint32, ctypes.c_uint32]
        final_path_name.restype = ctypes.c_uint32
        required = final_path_name(handle, None, 0, 0)
        buffer = ctypes.create_unicode_buffer(required + 1)
        if not required or not final_path_name(handle, buffer, len(buffer), 0):
            raise ProductionPackError("Base install lock final path is unavailable")
        final_path = buffer.value.removeprefix("\\\\?\\")
        expected_root = str(trusted_root).removeprefix("\\\\?\\")
        if not final_path.casefold().startswith(expected_root.casefold() + "\\"):
            raise ProductionPackError("Base install lock escapes the Content root")
        yield
    finally:
        close_handle = ctypes.windll.kernel32.CloseHandle
        close_handle.argtypes = [ctypes.c_void_p]
        close_handle.restype = ctypes.c_int
        close_handle(handle)


def validate_installed_base_release(content_root: Path) -> str:
    base_root = content_root / "Mattekar" / "Rendition" / "Base"
    require_ordinary_directory(content_root, content_root.parent, "Content root")
    require_ordinary_directory(
        content_root / "Paks", content_root, "installed Base container root")
    require_ordinary_directory(base_root, content_root, "installed Base identity root")
    for name in (base_manifest.MANIFEST_NAME, base_manifest.ENVELOPE_NAME,
                 base_manifest.CATALOG_NAME, authority.SIDECAR_NAME):
        _require_ordinary_file(base_root / name, base_root, "installed Base sidecar")
    manifest = base_manifest.parse(
        (base_root / base_manifest.MANIFEST_NAME).read_bytes())
    representation_policy_bytes = None
    if manifest.value["content_contract_revision"] == BASE_CONTENT_CONTRACT_REVISION:
        representation_path = base_root / representation.SIDECAR_NAME
        _require_ordinary_file(
            representation_path, base_root, "installed Base representation sidecar")
        representation_policy_bytes = representation_path.read_bytes()
    manifest.bind(
        (base_root / base_manifest.ENVELOPE_NAME).read_bytes(),
        (base_root / base_manifest.CATALOG_NAME).read_bytes(),
        (base_root / authority.SIDECAR_NAME).read_bytes(),
        representation_policy_bytes,
    )
    for row in manifest.containers:
        path = content_root / "Paks" / row.relative_name
        require_ordinary_file(path, content_root / "Paks", "installed Base container")
        actual = _entry(path, row.relative_name)
        if actual.bytes != row.bytes or actual.sha256 != row.sha256:
            raise ProductionPackError("installed Base container differs from its manifest")
    for row in manifest.loose:
        path = base_root / row.relative_name
        require_ordinary_file(path, base_root, "installed Base loose artifact")
        actual = _entry(path, row.relative_name)
        if actual.bytes != row.bytes or actual.sha256 != row.sha256:
            raise ProductionPackError("installed Base loose artifact differs from its manifest")
    for tier in BASE_TIERS:
        _validate_installed_tier(content_root, manifest, tier)
    return manifest.value["base_content_id"]


def _validate_installed_tier(content_root: Path, manifest, tier) -> None:
    """A shipped tier is bound or absent: never an unbound directory the runtime reads."""
    base_root = content_root / "Mattekar" / "Rendition" / "Base"
    tier_root = tier.installed_cache_directory(content_root)
    bound = any(row.relative_name == tier.SIDECAR_NAME for row in manifest.loose)
    if not bound:
        if os.path.lexists(tier_root):
            raise ProductionPackError(
                f"installed {tier.DIRECTORY_NAME} directory is not bound by the Base manifest")
        return
    try:
        index = tier.parse((base_root / tier.SIDECAR_NAME).read_bytes())
        tier.validate_directory(tier_root, index)
    except (OSError, ValueError) as exc:
        raise ProductionPackError(
            f"installed {tier.DIRECTORY_NAME} tier failed validation: {exc}") from exc


def _validate_installed_meshrep_cache(content_root: Path, manifest) -> None:
    _validate_installed_tier(content_root, manifest, meshrep_cache)


# Kept as a compatibility alias for the transaction implementation.
_validate_installed_base_release = validate_installed_base_release


def _recover_base_transaction(content_root: Path, transaction: Path) -> None:
    _require_ordinary_directory(content_root, content_root.parent, "Content root")
    for directory, label in (
            (content_root / "Paks", "installed Base Paks root"),
            (content_root / "Mattekar", "Mattekar content root"),
            (content_root / "Mattekar" / "Rendition", "rendition root")):
        if directory.exists():
            _require_ordinary_directory(directory, content_root, label)
    if os.path.lexists(transaction):
        _require_ordinary_directory(transaction, content_root, "Base transaction root")
    journal_path = transaction / "journal.json"
    if not journal_path.is_file():
        if journal_path.exists() or journal_path.is_symlink():
            raise ProductionPackError("Base transaction journal is not an ordinary file")
        if transaction.exists():
            shutil.rmtree(transaction)
        return
    _require_ordinary_file(journal_path, transaction, "Base transaction journal")
    try:
        journal = strict_json.loads(journal_path.read_bytes())
        strict_json.require_members(journal, {"schema", "files"}, "Base transaction journal")
        if (journal["schema"] != "mattekar.base-install-transaction.v1" or
                not isinstance(journal["files"], list)):
            raise ProductionPackError("Base transaction journal schema is invalid")
        expected_pairs = [
            (relative.as_posix(), (Path("Previous") / relative).as_posix())
            for _, relative in _base_release_targets(content_root)
        ]
        if len(journal["files"]) != len(expected_pairs):
            raise ProductionPackError("Base transaction journal target set is invalid")
        for row, (expected_target, expected_backup) in zip(
                journal["files"], expected_pairs, strict=True):
            strict_json.require_members(
                row, {"target", "backup", "had_previous", "bytes", "sha256"},
                "Base transaction file")
            if (row["target"] != expected_target or
                    row["backup"] != expected_backup):
                raise ProductionPackError("Base transaction journal target set is invalid")
        committed_path = transaction / "committed"
        if committed_path.exists() or committed_path.is_symlink():
            _require_ordinary_file(
                committed_path, transaction, "Base transaction committed marker")
            _validate_installed_base_release(content_root)
            shutil.rmtree(transaction)
            return
        for row in journal["files"]:
            target = content_root / artifact.normalized_relative_name(row["target"])
            backup = transaction / artifact.normalized_relative_name(row["backup"])
            target_parent = target.parent
            if target_parent.exists():
                _require_ordinary_directory(
                    target_parent, content_root, "Base transaction target directory")
            if not isinstance(row["had_previous"], bool):
                raise ProductionPackError("Base transaction prior-state flag is invalid")
            if row["had_previous"]:
                expected_bytes = strict_json.uint(
                    row["bytes"], "Base backup bytes", strict_json.U64_MAX)
                expected_sha = strict_json.hex32(row["sha256"], "Base backup sha256")
                _require_ordinary_file(backup, transaction, "retained Base backup")
                entry = _entry(backup, backup.name)
                if entry.bytes != expected_bytes or entry.sha256 != expected_sha:
                    raise ProductionPackError("retained Base last-known-good unit is corrupt")
                target.parent.mkdir(parents=True, exist_ok=True)
                temporary = target.with_name(f".{target.name}.{uuid.uuid4().hex}.restore")
                shutil.copy2(backup, temporary)
                activation._replace_write_through(temporary, target)
            else:
                if target.exists() or target.is_symlink():
                    _require_ordinary_file(target, content_root, "Base transaction target")
                target.unlink(missing_ok=True)
    except (OSError, TypeError, ValueError, strict_json.StrictJsonError,
            artifact.ArtifactError) as exc:
        raise ProductionPackError("Base transaction recovery failed") from exc
    shutil.rmtree(transaction)


def publish_base_release(*, source_root: Path, game_root: Path,
                         content_root: Path) -> str:
    """Install chunk0 and Base sidecars with staged validation and LKG recovery.

    This transaction carries the container trio and the five Base sidecars only. It does not
    carry the shipped meshrep cache (issue #1182): mirroring ~490 MB through a journaled
    same-volume transaction is not built, and no production installer uses this path (the
    cookless installer mirrors the cache and rebinds through publish_base_identity). Rather
    than commit a manifest that would be rejected as unbound, it refuses when either side
    carries a cache directory.
    """
    for root, label in ((content_root, "installed Content root"),
                        (game_root / "Mattekar" / "Content", "Base release source")):
        for tier in BASE_TIERS:
            if os.path.lexists(tier.installed_cache_directory(root)):
                raise ProductionPackError(
                    f"{label} carries a shipped {tier.DIRECTORY_NAME} tier; publish_base_release "
                    "does not transact it -- install through the cookless installer instead")
    with _exclusive_base_lock(content_root):
        transaction = content_root / "Mattekar" / "Rendition" / ".BaseTransaction"
        _recover_base_transaction(content_root, transaction)
        stage = transaction / "New"
        stage_paks = stage / "Paks"
        stage_base = stage / "Base"
        stage_paks.mkdir(parents=True)
        source_paks = game_root / "Mattekar" / "Content" / "Paks"
        for name in BASE_CONTAINER_FILES:
            source = source_paks / name
            _require_ordinary_file(source, source_paks, "Base release source")
            shutil.copy2(source, stage_paks / name)
        content_id = publish_base_identity(
            source_root=source_root, installed_paks=stage_paks,
            destination_root=stage_base, _lock_held=True)
        if validated_base_content_id(stage_base) != content_id:
            raise ProductionPackError("staged Base release identity failed validation")

        rows = []
        targets = _base_release_targets(content_root)
        for parent in {target.parent for target, _relative in targets}:
            if not parent.exists():
                parent.mkdir()
            _require_ordinary_directory(parent, content_root, "Base release target root")
        for target, relative in targets:
            backup_relative = Path("Previous") / relative
            try:
                target.lstat()
                had_previous = True
            except FileNotFoundError:
                had_previous = False
            size = 0
            digest = b"\0" * 32
            if had_previous:
                _require_ordinary_file(target, content_root, "installed Base target")
                destination = transaction / backup_relative
                destination.parent.mkdir(parents=True, exist_ok=True)
                shutil.copy2(target, destination)
                entry = _entry(destination, destination.name)
                size, digest = entry.bytes, entry.sha256
            rows.append({
                "target": relative.as_posix(), "backup": backup_relative.as_posix(),
                "had_previous": had_previous, "bytes": size, "sha256": digest.hex(),
            })
        _publish_bytes(transaction / "journal.json", strict_json.canonical_bytes({
            "schema": "mattekar.base-install-transaction.v1", "files": rows,
        }, label="Base transaction journal"))
        try:
            for target, relative in targets:
                source = stage / relative
                target.parent.mkdir(parents=True, exist_ok=True)
                temporary = target.with_name(f".{target.name}.{uuid.uuid4().hex}.install")
                shutil.copy2(source, temporary)
                activation._replace_write_through(temporary, target)
            if _validate_installed_base_release(content_root) != content_id:
                raise ProductionPackError("committed Base release failed validation")
            _publish_bytes(transaction / "committed", b"complete\n")
        except Exception:
            _recover_base_transaction(content_root, transaction)
            raise
        shutil.rmtree(transaction)
        return content_id


def runtime_loose_names(loose_root: Path) -> tuple[str, ...]:
    """What a Local set takes from this loose root: RUNTIME_LOOSE_FILES, and for a further game data folder the
    archives of the default folder that its own share records with (shared_archives_v1)."""
    return tuple(sorted((*RUNTIME_LOOSE_FILES, *shared_archives.shared_names(loose_root))))


def require_runtime_loose_files(loose_root: Path) -> None:
    """Preflight the shared runtime loose set before Local-set assembly.

    assemble_local_candidate packs every RUNTIME_LOOSE_FILES entry, so all of them -- including
    both generated runtime archives -- must exist in loose_root before any installer (static P1 or
    skeletal) assembles a Local candidate. This raises one aggregate, actionable error instead of
    failing deep inside the assembler on the first missing file.
    """
    missing = [name for name in RUNTIME_LOOSE_FILES if not (loose_root / name).is_file()]
    if missing:
        raise ProductionPackError(
            "runtime loose artifacts are unavailable before Local-set assembly: "
            + ", ".join(missing))


def assemble_local_candidate(*, catalog_path: Path, loose_root: Path, work_root: Path,
                             built_against_base_content_id: bytes | str,
                             corpus: bytes, commit_generation: int,
                             sealed_inodes_out: dict[str, tuple[int, bytes, int, int]] | None = None) -> LocalCandidate:
    # Local is permanently zero-container: DAT-derived Classic presentation is the loose corpus.
    containers: tuple[artifact.ArtifactEntry, ...] = ()
    loose_names = runtime_loose_names(loose_root)
    loose_sources = tuple(loose_root / name for name in loose_names)

    def hash_loose(pair: tuple[str, Path]) -> tuple[artifact.ArtifactEntry, tuple[int, bytes, int, int] | None]:
        name, path = pair
        relative = f"AcAssets/{name}"
        if sealed_inodes_out is None:
            return _entry(path, relative), None
        was_sealed = activation.seal_loose_source(path)
        before = path.stat() if was_sealed else None
        entry = _entry(path, relative)
        trusted = None
        if was_sealed and before is not None:
            after = path.stat()
            if (after.st_dev == before.st_dev and after.st_ino == before.st_ino
                    and after.st_size == before.st_size == entry.bytes
                    and activation.is_sealed(path)):
                trusted = (entry.bytes, entry.sha256, after.st_dev, after.st_ino)
        return entry, trusted

    # Hashed on a thread pool: the loose corpora are a few GiB, one file over a gigabyte.
    # When sealed_inodes_out is provided, each loose source is sealed before hashing so activation
    # can confirm its hardlinked inode and avoid hashing the same sealed bytes a second time.
    hashed = list(tier_files.thread_map(hash_loose, zip(loose_names, loose_sources)))
    loose = tuple(entry for entry, _trusted in hashed)
    if sealed_inodes_out is not None:
        for entry, trusted in hashed:
            if trusted is not None:
                sealed_inodes_out[entry.relative_name] = trusted
    table = artifact.ArtifactTable(catalog.PackRole.LOCAL, containers, loose)
    catalog_bytes = catalog_path.read_bytes()
    pack = envelope.PackEnvelope.create(
        pack_id=PACK_ID,
        role=catalog.PackRole.LOCAL,
        producer_id=PRODUCER_ID,
        producer_version=PRODUCER_VERSION,
        content_contract_min=CONTENT_CONTRACT_REVISION,
        content_contract_max=CONTENT_CONTRACT_REVISION,
        catalog_bytes=catalog_bytes,
        artifact_table_sha256=table.table_hash(),
        provenance=envelope.catalog_provenance(catalog_bytes),
    )
    work_root.mkdir(parents=True, exist_ok=True)
    envelope_path = work_root / install_record.ENVELOPE_NAME
    envelope_path.write_bytes(pack.canonical_json())
    record = install_record.InstallRecord.create(
        state=install_record.InstallState.COMPLETE,
        accepted_contract_revision=CONTENT_CONTRACT_REVISION,
        accepted_contract_min=CONTENT_CONTRACT_REVISION,
        accepted_contract_max=CONTENT_CONTRACT_REVISION,
        built_against_base_content_id=built_against_base_content_id,
        required_capabilities=(),
        local_pack_id=PACK_ID,
        local_content_id=pack.value["pack_content_id"],
        envelope=_entry(envelope_path, install_record.ENVELOPE_NAME),
        catalog_slot=_entry(catalog_path, install_record.CATALOG_NAME),
        containers=containers,
        loose=loose,
        producer_id=PRODUCER_ID,
        producer_version=PRODUCER_VERSION,
        corpus_id=corpus,
        commit_generation=commit_generation,
    )
    sources = {
        install_record.ENVELOPE_NAME: envelope_path,
        install_record.CATALOG_NAME: catalog_path,
    }
    sources.update({entry.relative_name: path for entry, path in zip(loose, loose_sources)})
    return LocalCandidate(record, sources, envelope_path)
