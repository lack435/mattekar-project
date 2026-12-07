"""Manifest paths, map persistence and singleton-pass gating for the asset importer."""

import os

import unreal

import manifest_io

from manifest_io import read_json_manifest, write_json_atomic

def env(name, default=""):
    v = os.environ.get(name)
    return v if v is not None else default


def env_flag(name, default="0"):
    """True unless the value is one of the falsey spellings."""
    return env(name, default) not in ("0", "", "false", "False")


def manifest_path(name):
    """Path of a runtime manifest under Content/AcAssets/manifests/ -- a dedicated subdir so
    packaging can stage exactly the manifests as UFS (DirectoriesToAlwaysStageAsUFS) without
    globbing AcAssets/, whose root holds the multi-GB terrain blobs that must stay out of the
    stage (ADR 0004). Migrates a legacy root-level file into the subdir on first touch, so
    pre-move machines keep their data (merge/skip logic reads the same file, just relocated)."""
    d = os.path.abspath(os.path.join(unreal.Paths.project_content_dir(), "AcAssets", "manifests"))
    os.makedirs(d, exist_ok=True)
    path = os.path.join(d, name)
    legacy = os.path.abspath(os.path.join(unreal.Paths.project_content_dir(), "AcAssets", name))
    if not os.path.exists(path) and os.path.exists(legacy):
        os.replace(legacy, path)
    return path


AUTHORED_MANIFEST_REMEDY = (
    "Restore the authored manifest from version control or fix its JSON object before continuing."
)


def authored_manifest_path(name):
    return os.path.abspath(os.path.join(
        unreal.Paths.project_content_dir(), "Mattekar", "Rendition", "Authored", name))


def read_authored_manifest(name, default=None, required=False):
    """Read a JSON object manifest under Content/Mattekar/Rendition/Authored."""
    path = authored_manifest_path(name)
    data = read_json_manifest(
        path,
        default=None if required else default,
        description=name,
        expect=dict,
        remedy=AUTHORED_MANIFEST_REMEDY,
    )
    if required and data is None:
        raise manifest_io.ManifestReadError(
            f"{name} at {path} is missing. {AUTHORED_MANIFEST_REMEDY}"
        )
    return path, data


def load_map(map_name):
    """Load a manifest/hashes map. Absent -> empty (an ordinary first run).

    An EXISTING but unreadable map raises instead of degrading to {}. Every
    incremental skip in run_pass is gated on "is this id already in the map", so
    silently treating a corrupt map as empty re-imported the whole family and
    discarded hours of work with no diagnostic. Shared with shard_manifest.py.
    """
    path = manifest_path(map_name)
    mapping = read_json_manifest(path, default={}, description=map_name, expect=dict)
    return path, mapping


def write_map(path, mapping):
    # Atomic: run_pass checkpoints these after every chunk so a kill keeps progress,
    # which a truncating in-place write cannot deliver. indent=1 and the text-mode
    # defaults reproduce the previous bytes exactly (these manifests stage into
    # pakchunk1, so their bytes are part of the chunk hash).
    write_json_atomic(path, mapping, indent=1)


# Fingerprints of the singleton passes (terrain / overrides / terrain-world) that aren't per-file
# hash-skipped by run_pass. Keyed by pass name in Content/AcAssets/pass.hashes.json.
PASS_HASHES = "pass.hashes.json"


def pass_should_skip(name, fp, outputs, force_exempt=False):
    """Skip a singleton pass when it would just redo identical work: neither AC_IMPORT_FORCE nor
    -AcImportForce is set, the stored input fingerprint matches fp, AND every output still exists
    (a /Game/... object path is checked in
    the asset registry; anything else is checked as a filesystem path). Missing output -> re-run.
    force_exempt=True ignores either force control for content-addressed passes: re-running them over
    identical inputs is never useful, and for the shared harvest it is actively broken -- see
    import_shared_materials."""
    if not force_exempt and (env_flag("AC_IMPORT_FORCE", "0")
                             or "-AcImportForce" in unreal.SystemLibrary.get_command_line()):
        return False
    _, hashes = load_map(PASS_HASHES)
    if hashes.get(name) != fp:
        return False
    for o in outputs:
        if o.startswith("/Game/"):
            if not unreal.EditorAssetLibrary.does_asset_exist(o):
                return False
        elif not os.path.exists(o):
            return False
    return True


def pass_record(name, fp):
    """Persist a singleton pass's input fingerprint so the next run can skip it if nothing changed."""
    path, hashes = load_map(PASS_HASHES)
    hashes[name] = fp
    write_map(path, hashes)


def copy_manifest(src, filename, label, section=None):
    """Copy a datpipe manifest into Content/AcAssets, where the runtime loads it.

    This is a GENERIC copier with eleven call sites across seven different schemas
    -- placements (objects/cells), setup lights (setups), weather profiles
    (profiles + terrain_climates), surface response (surfaces), coverage, and
    surface slots. The docstring used to describe only the placement case, and an
    earlier version of this function acted on that description and hard-coded an
    objects/cells check, which made a CLEAN import raise on setup_lights.json. The
    schema a caller expects is the caller's knowledge, so it is a parameter.

    `section` names the nested mapping this file must carry when it exists. Left
    None for callers whose schema this function has no business asserting: the root
    is still validated as a JSON object by the read below.
    """
    srcp = os.path.join(src, filename)
    if manifest_io.file_is_absent(srcp):
        unreal.log(f"[import_assets] no {filename} under {src}; skipping {label}")
        return
    # A malformed export used to warn and return, leaving the previous runtime
    # manifest in place (or none at all) while the import reported success -- so the
    # world silently kept stale placements, or had none. Absent is still fine (the
    # guard above); unreadable is not.
    data = read_json_manifest(srcp, default={}, description=filename, expect=dict,
                              remedy=manifest_io.SOURCE_EXPORT_REMEDY)
    out = manifest_path(filename)
    write_json_atomic(out, data, indent=1)
    if section is None:
        unreal.log(f"[import_assets] {label}: {len(data)} top-level key(s) -> {out}")
        return
    blocks = manifest_io.read_json_section(data, section, srcp, description=filename,
                                           remedy=manifest_io.SOURCE_EXPORT_REMEDY)
    nobjs = sum(len(v) for v in blocks.values())
    unreal.log(f"[import_assets] {label}: {len(blocks)} blocks, {nobjs} placements -> {out}")
