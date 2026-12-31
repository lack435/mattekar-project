"""Prepare a COOKLESS all-family installed-set Development-package smoke.

ADR 0033 defines this accepted shape: ONE Local
set that carries all 8 runtime families' loose corpora and NO cooked pakchunk1
container trio -- the actual zero-cook player-install shape. It reuses the Phase 2
combined catalog (all 8 families) and assembles the permanent zero-container candidate,
so the install record has zero containers.

The client accepts a zero-container set without mounting a pak (the native
MattekarContentBootstrap MountSet skips the mount and publishes AcceptedCookless), and
every family's runtime route finds its corpus in the accepted set's loose table by
conventional filename -- so the existing `-Mattekar<Family>RouteProof
-Mattekar<Family>RouteExpectLocalSet` arms report `local_set=1` against this set with no
`-AcRuntime*Archive=` override. Base (pakchunk0) is still required and published from the
staged Content/Paks; only the Local pakchunk1 trio is gone.
"""

from __future__ import annotations

import argparse
import contextlib
from dataclasses import dataclass
import functools
import hashlib
import os
import shutil
import sys
import threading
import uuid
from pathlib import Path

from tools.rendition import activation_v1 as activation
from tools.rendition import catalog_v1 as catalog
from tools.rendition import classic_runtime_policy_v1 as classic_runtime_policy
from tools.rendition import biome_coverage_tier_v1 as biome_coverage
from tools.rendition import biome_family_dressing_tier_v1 as biome_family_dressing
from tools.rendition import biome_ground_fields_tier_v1 as biome_ground_fields
from tools.rendition import biome_town_wear_tier_v1 as biome_town_wear
from tools.rendition import meshrep_cache_v1 as meshrep_cache
from tools.rendition import production_pack_v1 as production
from tools.rendition import install_record_v1 as install_record, strict_json
from tools.rendition import dat_overlay_v1
from tools.rendition import dat_source_v1 as dat_source
from tools.rendition.combined_install_v1 import build_combined_catalog
from tools.rendition.cookless_export_cache_v1 import _output_stats, _python_closure_fingerprint

# All DAT-authored runtime semantics now belong to the accepted Local loose table. Kept as an empty
# compatibility surface until the final package-boundary slice removes the old staging helper.
STAGED_MANIFESTS = ()

DEFAULT_DEVELOPER_STAGE = Path("ue") / "Saved" / "StagedBuilds" / "Windows"


def _lexical_absolute(path: Path) -> Path:
    """Make an absolute path without resolving away a junction/symlink identity."""
    return Path(os.path.abspath(path))


def _ensure_ordinary_subdirectory(path: Path, trust_root: Path, label: str) -> Path:
    """Create a contained directory one ordinary component at a time."""
    path = _lexical_absolute(path)
    trust_root = _lexical_absolute(trust_root)
    if not path.is_relative_to(trust_root):
        raise production.ProductionPackError(
            f"{label} escapes its trusted root: {path}")
    production.require_ordinary_directory(trust_root, trust_root.parent, "trusted root")
    current = trust_root
    for component in path.relative_to(trust_root).parts:
        current = current / component
        try:
            current.lstat()
        except FileNotFoundError:
            current.mkdir()
        except OSError as exc:
            raise production.ProductionPackError(
                f"{label} is unavailable: {current}") from exc
        production.require_ordinary_directory(current, trust_root, label)
    return path


def _local_candidate_key(loose_root: Path) -> dict | None:
    """Base-independent lookup key for the cached Local catalog, envelope, and loose artifact rows.

    None of those depend on ``base_id``; only ``InstallRecord.built_against_base_content_id``
    does, so a Base-only release update reuses the catalog and loose rows without rebuilding or
    re-hashing. Every staged loose file is still verified against a sealed post-seal digest (or
    hashed if not sealed/identical)."""
    try:
        outputs = _output_stats(loose_root / name for name in production.runtime_loose_names(loose_root))
        if outputs is not None:
            script = Path(__file__).resolve()
            return {"python": sys.version, "outputs": outputs,
                    "recipe": _python_closure_fingerprint(script, root=script.parents[2])}
    except (OSError, ValueError):
        pass
    return None


