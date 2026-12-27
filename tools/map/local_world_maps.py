"""Build optional local map packs after Setup stages the signed maps."""

from __future__ import annotations

import argparse
import hashlib
import os
import shutil
import subprocess
import sys
import tempfile
import time
import uuid
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[2]))

from tools.map import map_pack  # noqa: E402
from tools.rendition import active_record_v1, activation_v1, dat_snapshot_v1, dat_source_v1  # noqa: E402
from tools.rendition import cookless_content_pack_v1 as cookless  # noqa: E402
from tools.rendition import step_equivalence_v1 as step_equivalence  # noqa: E402
from tools.rendition import strict_json  # noqa: E402

PACK = "mattekar.acmap"
IDENTITY = "mattekar.identity.json"
LOCAL_MAP_SCHEMA = "mattekar.local-world-map.v1"
RETAIL_ITERATIONS = "2072-982-994"
FOOTPRINTS = "building_footprints.bin"
EXPORTED = tuple(name for _, name, _, _ in map_pack.COMPONENTS if name != FOOTPRINTS)
TERRAIN = {"terrain_world.bin", "terrain_control.bin"}
MAP_ARTIFACTS = {f"AcAssets/{name}" for name in EXPORTED}


def _read_record(path: Path, maximum: int = 4096) -> dict:
    with path.open("rb") as stream:
        record = strict_json.loads(stream.read(maximum + 1), max_bytes=maximum)
    if not isinstance(record, dict):
        raise ValueError(f"{path.name} must be a JSON object")
    return record


def _digest(path: Path) -> str:
    with path.open("rb") as stream:
        return hashlib.file_digest(stream, "sha256").hexdigest()


def _identity_digest(identity: Path, inputs: dict[str, str]) -> str:
    # The canonical map identity uses fractional values, unlike the Local pointer records.
    document = map_pack._load_json(identity, "map identity")
    exports = {row["filename"]: row["sha256"] for row in document["source_identity"]["exports"]}
    if any(exports.get(name) != digest for name, digest in inputs.items()):
        raise ValueError("map identity does not match the selected input files")
    return strict_json.hex32(document["pack"]["sha256"], "map pack digest").hex()


def _signed_map_ready(game: Path, iterations: str, hashes: dict[str, str]) -> bool:
    root = game / "world-maps" / iterations
    try:
        active = _read_record(root / "active.json")
        manifest_digest = strict_json.hex32(active["manifest_sha256"], "map manifest digest").hex()
        generation = root / manifest_digest
        manifest_file = generation / "world-map.json"
        if _digest(manifest_file) != manifest_digest:
            return False
        manifest = _read_record(manifest_file)
        if (manifest.get("schema") != "mattekar.world-map-component.v1"
                or manifest.get("source_identity") != iterations
                or manifest.get("map_format") != map_pack.PACK_FORMAT):
            return False
        terrain = {name: hashes[name] for name in TERRAIN}
        identity = generation / IDENTITY
        pack = generation / PACK
        return (pack.stat().st_size == manifest["pack"]["bytes"]
                and _digest(identity) == manifest["identity"]["sha256"]
                and _identity_digest(identity, terrain) == manifest["pack"]["sha256"] == _digest(pack))
    except (OSError, ValueError, KeyError, TypeError):
        return False


def _current_map_ready(root: Path, content_id: str, generator: str, hashes: dict[str, str]) -> bool:
    try:
        pointer = _read_record(root / "active.json")
        generation = uuid.UUID(hex=pointer["generation"])
        if (pointer.get("schema") != LOCAL_MAP_SCHEMA or pointer.get("local_content_id") != content_id
                or pointer.get("generator") != generator or generation.hex != pointer["generation"]):
            return False
        path = root / generation.hex
        digest = _identity_digest(path / IDENTITY, hashes)
        return digest == pointer["pack_sha256"] == _digest(path / PACK)
    except (OSError, ValueError, KeyError, TypeError, AttributeError):
        return False


