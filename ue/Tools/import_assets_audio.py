"""Import retail waves and stage the frozen runtime audio contract."""

import os
import shutil
from pathlib import Path

import unreal

import sound_manifest as sound_manifest_io
from import_assets_inputs import code_salt, files_fingerprint
from import_assets_manifests import manifest_path, pass_record
from import_assets_materials import CONTENT_ROOT
from manifest_io import write_json_atomic
from tools import audio_p4

REPO_ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))


def copy_frozen_audio_contract(src):
    """Validate and stage the exact ADR 0025 P4 contract bytes for runtime UFS loading."""
    root = Path(src)
    catalog = Path(REPO_ROOT) / "tools" / "product_data" / "audio-interface-catalog-v1.json"
    try:
        audio_p4.validate_frozen_p4_contract(root, catalog)
    except audio_p4.P4CoverageError as exc:
        raise RuntimeError(f"invalid frozen ADR 0025 P4 audio contract: {exc}") from exc
    sources = {
        "ambient_profiles.json": root / "ambient_profiles.json",
        "ambient_coverage.json": root / "ambient_coverage.json",
        "interface_coverage.json": root / "interface_coverage.json",
        "audio-interface-catalog-v1.json": catalog,
    }
    for name, source in sources.items():
        destination = manifest_path(name)
        os.makedirs(os.path.dirname(destination), exist_ok=True)
        shutil.copyfile(source, destination)
    unreal.log("[import_assets] staged frozen ADR 0025 P4 audio contract (4 files)")


def import_sounds(tools, src):
    """ADR 0025 P1: import the datpipe-exported retail waves as USoundWave assets.

    Reads sound_manifest.json (datpipe export-sounds) and imports every PCM .wav under
    <CONTENT_ROOT>/Sounds, keyed by DID. MP3-coded source records are imported from the
    deterministic PCM WAV written by datpipe. The strict manifest validator checks all
    786 identities, counters, canonical paths, and exported-WAV hashes before import.
    Batched deferred save mirrors import_item_icons so the resident set stays capped.
    Every invocation reimports the complete frozen corpus so an unchanged fingerprint
    cannot hide stale or substituted USoundWave content."""
    source_manifest = os.path.join(src, "sound_manifest.json")
    if not os.path.exists(source_manifest):
        raise RuntimeError(f"required sound_manifest.json is missing under {src}")
    try:
        doc = sound_manifest_io.load_frozen_sound_manifest(source_manifest)
    except sound_manifest_io.SoundManifestError as exc:
        raise RuntimeError(f"invalid sound_manifest.json: {exc}") from exc
    try:
        pcm = sound_manifest_io.validate_sound_manifest(doc, src)
    except sound_manifest_io.SoundManifestError as exc:
        raise RuntimeError(f"invalid sound_manifest.json: {exc}") from exc
    skipped_non_pcm = []

    out_dir = f"{CONTENT_ROOT}/Sounds"
    assets = {did: f"{out_dir}/{did[2:]}.{did[2:]}" for did, _ in pcm}
    output_manifest = manifest_path("sound_assets.json")
    inputs = [source_manifest] + [os.path.join(src, rec["file"]) for _, rec in pcm]
    fp = files_fingerprint(inputs, salt=code_salt(import_sounds))
    manifest = {
        "schema": "mattekar.ue.sound-assets.v1",
        "source": "datpipe export-sounds (client_portal.dat 0x0A Wave records)",
        "skipped_non_pcm": skipped_non_pcm,
        "sounds": assets,
    }

    SOUND_SAVE_BATCH = 256

    def _flush_sounds():
        if unreal.EditorLoadingAndSavingUtils.save_dirty_packages(
                save_map_packages=False, save_content_packages=True) is not True:
            raise RuntimeError("sounds: save_dirty_packages did not report success; aborting "
                               "before the manifest is written so the pass is not recorded done")

    imported = {}
    pending = 0
    for did, rec in pcm:
        wav = os.path.join(src, rec["file"])
        if not os.path.exists(wav):
            raise RuntimeError(f"sound {did}: missing wav {wav}")
        name = os.path.splitext(os.path.basename(wav))[0]
        task = unreal.AssetImportTask()
        task.set_editor_property("filename", wav)
        task.set_editor_property("destination_path", out_dir)
        task.set_editor_property("automated", True)
        task.set_editor_property("save", False)  # deferred: bulk-saved per batch below
        task.set_editor_property("replace_existing", True)
        tools.import_asset_tasks([task])
        obj = f"{out_dir}/{name}.{name}"
        # Trust the TASK RESULT, not just load_asset: a failed reimport leaves any prior
        # asset in place, which load_asset would happily return -- recording a failed
        # reimport as success. imported_object_paths lists what THIS task actually created.
        imported_paths = list(task.get_editor_property("imported_object_paths") or [])
        if obj not in imported_paths:
            raise RuntimeError(f"sound {did}: SoundFactory did not import {obj} "
                               f"(task imported {imported_paths or 'nothing'}) from {wav}")
        sound = unreal.load_asset(obj)
        if not isinstance(sound, unreal.SoundWave):
            raise RuntimeError(f"sound {did}: import did not produce a USoundWave ({wav})")
        imported[did] = obj
        pending += 1
        if pending >= SOUND_SAVE_BATCH:
            _flush_sounds()
            unreal.SystemLibrary.collect_garbage()
            pending = 0
    if pending:
        _flush_sounds()
        unreal.SystemLibrary.collect_garbage()

    if len(imported) != len(pcm):
        raise RuntimeError(f"sound import incomplete: {len(imported)}/{len(pcm)}")
    manifest["sounds"] = imported
    os.makedirs(os.path.dirname(output_manifest), exist_ok=True)
    write_json_atomic(output_manifest, manifest, indent=1)
    pass_record("sounds", fp)
    unreal.log(f"[import_assets] sounds: {len(imported)} USoundWave -> {output_manifest}")