def _rebind_candidate_record(record: install_record.InstallRecord, base_id: str,
                             generation: int) -> install_record.InstallRecord:
    if (record.value["built_against_base_content_id"] == base_id
            and record.value["commit_generation"] == generation):
        return record
    return install_record.InstallRecord.create(
        state=install_record.InstallState.COMPLETE,
        accepted_contract_revision=record.value["accepted_contract_revision"],
        accepted_contract_min=record.value["accepted_contract_min"],
        accepted_contract_max=record.value["accepted_contract_max"],
        built_against_base_content_id=base_id,
        required_capabilities=tuple(record.value["required_capabilities"]),
        local_pack_id=record.value["local_pack_id"],
        local_content_id=record.value["local_content_id"],
        envelope=record.envelope,
        catalog_slot=record.catalog,
        containers=record.containers,
        loose=record.loose,
        producer_id=record.value["producer_id"],
        producer_version=record.value["producer_version"],
        corpus_id=bytes.fromhex(record.value["corpus_id"]),
        commit_generation=generation,
    )


def _load_local_candidate(receipt: Path, key: dict, loose_root: Path, base_id: str,
                          generation: int) -> production.LocalCandidate | None:
    try:
        with receipt.open("rb") as handle:
            model = strict_json.loads(handle.read(strict_json.MAX_RECORD_BYTES + 1))
        if not isinstance(model, dict) or model.get("inputs") != key:
            return None
        record = install_record.parse(strict_json.canonical_bytes(model["record"]))
        loose = {f"AcAssets/{name}": loose_root / name for name in production.runtime_loose_names(loose_root)}
        if (record.state != install_record.InstallState.COMPLETE or record.containers
                or set(loose) != {entry.relative_name for entry in record.loose}):
            return None
        envelope_path = receipt.parent / install_record.ENVELOPE_NAME
        catalog_path = receipt.parent / install_record.CATALOG_NAME
        if not envelope_path.is_file() or not catalog_path.is_file():
            return None
        rebound = _rebind_candidate_record(record, base_id, generation)
        sources = {install_record.ENVELOPE_NAME: envelope_path, install_record.CATALOG_NAME: catalog_path, **loose}
        return production.LocalCandidate(rebound, sources, envelope_path)
    except (OSError, ValueError, KeyError):
        return None


def _receipt_content_id(receipt: Path, key: dict) -> str | None:
    """The Local content id the candidate receipt records for exactly these inputs, or None."""
    try:
        with receipt.open("rb") as handle:
            model = strict_json.loads(handle.read(strict_json.MAX_RECORD_BYTES + 1))
        if not isinstance(model, dict) or model.get("inputs") != key:
            return None
        record = install_record.parse(strict_json.canonical_bytes(model["record"]))
        if record.state != install_record.InstallState.COMPLETE:
            return None
        return record.value["local_content_id"]
    except (OSError, ValueError, KeyError):
        return None


def load_expected_loose_digests(cache_root: Path, *,
                                previous_local_root: Path | None = None,
                                active_local_root: Path | None = None,
                                source_key: str | None = None,
                                ) -> dict[Path, tuple[int, bytes, int | None, int | None]]:
    """Known ``loose_path -> (bytes, sha256, trusted_dev, trusted_ino)`` for cached loose corpora.

    Used by the export phase to catch a replaced, unsealed, or corrupted cache file (even one
    whose size and mtime were forged) and rebuild only the affected step. ``trusted_dev/ino`` are
    populated only when confirmed from a sealed active Local set."""
    loose_root = cache_root / "AcAssets"
    expected: dict[Path, tuple[int, bytes, int | None, int | None]] = {}
    for candidate_root in (previous_local_root, active_local_root):
        if candidate_root is None:
            continue
        trusted = activation.load_trusted_sealed_loose(candidate_root, source_key)
        for relative, (size, digest, dev, ino) in trusted.items():
            if relative.startswith("AcAssets/"):
                path = loose_root / relative.removeprefix("AcAssets/")
                expected.setdefault(path, (size, digest, dev, ino))
    receipt = cache_root / "local-work" / "local-candidate-v1.json"
    try:
        with receipt.open("rb") as handle:
            model = strict_json.loads(handle.read(strict_json.MAX_RECORD_BYTES + 1))
        if isinstance(model, dict) and isinstance(model.get("record"), dict):
            record = install_record.parse(strict_json.canonical_bytes(model["record"]))
            for entry in record.loose:
                if entry.relative_name.startswith("AcAssets/"):
                    path = loose_root / entry.relative_name.removeprefix("AcAssets/")
                    expected.setdefault(path, (entry.bytes, entry.sha256, None, None))
    except (OSError, ValueError, KeyError):
        pass
    return expected


