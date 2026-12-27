"""Editor-free producer for the preworld runtime manifest and particle-map validation.

ADR 0033 defines the cookless boundary. A cookless build has no editor pass.
`preworld_art.json` still needs the same raw-DID-to-runtime rewrite formerly performed by
`ue/Tools/import_assets.py`, while the DAT-authored setup/script particle maps are validated as a
pair and published directly as accepted Local artifacts:

- preworld_art.json: rewrite the raw-DID `export-preworld-art` source into the object-path runtime
  form, reusing `preworld_art_manifest.build_runtime_manifest` (the same rewrite import uses).
- setup_particles.json / script_particles.json: validate their mesh and playback maps together,
  then copy them into the Local loose root without synthesizing imported-asset metadata.

The legacy `particle_assets.json` builder remains temporarily for ordinary migration callers; the
cookless content pack no longer invokes it or lists its output in the Local set.
"""

from __future__ import annotations

import argparse
import contextlib
import json
import os
import shutil
import sys
import uuid
from pathlib import Path

# preworld_art_manifest and manifest_io live in ue/Tools alongside the editor import they are
# shared with. manifest_io.write_json_atomic is the pipeline's one JSON writer (atomic temp+replace,
# disk-full guard, byte-deterministic) -- pipeline code must not json.dump directly (enforced by
# tools/harness/test_manifest_io.py).
_UE_TOOLS = Path(__file__).resolve().parents[2] / "ue" / "Tools"
if str(_UE_TOOLS) not in sys.path:
    sys.path.insert(0, str(_UE_TOOLS))
import manifest_io  # noqa: E402
from tools.rendition.activation_v1 import remove_name, replace_name  # noqa: E402
import preworld_art_manifest  # noqa: E402

# The particle masters are the Base chunk0 materials import_assets.build_particle_material writes to
# RUNTIME_CONTENT_ROOT = /Game/Mattekar/RuntimeContent (Phase 4 Workstream A). particle_assets.json's
# master paths must match exactly what import_particles records so LoadParticleManifests LoadObjects
# the same Base master.
PARTICLE_MASTER = "/Game/Mattekar/RuntimeContent/M_AcParticle.M_AcParticle"
PARTICLE_MASTER_TRANSLUCENT = (
    "/Game/Mattekar/RuntimeContent/M_AcParticleTranslucent.M_AcParticleTranslucent")


def _particle_mesh_path(gfx):
    """Return import_assets' canonical shared-pipeline object path for one particle Gfx."""
    value = int(str(gfx), 16)
    stem = f"gfxobj_0x{value:08X}"
    return f"/Game/AcAssets/{stem}/{stem}/StaticMeshes/{stem}.{stem}"


def _particle_entry(gfx, record):
    """Build the typed mesh identity plus the blend fields LoadParticleManifests consumes.

    Older manifests carry only ``luminous``; absent both defaults to additive-only. Texture object
    paths remain omitted because the runtime mesh closure supplies the Classic texture cookless.
    """
    additive = bool(record.get("additive", record.get("luminous", True)))
    return {
        "mesh": _particle_mesh_path(gfx),
        "additive": additive,
        "translucency": record.get("translucency", 0),
    }


def build_particle_assets(setup_particles_path, script_particles_path=None):
    """Build the cookless particle_assets.json model from datpipe source manifests. Unions the
    setup and script particle meshes exactly as import_particles does (setup wins on key overlap)."""
    with open(setup_particles_path, encoding="utf-8") as handle:
        setup = json.load(handle)
    meshes = {}
    for gfx, record in (setup.get("meshes") or {}).items():
        if isinstance(record, dict):
            try:
                meshes[gfx] = _particle_entry(gfx, record)
            except ValueError:
                continue
    if script_particles_path and os.path.isfile(script_particles_path):
        with open(script_particles_path, encoding="utf-8") as handle:
            script = json.load(handle)
        for gfx, record in (script.get("meshes") or {}).items():
            if isinstance(record, dict):
                try:
                    entry = _particle_entry(gfx, record)
                except ValueError:
                    continue
                meshes.setdefault(gfx, entry)
    return {
        "master": PARTICLE_MASTER,
        "master_translucent": PARTICLE_MASTER_TRANSLUCENT,
        "meshes": meshes,
    }