def _footprints(source: dict, work: Path) -> None:
    dat = Path(source["dat"])
    args = tuple(str(work) if token == "{work}" else token
                 for token in step_equivalence.VIRTUAL_FOOTPRINTS_ARGS)
    with dat_snapshot_v1.readable_dats(dat, cookless.REQUIRED_DATS, work) as readable:
        result = subprocess.run(cookless._datpipe(readable, args),
                                capture_output=True, text=True, errors="replace", timeout=60)
        if result.returncode:
            detail = (result.stderr.strip() or result.stdout.strip())[-2048:]
            raise ValueError(f"building footprint export exited {result.returncode}. {detail}")


def _prepare_map(game: Path, cache: Path, slot: Path, source: dict, generator: str) -> str:
    """Reuse the committed Local inputs. Publish the optional pair behind its own pointer."""
    active_file = activation_v1._safe_existing(slot, activation_v1.ACTIVE_NAME)
    active_bytes = active_file.read_bytes()
    active = active_record_v1.parse(active_bytes)
    record = active.validate(activation_v1._safe_existing(slot, active.value["install_record_path"]).read_bytes())
    loose = activation_v1._safe_existing(slot, f"{active.value['set_relative_path']}/AcAssets")
    hashes = {Path(entry.relative_name).name: entry.sha256.hex() for entry in record.loose
              if entry.relative_name in MAP_ARTIFACTS}
    if not all(name in hashes for name in EXPORTED):
        raise ValueError("the committed Local set is missing world map inputs")

    iterations = source["key"].rsplit("-", 1)[0]
    map_root = slot / "world-map"
    dat_source_v1._reject_redirect(map_root)
    if _signed_map_ready(game, iterations, hashes):
        return "signed pack already installed"
    if _current_map_ready(map_root, active.content_id, generator, hashes):
        return "already current"

    usable_cache = _usable_cache(cache)
    # Without a usable cache the map is built uncached in the system temporary folder (#9056).
    work = (dat_source_v1.new_unique_directory(usable_cache, "build-") if usable_cache is not None
            else Path(tempfile.mkdtemp(prefix="mattekar-map-build-")))
    try:
        for name in EXPORTED:
            dat_source_v1._reject_redirect(loose / name)
            if _digest(loose / name) != hashes[name]:
                raise ValueError(f"committed map input {name} changed")
            dat_source_v1._link_or_copy(loose / name, work / name)
        _footprints(source, work)
        hashes[FOOTPRINTS] = _digest(work / FOOTPRINTS)
        key = hashlib.sha256(strict_json.canonical_bytes({"generator": generator, "inputs": hashes},
                                                         label="local map cache key")).hexdigest()
        pair = usable_cache / key if usable_cache is not None else work / "pair"
        dat_source_v1._reject_redirect(pair)
        try:
            digest = _identity_digest(pair / IDENTITY, hashes)
            if _digest(pair / PACK) != digest:
                raise ValueError("cached map pack checksum mismatch")
            disposition = "reused cached pack"
        except (OSError, ValueError, KeyError, TypeError):
            try:
                built = map_pack.build_pack(work, pair / PACK, pair / IDENTITY)
            except (OSError, map_pack.MapPackError) as error:
                if pair.parent == work or (isinstance(error, map_pack.MapPackError)
                                           and not isinstance(error.__cause__, OSError)):
                    raise
                # A cached pair this account cannot replace is a miss: build beside the inputs.
                print(f"[local-map] cached map {pair} cannot be written ({error}); building uncached",
                      flush=True)
                dat_source_v1.set_aside(pair)
                pair = work / "pair"
                built = map_pack.build_pack(work, pair / PACK, pair / IDENTITY)
            digest = built["pack"]["sha256"]
            disposition = "built"

        map_root = activation_v1._ensure_directory(slot, "world-map")
        generation = uuid.uuid4().hex
        staging = dat_source_v1.new_unique_directory(map_root, "stage-")
        try:
            staged = staging / "pair"
            staged.mkdir()
            dat_source_v1._link_or_copy(pair / PACK, staged / PACK)
            dat_source_v1._link_or_copy(pair / IDENTITY, staged / IDENTITY)
            cookless._require_unchanged_dat_source(source["dat"], source, exported=False)
            if active_file.read_bytes() != active_bytes:
                raise ValueError("the active Local set changed during map generation")
            staged.rename(map_root / generation)
            strict_json.publish(map_root / "active.json",
                                {"schema": LOCAL_MAP_SCHEMA, "generation": generation,
                                 "local_content_id": active.content_id, "pack_sha256": digest,
                                 "generator": generator},
                                label="local world map pointer")
        finally:
            # A scanner still holding a staged file must not fail a map already published.
            shutil.rmtree(staging, ignore_errors=True)
    finally:
        shutil.rmtree(work, ignore_errors=True)
    return disposition