_INSTALL_COPY_EXCLUDED_PREFIXES = (
    "mattekar/content/acassets/",
    "mattekar/content/mattekar/rendition/local",
    "mattekar/content/mattekar/rendition/meshrepcache/",
    "mattekar/content/mattekar/rendition/biomecoverage/",
    "mattekar/content/mattekar/rendition/biomefamilydressing/",
    "mattekar/content/mattekar/rendition/biomegroundfields/",
    "mattekar/content/mattekar/rendition/biometownwear/",
    "mattekar/content/mattekar/rendition/worldsets/",
)
_INSTALL_COPY_EXCLUDED_FILES = {
    "mattekar/content/mattekar/rendition/install.lock",
    *(f"mattekar/content/paks/{name.lower()}" for name in production.LOCAL_CONTAINER_FILES),
}


@dataclass(frozen=True)
class BaseGameInstall:
    copied: int
    kept: int
    current_tiers: tuple = ()


_SHIPPED_TIERS = (
    (meshrep_cache, "meshrep cache", meshrep_cache.MeshRepCacheError),
    (biome_coverage, "biome coverage tier", biome_coverage.BiomeCoverageTierError),
    (biome_family_dressing, "biome family dressing tier",
     biome_family_dressing.BiomeFamilyDressingTierError),
    (biome_ground_fields, "biome ground fields tier",
     biome_ground_fields.BiomeGroundFieldsTierError),
    (biome_town_wear, "biome town wear tier", biome_town_wear.BiomeTownWearTierError),
)


def installed_tier_matches_bundle(tier, game_source: Path, install_root: Path) -> bool:
    """Whether the installed tier already holds exactly the files the bundle's Base binds."""
    shipped = (game_source / "Mattekar" / "Content" / "Mattekar" / "Rendition" / "Base"
               / tier.SIDECAR_NAME)
    installed = tier.installed_cache_directory(install_root / "Mattekar" / "Content")
    if not shipped.is_file() or not os.path.lexists(installed):
        return False
    try:
        tier.validate_directory(installed, tier.parse(shipped.read_bytes()))
    except (OSError, ValueError):
        return False
    return True


def base_snapshot(stage: Path) -> dict[str, str]:
    """Name -> SHA-256 of every file in the installed Base metadata directory."""
    base = stage / "Mattekar" / "Content" / "Mattekar" / "Rendition" / "Base"
    return {path.relative_to(base).as_posix(): hashlib.sha256(path.read_bytes()).hexdigest()
            for path in sorted(base.rglob("*")) if path.is_file()}


def install_base_game(game_source: Path, install_root: Path) -> BaseGameInstall:
    """Copy the shipped Base game without importing any generated Local state."""
    game_source = game_source.resolve()
    install_root = install_root.resolve()
    if game_source == install_root or install_root.is_relative_to(game_source):
        raise ValueError("install root must not be the source game directory or one of its children")
    if not any((game_source / name).is_file() for name in ("Mattekar.exe", "AC.exe")):
        raise FileNotFoundError(f"Base game payload missing under {game_source}")

    copied = kept = 0
    for source in game_source.rglob("*"):
        if not source.is_file():
            continue
        relative = source.relative_to(game_source)
        key = relative.as_posix().lower()
        if key in _INSTALL_COPY_EXCLUDED_FILES or any(
                key.startswith(prefix) for prefix in _INSTALL_COPY_EXCLUDED_PREFIXES):
            continue
        destination = install_root / relative
        destination.parent.mkdir(parents=True, exist_ok=True)
        if destination.is_file():
            source_stat = source.stat()
            destination_stat = destination.stat()
            if (destination_stat.st_size == source_stat.st_size
                    and destination_stat.st_mtime_ns == source_stat.st_mtime_ns):
                kept += 1
                continue
        try:
            shutil.copy2(source, destination)
        except OSError as exc:
            raise OSError(f"cannot copy Base game file {source} -> {destination}: {exc}") from exc
        copied += 1
    current_tiers = []
    for tier, label, error in _SHIPPED_TIERS:
        staging = tier.staging_directory(install_root / "Mattekar" / "Content")
        try:
            if installed_tier_matches_bundle(tier, game_source, install_root):
                if os.path.lexists(staging):
                    shutil.rmtree(staging)
                current_tiers.append(tier)
                continue
            mirrored = tier.mirror(
                tier.installed_cache_directory(game_source / "Mattekar" / "Content"), staging)
        except error as exc:
            raise OSError(f"cannot mirror the shipped {label}: {exc}") from exc
        copied += mirrored.copied
        kept += mirrored.kept
    return BaseGameInstall(copied, kept, tuple(current_tiers))