def build_preworld_art(source_manifest_path):
    """Build the cookless preworld_art.json (object-path runtime form) from the raw-DID
    export-preworld-art source, via the same rewrite the editor import uses."""
    model, textures = preworld_art_manifest.load_preworld_art_manifest(source_manifest_path)
    return preworld_art_manifest.build_runtime_manifest(model, textures)


def _write_json(path, data):
    path = Path(path)
    path.parent.mkdir(parents=True, exist_ok=True)
    manifest_io.write_json_atomic(str(path), data, indent=1)


def write_manifests(source_dir, loose_root):
    """Write both runtime manifests into ``loose_root`` from datpipe outputs in ``source_dir``.
    Returns the two written paths."""
    source_dir = Path(source_dir)
    loose_root = Path(loose_root)
    particle = build_particle_assets(
        source_dir / "setup_particles.json",
        source_dir / "script_particles.json",
    )
    preworld = build_preworld_art(source_dir / "preworld_art.json")
    particle_path = loose_root / "particle_assets.json"
    preworld_path = loose_root / "preworld_art.json"
    _write_json(particle_path, particle)
    _write_json(preworld_path, preworld)
    return particle_path, preworld_path


def write_preworld_manifest(source_dir, loose_root):
    """Write the sole derived cookless manifest and return its path.

    It is rebuilt on every run, but an unchanged manifest keeps its file: a player install's
    Local sets hard-link (and have sealed) it, and they keep sharing it with the cache. A changed
    one replaces the name by rename, never rewriting the file in place (ADR 0028 s9)."""
    source_dir = Path(source_dir)
    preworld_path = Path(loose_root) / "preworld_art.json"
    preworld_path.parent.mkdir(parents=True, exist_ok=True)
    # The atomic JSON writer adds its own temporary suffix. Stage under a short
    # same-volume directory so the two names together still fit a player install.
    # One mkdir, not tempfile.mkdtemp: on Windows that retries a folder this account cannot write
    # in thousands of times (#9056).
    temporary = preworld_path.parent / f"pw-{uuid.uuid4().hex[:8]}"
    temporary.mkdir()
    try:
        fresh = temporary / "m"
        _write_json(fresh, build_preworld_art(source_dir / "preworld_art.json"))
        if not _same_bytes(preworld_path, fresh):
            replace_name(fresh, preworld_path)
    finally:
        # A scanner still holding the staged file must not fail a manifest already published.
        shutil.rmtree(temporary, ignore_errors=True)
    return preworld_path


def _same_bytes(target: Path, fresh: Path) -> bool:
    """Whether target already holds fresh's bytes; an unreadable target is simply replaced."""
    try:
        return target.is_file() and target.read_bytes() == fresh.read_bytes()
    except OSError:
        return False