def _usable_cache(cache: Path) -> Path | None:
    """The local map cache, set aside and recreated when an elevated run left it unwritable to
    this account; None when it cannot be (#9056). A redirect stays a ValueError."""
    try:
        if dat_source_v1._reject_redirect(cache):
            dat_source_v1.require_writable_directory(cache)
        else:
            cache.mkdir(parents=True, exist_ok=True)
        dat_source_v1.sweep_set_aside(cache)
        return cache
    except OSError as error:
        print(f"[local-map] map cache {cache} cannot be used ({error}); rebuilding it", flush=True)
    try:
        if dat_source_v1.set_aside(cache):
            cache.mkdir()
            return cache
    except OSError:
        pass
    return None


def prepare_local_maps(game: Path, cache: Path) -> None:
    game = activation_v1._extended(game)
    cache = activation_v1._extended(cache)
    try:
        local = activation_v1.resolve_local_root(game / "Mattekar" / "Content" / "Mattekar" / "Rendition" / "Local")
        slots = _read_record(local / dat_source_v1.LOCAL_SOURCES_NAME,
                             strict_json.MAX_RECORD_BYTES)["slots"]
        if not isinstance(slots, list):
            raise ValueError("Local DAT sources require a slot list")
    except (OSError, ValueError, KeyError, activation_v1.ActivationError) as error:
        print(f"[local map] warning: {error}", flush=True)
        return

    map_pack_digest = None
    raw_datpipe_fp = None
    equivalence_table = None
    for source in slots:
        started = time.monotonic()
        try:
            key = dat_source_v1.require_slot_key(source["key"])
            iterations, dat_content = key.rsplit("-", 1)
            if iterations == RETAIL_ITERATIONS:
                continue
            cookless.configure_dat_overlay(None, server=Path(source["overlay"]) if source["overlay"] else None)
            cookless._require_unchanged_dat_source(source["dat"], source, exported=False)
            if map_pack_digest is None:
                map_pack_digest = _digest(Path(map_pack.__file__))
                raw_datpipe_fp = cookless._datpipe_binary_fingerprint()
                equivalence_table = step_equivalence.load_for_published_datpipe(cookless.DATPIPE_PUBLISHED)
            footprints_cmd_sha = step_equivalence.virtual_command_sha256(
                step_equivalence.VIRTUAL_FOOTPRINTS_COMMAND, overlay=bool(source.get("overlay")))
            footprints_fp = (
                step_equivalence.resolve_virtual_step(
                    equivalence_table, dat_content, step_equivalence.BUILDING_FOOTPRINTS_STEP,
                    command_sha256=footprints_cmd_sha)
                or cookless.export_datpipe_fingerprint(raw_datpipe_fp, dat_content))
            generator = f"{map_pack.GENERATOR_VERSION}:{map_pack_digest}:{footprints_fp}"
            slot = activation_v1.resolve_local_root(local / key)
            result = _prepare_map(game, cache / "local-world-maps", slot, source, generator)
            print(f"[local map] {source['dat']}: {result} ({time.monotonic() - started:.1f}s)", flush=True)
        except (OSError, ValueError, KeyError, TypeError, subprocess.SubprocessError,
                activation_v1.ActivationError) as error:
            print(f"[local map] warning: {error}", flush=True)


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--game", type=Path, required=True)
    parser.add_argument("--cache", type=Path, required=True)
    args = parser.parse_args()
    prepare_local_maps(args.game.resolve(), args.cache.resolve())


if __name__ == "__main__":
    main()