def scope_runtime_base(authored: Path, fallback: Path, shared_cache: Path | None) -> Path:
    """Write the scoped runtime Base metadata; it is rebuilt every run. A cached copy this account
    may not write (left by an elevated or other-account run, #8985) is moved aside, or else the
    version's own Saved folder is used."""
    scoped_base = shared_cache / "scoped-base" if shared_cache is not None else fallback
    if shared_cache is not None:
        dat_source.sweep_set_aside(shared_cache)
    try:
        classic_runtime_policy.scope_runtime_base(authored, scoped_base)
        return scoped_base
    except PermissionError as exc:
        if scoped_base == fallback:
            raise
        print(f"[cookless] {scoped_base} cannot be written ({exc}); writing a fresh copy", flush=True)
    if dat_source.set_aside(scoped_base):
        try:
            classic_runtime_policy.scope_runtime_base(authored, scoped_base)
            return scoped_base
        except PermissionError as exc:
            print(f"[cookless] {scoped_base} still cannot be written ({exc}); using {fallback}", flush=True)
    classic_runtime_policy.scope_runtime_base(authored, fallback)
    return fallback


def _usable_work_directory(work: Path, cache_root: Path) -> Path:
    """The Local assembly work area: work itself, unless this account cannot rewrite it (left by an
    elevated run, #9055). It is then moved aside, or a fresh folder beside it is used; a later run
    removes either leftover. Its files are rebuilt each run, so nothing is lost."""
    dat_source.sweep_set_aside(cache_root)
    for leftover in cache_root.glob("local-work-*"):
        shutil.rmtree(leftover, ignore_errors=True)
    try:
        if work.is_dir():
            dat_source.require_writable_directory(work)
            for child in work.iterdir():
                if child.is_file():
                    os.close(os.open(child, os.O_RDWR | getattr(os, "O_BINARY", 0)))
        return work
    except OSError as error:
        print(f"[cookless] {work} cannot be rewritten ({error}); using a fresh work folder", flush=True)
    if dat_source.set_aside(work):
        work.mkdir(parents=True, exist_ok=True)
        return work
    return dat_source.new_unique_directory(cache_root, "local-work-")


_CATALOG_READ_LOCK = threading.RLock()


@contextlib.contextmanager
def _catalog_read_once():
    """Parse each distinct catalog once while a Local set is prepared (issue #8044).

    Building, assembling, enveloping and activating the set each parse the same catalog, a second a time.
    The last parse is remembered by its exact bytes, so a file changed or damaged meanwhile is parsed
    again, and a rejected catalog is not remembered. catalog_v2 does this itself. Here it stays out of
    catalog_v1, which the water and biome export steps import: a change there makes every player's next
    update run those steps again."""
    with _CATALOG_READ_LOCK:  # overlapping calls would restore the parser out of order
        parse = catalog.parse_mtrd
        catalog.parse_mtrd = functools.lru_cache(maxsize=1)(parse)
        try:
            yield
        finally:
            catalog.parse_mtrd = parse