def stage_particle_playback_manifests(source_dir, loose_root, allow_staged_fallback=False):
    """Validate and stage the raw setup/script maps as accepted Local artifacts."""
    source_dir = Path(source_dir)
    destination = Path(loose_root)
    destination.mkdir(parents=True, exist_ok=True)
    validated = []
    for name, records_name, producer in (
        ("setup_particles.json", "setups", "export-particles"),
        ("script_particles.json", "scripts", "export-scripts-all"),
    ):
        source = source_dir / name
        target = destination / name
        if allow_staged_fallback and not source.is_file():
            source = target
        if not source.is_file():
            raise FileNotFoundError(
                f"particle playback manifest missing: {source_dir / name} "
                f"(run {producer} first)")
        try:
            with open(source, encoding="utf-8") as handle:
                model = json.load(handle)
        except (OSError, ValueError) as exc:
            raise ValueError(f"particle playback manifest is not valid JSON: {source}: {exc}") from exc
        meshes = model.get("meshes") if isinstance(model, dict) else None
        records = model.get(records_name) if isinstance(model, dict) else None
        if not isinstance(meshes, dict) or not meshes:
            raise ValueError(f"particle playback manifest has no meshes: {source}")
        if not isinstance(records, dict) or not records:
            raise ValueError(f"particle playback manifest has no {records_name}: {source}")
        validated.append((source, target))

    # Validate the pair before replacing either destination. This prevents a failed script
    # producer from leaving a fresh setup map beside a stale script map.
    for source, target in validated:
        if source.resolve() != target.resolve():
            # An unchanged map stays the file it is, so a Local set that links it keeps sharing it.
            if _same_bytes(target, source):
                continue
            # Replace the destination, never rewrite it: an activated Local set may hard-link
            # (and has sealed) the file currently at this name (ADR 0028 section 9).
            temporary = target.with_name(f".{target.name}.{uuid.uuid4().hex}.tmp")
            try:
                shutil.copy2(source, temporary)
                # The name being replaced may be a sealed file, read-only under Wine (#7802).
                replace_name(temporary, target)
            finally:
                with contextlib.suppress(OSError):
                    remove_name(temporary, missing_ok=True)
    return tuple(target for _, target in validated)


_HEX_DIGITS = set("0123456789abcdefABCDEF")


def _shape_key_nonzero(key: str) -> bool:
    """Whether the runtime loader would parse this shape key to a non-zero id (and thus keep the shape).

    Mirrors LoadEnvCellShapeSlots: strip an optional "0x", then a lenient Strtoui64(key, 16) over the
    leading hex-digit run. A key that parses to 0 (e.g. "0x00000000", or a non-hex string) is skipped.
    """
    body = key[2:] if key[:2].lower() == "0x" else key
    run = ""
    for char in body:
        if char in _HEX_DIGITS:
            run += char
        else:
            break
    return bool(run) and int(run, 16) != 0


def stage_envcell_slot_map(content_acassets: Path) -> Path:
    """Validate the exported envcell surface slot map before Local-set assembly.

    export-envcells writes envcell_shapes.json to the loose-root ROOT and the cookless runtime resolves
    that exact Local artifact. Without a usable map, EnvCellShapeSlots is empty and ApplyEnvCellSurfaces early-returns,
    and every interior keeps its mesh's baked canonical tileset (wrong for variant cells like dungeons).
    A whole-world export always has interior shapes, so an unparseable or empty map means a broken export
    -- fail closed rather than ship a silently unretextured world. Called for BOTH the full-export and
    --skip-export paths (a pre-fix loose tree has the map at the root but not yet under manifests).
    Raises FileNotFoundError if the map is absent, ValueError if it is malformed or empty. Returns the
    validated Local source path.
    """
    source = content_acassets / "envcell_shapes.json"
    if not source.is_file():
        raise FileNotFoundError(f"envcell slot map missing: {source} (run the cookless export first)")
    try:
        data = json.loads(source.read_text())
    except (OSError, ValueError) as exc:
        raise ValueError(f"envcell slot map is not valid JSON: {source}: {exc}") from exc
    shapes = data.get("shapes") if isinstance(data, dict) else None
    if not isinstance(shapes, dict) or not shapes:
        raise ValueError(f"envcell slot map has no shapes (broken export?): {source}")
    if not any(_shape_key_nonzero(key) and isinstance(slots, dict) and slots
               for key, slots in shapes.items()):
        raise ValueError(
            f"envcell slot map has no usable shape (non-zero key with slots; broken export?): {source}")
    return source


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--source", type=Path, required=True,
                        help="datpipe output dir holding setup_particles.json / preworld_art.json")
    parser.add_argument("--loose-root", type=Path, required=True,
                        help="destination loose root (e.g. ue/Content/AcAssets)")
    args = parser.parse_args(argv)
    particle_path, preworld_path = write_manifests(args.source, args.loose_root)
    print(f"wrote {particle_path}")
    print(f"wrote {preworld_path}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