@_catalog_read_once()
def _prepare_local_set(repo: Path, content_root: Path, base_id: str,
                       cache_root: Path | None = None, source_key: str | None = None, *,
                       previous_local_root: Path | None = None,
                       verify_local: bool = False) -> str:
    """Activate a zero-container Local set against an already-installed Base. ``cache_root``
    (the ADR 0047 cache folder) holds the loose export corpora and the assembly work area instead of the
    toolchain's ue tree.

    ``previous_local_root`` names the previously installed version's Local root on an update:
    loose files hardlinked to the exact sealed file validated in that previous set skip
    re-hashing. ``verify_local`` (Setup repair) disables both reuse shortcuts and hashes every
    loose file post-seal (once)."""
    staged_paks = content_root / "Paks"
    work = (_usable_work_directory(cache_root / "local-work", cache_root) if cache_root is not None
            else repo / "ue" / "Saved" / "Rendition" / "CCooklessRouteInstall")
    loose_root = (cache_root / "AcAssets" if cache_root is not None
                  else repo / "ue" / "Content" / "AcAssets")
    production.require_runtime_loose_files(loose_root)
    local_root = content_root / "Mattekar" / "Rendition" / "Local"
    if source_key is not None:
        slot_key = dat_source.require_slot_key(source_key)
        # The slot has its own activation lock, below the shared Local boundary.
        local_root = activation.resolve_local_root(local_root, create=True) / slot_key
    else:
        slot_key = None
    receipt = work / "local-candidate-v1.json"
    key = _local_candidate_key(loose_root) if cache_root is not None else None
    # An unchanged source whose slot is already active (a second server overlay of the same DATs,
    # a re-run Setup): reuse the active set after a cheap check instead of assembling and
    # activating, each of which hashes every loose file (issue #8016). Repair (--verify-local)
    # bypasses this shortcut to re-verify every loose file post-seal.
    def before_reuse():
        # Under the slot's lock, as activation checks before a commit: Base publication takes
        # another lock, so a Base replaced since base_id was read fails here as it does there.
        if production.validated_base_content_id(content_root / "Mattekar" / "Rendition" / "Base") != base_id:
            raise production.ProductionPackError(
                "the installed Base identity changed while the Local set was being assembled; "
                "re-run the installer")
        production.retire_fixed_local_containers(staged_paks)

    if not verify_local and key is not None and (content_id := _receipt_content_id(receipt, key)) is not None:
        reused = activation.reuse_unchanged_active(
            local_root, content_id, base_id,
            {f"AcAssets/{name}": loose_root / name for name in production.runtime_loose_names(loose_root)},
            before_return=before_reuse)
        if reused is not None:
            print("[cookless] the active Local set is current for this source; reused it", flush=True)
            return reused.content_id
    recovery = activation.recover(local_root)
    if recovery.outcome == activation.RecoveryOutcome.REPAIR_REQUIRED and slot_key is not None:
        # Everything in a slot is made again from the cache: a damaged one must not stop every later run.
        print(f"[cookless] the installed Local set is rebuilt: {recovery.diagnostic}", flush=True)
        activation.reset_repair_required(local_root)
        recovery = activation.recover(local_root)
    if recovery.outcome == activation.RecoveryOutcome.REPAIR_REQUIRED:
        raise production.ProductionPackError(recovery.diagnostic)
    # Activation requires a fresh generation even for identical content; it then
    # returns the existing active set without committing an unnecessary update.
    if recovery.active is not None and recovery.active.commit_generation == 0xFFFFFFFFFFFFFFFF:
        raise production.ProductionPackError("Local commit generation is exhausted")
    generation = recovery.active.commit_generation + 1 if recovery.active is not None else 1

    def activate(candidate: production.LocalCandidate, *,
                 trusted_sealed: dict[str, tuple[int, bytes, int, int]] | None = None) -> str:
        # Base publication and Local activation take separate locks. Confirm the
        # release Base is still the same before committing either candidate.
        installed = production.validated_base_content_id(content_root / "Mattekar" / "Rendition" / "Base")
        if installed != base_id:
            raise production.ProductionPackError(
                "the installed Base identity changed while the Local set was being assembled; "
                "re-run the installer")
        kwargs = {
            "before_pointer_commit": lambda: production.retire_fixed_local_containers(staged_paks),
            "rebind_base_content_id": base_id,
            "hardlink_loose": cache_root is not None,
        }
        if trusted_sealed:
            kwargs["trusted_sealed"] = trusted_sealed
        result = activation.activate(
            local_root, candidate.install, candidate.sources, **kwargs)
        return result.active.content_id

    trusted_from_previous = (
        activation.load_trusted_sealed_loose(previous_local_root, slot_key)
        if not verify_local and cache_root is not None and previous_local_root is not None
        else {})
    # Take the cached-candidate shortcut for a new version's empty Local root (or Base-rebound
    # update). Repairs (--verify-local) assemble a fresh candidate and hash every file once.
    if not verify_local and recovery.active is None and key is not None:
        cached = _load_local_candidate(receipt, key, loose_root, base_id, generation)
        if cached is not None:
            try:
                content_id = activate(cached, trusted_sealed=trusted_from_previous)
            except activation.CandidateMismatch:
                pass
            else:
                print("[cookless] reused and verified the cached Local candidate", flush=True)
                return content_id

    # The catalog describes the loose set: the Restored Environment bundle is read from its
    # biome species bindings. Seal loose cache files before hashing so activation does not hash
    # the same sealed bytes a second time.
    catalog_path = build_combined_catalog(work / install_record.CATALOG_NAME, loose_root)
    fresh_trusted: dict[str, tuple[int, bytes, int, int]] | None = {} if cache_root is not None else None
    candidate = production.assemble_local_candidate(
        catalog_path=catalog_path,
        loose_root=loose_root,
        work_root=work,
        built_against_base_content_id=base_id,
        corpus=hashlib.sha256(catalog_path.read_bytes()).digest(),
        commit_generation=generation,
        sealed_inodes_out=fresh_trusted,
    )

    content_id = activate(candidate, trusted_sealed=fresh_trusted)
    if key is not None:
        try:
            strict_json.publish(receipt, {"inputs": key, "record": candidate.install.value}, label="Local candidate cache")
        except (OSError, ValueError):
            pass
    return content_id


def prepare_content_root(repo: Path, content_root: Path, base_source: Path | None = None,
                         meshrep_cache_source: Path | None = None,
                         biome_coverage_source: Path | None = None,
                         biome_family_dressing_source: Path | None = None,
                         biome_ground_fields_source: Path | None = None,
                         biome_town_wear_source: Path | None = None,
                         cache_root: Path | None = None) -> str:
    """Publish the Base identity into content_root and activate the Local set against it.

    ``meshrep_cache_source`` (issue #1182) is a staged shipped meshrep cache directory (or a path
    that does not exist, meaning the install carries none); publish_base_identity swaps it into
    place and binds it in the same transaction as the Base sidecars. None leaves whatever cache
    directory is already installed as it is, bound if present."""
    content_root = content_root.resolve()
    staged_paks = content_root / "Paks"
    # base_source lets the caller publish a Base variant it generated (zero-cook world-art A2b-2a passes
    # a Base regenerated with the runtime-CHARACTERS scope), instead of the checked-in production source.
    # publish_base_identity computes base_content_id from this source and the Local set binds to it, so
    # the scoped policy and the Local set stay hash-consistent.
    source_base = base_source if base_source is not None else (
        repo / "ue" / "Content" / "Mattekar" / "Rendition" / "Base")
    base_id = production.publish_base_identity(
        source_root=source_base,
        installed_paks=staged_paks,
        destination_root=content_root / "Mattekar" / "Rendition" / "Base",
        meshrep_cache_source=meshrep_cache_source,
        biome_coverage_source=biome_coverage_source,
        biome_family_dressing_source=biome_family_dressing_source,
        biome_ground_fields_source=biome_ground_fields_source,
        biome_town_wear_source=biome_town_wear_source,
    )
    if cache_root is None:
        return _prepare_local_set(repo, content_root, base_id)
    return _prepare_local_set(repo, content_root, base_id, cache_root=cache_root)


def activate_in_place(repo: Path, content_root: Path, scoped_base: Path,
                       cache_root: Path | None = None, *, source_record: dict | None = None,
                       make_default: bool = True,
                       previous_local_root: Path | None = None,
                       verify_local: bool = False) -> str:
    """ADR 0047 in-place install: activate the Local set against the Base the release installed,
    without publishing a new one.

    The release's Base must already be the scoped runtime Base
    (classic_runtime_policy_v1.scope_runtime_base). Its source sidecars are compared with
    ``scoped_base`` before anything is touched, so a mismatch fails with nothing changed, and an
    unchanged Base is never replaced -- files a release installed stay the very files installed
    (versions share them through hardlinks). The release's tiers and containers are proven by
    the release manifest and the in-place base phase, not re-bound here."""
    from tools.rendition import authority_v1 as authority
    from tools.rendition import base_manifest_v1 as base_manifest
    from tools.rendition import representation_plan_v1 as representation

    content_root = content_root.resolve()
    base_root = content_root / "Mattekar" / "Rendition" / "Base"
    for name in (base_manifest.CATALOG_NAME, authority.SIDECAR_NAME, representation.SIDECAR_NAME):
        installed, scoped = base_root / name, Path(scoped_base) / name
        if not installed.is_file() or installed.read_bytes() != scoped.read_bytes():
            raise production.ProductionPackError(
                f"the installed release's Base is not the scoped runtime Base ({name} differs); "
                "rebuild the bundle with make_product_bundle")
    base_id = production.validated_base_content_id(base_root)
    extra_kwargs = {}
    if previous_local_root is not None:
        extra_kwargs["previous_local_root"] = previous_local_root
    if verify_local:
        extra_kwargs["verify_local"] = True
    if source_record is not None:
        content_id = _prepare_local_set(
            repo, content_root, base_id, cache_root, source_record["key"], **extra_kwargs)
        local_root = base_root.parent / "Local"
        dat_overlay_v1.write_prepared_records(local_root / source_record["key"], source_record)
        dat_source.register_slot(local_root, source_record, make_default=make_default)
        return content_id
    if cache_root is None:
        return _prepare_local_set(repo, content_root, base_id, **extra_kwargs)
    return _prepare_local_set(repo, content_root, base_id, cache_root=cache_root, **extra_kwargs)


def stage_runtime_manifests(repo: Path, content_root: Path) -> None:
    # Compatibility no-op: cookless runtime manifests are accepted Local loose artifacts.
    if not STAGED_MANIFESTS:
        return
    source_dir = repo / "ue" / "Content" / "AcAssets" / "manifests"
    dest_dir = _ensure_ordinary_subdirectory(
        content_root / "AcAssets" / "manifests", content_root,
        "cookless runtime manifest directory")
    for name in STAGED_MANIFESTS:
        source = source_dir / name
        if not source.is_file():
            raise production.ProductionPackError(
                f"required cookless runtime manifest missing: {source} "
                f"(run the cookless export -- e.g. datpipe export-ambient -- before staging)")
        destination = dest_dir / name
        temporary = dest_dir / f".{name}.{uuid.uuid4().hex}.tmp"
        try:
            # Never copy through an existing destination entry: it could be a file
            # symlink/reparse point. Publish a new ordinary file from the already-checked
            # directory and atomically replace the entry itself.
            shutil.copy2(source, temporary)
            production.require_ordinary_file(
                temporary, dest_dir, "staged cookless runtime manifest")
            temporary.replace(destination)
        finally:
            temporary.unlink(missing_ok=True)


def refresh_stage_runtime(repo: Path, stage: Path) -> bool:
    """Copy the freshly built Development binary into a Development stage; return whether it did.

    A Shipping stage keeps the runtime its own BuildCookRun staged: achost prefers
    Mattekar.exe, so a Development binary copied beside the Shipping one would be what the
    player bundle actually runs."""
    staged_binaries = stage / "Mattekar" / "Binaries" / "Win64"
    if not staged_binaries.is_dir():
        raise production.ProductionPackError(f"staged root is missing: {staged_binaries}")
    staged_exe = staged_binaries / "Mattekar.exe"
    if (staged_binaries / "Mattekar-Win64-Shipping.exe").is_file() and not staged_exe.exists():
        return False
    built_exe = repo / "ue" / "Binaries" / "Win64" / "Mattekar.exe"
    if not built_exe.is_file():
        raise production.ProductionPackError(f"Development game binary is missing: {built_exe}")
    shutil.copy2(built_exe, staged_exe)
    return True


def prepare(repo: Path, stage: Path, base_source: Path | None = None) -> str:
    stage = stage.resolve()
    refresh_stage_runtime(repo, stage)
    content_root = stage / "Mattekar" / "Content"
    # The cook stages no loose Rendition payload, so the shipped meshrep cache (issue #1182) is
    # mirrored from the project tree into a staging sibling here; publish_base_identity swaps it
    # into place and binds it together with the Base sidecars. An absent project cache leaves the
    # stage without one (the runtime then generates locally as before).
    try:
        mirrored = meshrep_cache.stage(repo, content_root)
    except meshrep_cache.MeshRepCacheError as exc:
        raise production.ProductionPackError(f"meshrep cache staging failed: {exc}") from exc
    print(f"meshrep cache staged: {mirrored.copied} copied, {mirrored.kept} kept, "
          f"{mirrored.removed} removed")
    # The shipped biome coverage tier (issue #1295) follows the same staging-sibling swap.
    try:
        coverage = biome_coverage.stage(repo, content_root)
    except biome_coverage.BiomeCoverageTierError as exc:
        raise production.ProductionPackError(f"biome coverage staging failed: {exc}") from exc
    print(f"biome coverage staged: {coverage.copied} copied, {coverage.kept} kept, "
          f"{coverage.removed} removed")
    try:
        dressing = biome_family_dressing.stage(repo, content_root)
    except biome_family_dressing.BiomeFamilyDressingTierError as exc:
        raise production.ProductionPackError(
            f"biome family dressing staging failed: {exc}") from exc
    print(f"biome family dressing staged: {dressing.copied} copied, {dressing.kept} kept, "
          f"{dressing.removed} removed")
    try:
        ground_fields = biome_ground_fields.stage(repo, content_root)
    except biome_ground_fields.BiomeGroundFieldsTierError as exc:
        raise production.ProductionPackError(
            f"biome ground fields staging failed: {exc}") from exc
    print(f"biome ground fields staged: {ground_fields.copied} copied, {ground_fields.kept} kept, "
          f"{ground_fields.removed} removed")
    try:
        town_wear = biome_town_wear.stage(repo, content_root)
    except biome_town_wear.BiomeTownWearTierError as exc:
        raise production.ProductionPackError(f"biome town wear staging failed: {exc}") from exc
    print(f"biome town wear staged: {town_wear.copied} copied, {town_wear.kept} kept, "
          f"{town_wear.removed} removed")
    content_id = prepare_content_root(
        repo, content_root, base_source,
        meshrep_cache_source=meshrep_cache.staging_directory(content_root),
        biome_coverage_source=biome_coverage.staging_directory(content_root),
        biome_family_dressing_source=biome_family_dressing.staging_directory(content_root),
        biome_ground_fields_source=biome_ground_fields.staging_directory(content_root),
        biome_town_wear_source=biome_town_wear.staging_directory(content_root))
    return content_id


def reconcile_editor_local_set(repo: Path, content_root: Path | None = None) -> str:
    """Reassemble the editor Local set from the freshly exported loose corpora, bound to the
    CHECKED-IN Base identity -- no cook, no cooked pak.

    This is the nightly's reconcile step (docs/asset-pipeline.md): the base content id comes from the
    git-tracked Base sidecars (``validated_base_content_id`` reads only the sidecars, never a cooked
    container) and the corpora come from the DAT+datpipe content fingerprint, so every machine that
    runs the nightly converges to identical editor content for the same commit + DATs. A machine that
    only generated, say, scenery while iterating that day is reconciled back to the full set overnight.
    The cooked Base pak is intentionally not required: the editor renders authored assets from
    ``/Game``, and the native bootstrap treats a missing or renamed cooked Base container as a warning
    under ``GIsEditor``. Only the generated ``Rendition/Local`` tree is written; the checked-in Base is
    read, never rewritten."""
    repo = repo.resolve()
    content_root = (content_root.resolve() if content_root is not None
                    else (repo / "ue" / "Content").resolve())
    base_root = content_root / "Mattekar" / "Rendition" / "Base"
    base_id = production.validated_base_content_id(base_root)
    # A RECOVERABLE set is left for activation to supersede transactionally: _prepare_local_set publishes
    # through activation.activate, which holds the exclusive install lock and fails cleanly -- before
    # copying any bytes -- if a live editor holds the runtime lease, so a reconcile can never delete or
    # corrupt a Local set out from under a running editor. It reassembles from the CURRENT corpora, so a
    # changed export lands as a new generation and an unchanged one is an idempotent no-op. Only an
    # UNRECOVERABLE set is retired first, so a corrupt root cannot wedge every reconcile.
    _retire_unrecoverable_local_set(content_root / "Mattekar" / "Rendition" / "Local")
    return _prepare_local_set(repo, content_root, base_id)


def _retire_unrecoverable_local_set(local_root: Path) -> None:
    """Retire a Local set ONLY when it is unrecoverable, so a corrupt root cannot wedge every reconcile.

    ``next_generation`` (via ``_prepare_local_set``) raises on a REPAIR_REQUIRED root -- both the active
    pointer and its backup invalid -- so without this a malformed set would fail the nightly forever,
    never rebuilding. This delegates to ``activation.reset_repair_required``, which re-checks recovery
    and clears the set in ONE lock-held step (the deletion happens while holding ``install.lock``, so
    another publisher never observes a half-deleted root, and the lock file itself is preserved). A
    recoverable set is left for activation to supersede; a set another process holds raises
    ``ActivationError`` and is left untouched."""
    if not local_root.exists():
        return
    try:
        activation.reset_repair_required(local_root)
    except activation.ActivationError:
        return


def main() -> int:
    parser = argparse.ArgumentParser()
    destination = parser.add_mutually_exclusive_group(required=True)
    destination.add_argument("--stage", type=Path)
    destination.add_argument("--project-content", type=Path)
    parser.add_argument("--repo", type=Path, default=Path(__file__).resolve().parents[2])
    args = parser.parse_args()
    content_id = (prepare(args.repo.resolve(), args.stage)
                  if args.stage is not None else
                  prepare_content_root(args.repo.resolve(), args.project_content.resolve()))
    print(f"Phase 3 cookless all-family installed-set prepared content={content_id}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
