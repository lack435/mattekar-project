"""Stage whole-world placement, coverage, terrain, and EnvCell shape exports."""

import hashlib
import json
import os

import unreal

import manifest_io
from manifest_io import read_json_manifest, write_json_atomic
from import_assets_inputs import blob_fingerprint
from import_assets_manifests import manifest_path, pass_record, pass_should_skip


def copy_shape_slots(src):
    """Copy datpipe's envcell slot-map sidecar (envcell_shapes.json: shape key -> { material slot
    name -> representative surface index }) into Content/AcAssets/manifests. The runtime finds each
    shape mesh's material slot BY NAME and maps it onto the cell's Surfaces list (the per-shape meshes
    are baked with one representative surface per slot; see datpipe EnvCells.cs). Name-keyed because UE
    Interchange sorts imported material slots by name, not glTF primitive order."""
    srcp = os.path.join(src, "envcell_shapes.json")
    if manifest_io.file_is_absent(srcp):
        unreal.log(f"[import_assets] no envcell_shapes.json under {src}; skipping envcell slot map")
        return
    data = read_json_manifest(srcp, default={}, description="envcell_shapes.json",
                              expect=dict, remedy=manifest_io.SOURCE_EXPORT_REMEDY)
    shapes = manifest_io.read_json_section(
        data, "shapes", srcp, description="envcell_shapes.json",
        remedy=manifest_io.SOURCE_EXPORT_REMEDY)
    out = manifest_path("envcell_shapes.json")
    write_json_atomic(out, data, indent=1)
    unreal.log(f"[import_assets] envcell slot map: {len(shapes)} shapes -> {out}")


def copy_placement_bins(src):
    """Copy datpipe's packed whole-world placement blobs (landblock_objects.bin / landblock_object_cells.bin /
    landblock_scenery.bin / landblock_envcells.bin / landblock_terrain_cut.bin; see datpipe PlacementBin.cs
    and LandblockObjectCells.cs) into Content/AcAssets.
    Like the terrain blobs, these are raw binary the runtime seek-reads per landblock -- NOT UE assets, so
    a plain byte copy. When present they take precedence over the JSON manifests in the runtime (which stay
    as the small-region debug fallback). landblock_terrain_cut.bin (ACTX, the geometric terrain cutout under
    surface buildings) is emitted by export-envcells alongside landblock_envcells.bin. Weather coverage is
    staged separately by copy_coverage_world because its binary and manifest are one validated artifact.
    Hash-gated the same way as the terrain blobs."""
    import shutil
    dst_dir = os.path.abspath(os.path.join(unreal.Paths.project_content_dir(), "AcAssets"))
    os.makedirs(dst_dir, exist_ok=True)
    blobs = ("landblock_objects.bin", "landblock_object_cells.bin", "landblock_scenery.bin",
             "landblock_envcells.bin", "landblock_envcell_portals.bin",
             "landblock_terrain_cut.bin")
    srcs = [os.path.join(src, fn) for fn in blobs if os.path.exists(os.path.join(src, fn))]
    if not srcs:
        unreal.log(f"[import_assets] no placement .bin blobs under {src}; skipping "
                   "(run datpipe export-objects/export-envcells --all)")
        return
    fp = blob_fingerprint(srcs)
    if pass_should_skip("placement_bins", fp,
                        [os.path.join(dst_dir, os.path.basename(p)) for p in srcs]):
        unreal.log("[import_assets] placement bin blobs: unchanged (skipped)")
        return
    copied = []
    for srcp in srcs:
        shutil.copyfile(srcp, os.path.join(dst_dir, os.path.basename(srcp)))
        copied.append(f"{os.path.basename(srcp)} ({os.path.getsize(srcp):,}B)")
    pass_record("placement_bins", fp)
    unreal.log(f"[import_assets] placement bin blobs -> {dst_dir}: {', '.join(copied)}")


def _validate_coverage_world(directory):
    """Validate one complete ACCV v3 full-world coverage pair and return its content identity."""
    bin_path = os.path.join(directory, "landblock_coverage.bin")
    manifest_path = os.path.join(directory, "landblock_coverage.json")
    if not os.path.exists(bin_path) or not os.path.exists(manifest_path):
        missing = [p for p in (bin_path, manifest_path) if not os.path.exists(p)]
        raise RuntimeError("coverage staging: incomplete artifact; missing " + ", ".join(missing))

    try:
        with open(manifest_path, "r", encoding="utf-8") as stream:
            manifest = json.load(stream)
    except (OSError, ValueError) as exc:
        raise RuntimeError(f"coverage staging: unreadable manifest {manifest_path}: {exc}") from exc

    if manifest.get("bin") != "landblock_coverage.bin":
        raise RuntimeError("coverage staging: manifest bin must be landblock_coverage.bin")
    if manifest.get("accv_version") != 3:
        raise RuntimeError(
            f"coverage staging: ACCV v3 required, found {manifest.get('accv_version')!r}; "
            "rerun datpipe export-coverage --all")
    expected_height_aggregation = "minimum finite supersample per coarse texel"
    if manifest.get("heightAggregation") != expected_height_aggregation:
        raise RuntimeError(
            "coverage staging: conservative ACCV v3 heightAggregation required; "
            "rerun datpipe export-coverage --all")
    if manifest.get("heightQuantization") != "floor conservative":
        raise RuntimeError(
            "coverage staging: conservative ACCV v3 heightQuantization required; "
            "rerun datpipe export-coverage --all")
    if manifest.get("full_world_scan") is not True:
        raise RuntimeError("coverage staging: full_world_scan=true required; rerun export-coverage --all")

    byte_count = os.path.getsize(bin_path)
    if manifest.get("bytes") != byte_count:
        raise RuntimeError(
            f"coverage staging: manifest bytes {manifest.get('bytes')!r} != binary bytes {byte_count}")
    with open(bin_path, "rb") as stream:
        header = stream.read(8)
    if header[:4] != b"ACCV" or int.from_bytes(header[4:8], "little") != 3:
        raise RuntimeError("coverage staging: binary header is not ACCV v3")

    digests = {}
    for algorithm, field in (("sha1", "landblock_coverage_sha1"),
                             ("sha256", "landblock_coverage_sha256")):
        digest = hashlib.new(algorithm)
        with open(bin_path, "rb") as stream:
            while True:
                chunk = stream.read(1 << 20)
                if not chunk:
                    break
                digest.update(chunk)
        actual = digest.hexdigest()
        declared = str(manifest.get(field, "")).lower()
        if declared != actual:
            raise RuntimeError(
                f"coverage staging: {field} {declared or '<missing>'} != actual {actual}")
        digests[algorithm] = actual

    with open(manifest_path, "rb") as stream:
        manifest_bytes = stream.read()
    identity = hashlib.sha256(
        b"ACCV3\0" + digests["sha256"].encode("ascii") + b"\0" + manifest_bytes).hexdigest()
    return identity, digests


def copy_coverage_world(src):
    """Stage the ACCV v3 binary + manifest as one fail-closed, identity-verified artifact."""
    import shutil
    import tempfile

    bin_src = os.path.join(src, "landblock_coverage.bin")
    manifest_src = os.path.join(src, "landblock_coverage.json")
    if not os.path.exists(bin_src) and not os.path.exists(manifest_src):
        unreal.log(f"[import_assets] no coverage world under {src}; skipping "
                   "(run datpipe export-coverage --all)")
        return

    identity, source_digests = _validate_coverage_world(src)
    dst_dir = os.path.abspath(os.path.join(unreal.Paths.project_content_dir(), "AcAssets"))
    os.makedirs(dst_dir, exist_ok=True)
    names = ("landblock_coverage.bin", "landblock_coverage.json")
    outputs = [os.path.join(dst_dir, name) for name in names]
    if pass_should_skip("coverage_world_v3", identity, outputs):
        try:
            staged_identity, _ = _validate_coverage_world(dst_dir)
            if staged_identity == identity:
                unreal.log("[import_assets] coverage world: unchanged (content identity verified)")
                return
            unreal.log("[import_assets] staged coverage identity changed; re-staging")
        except RuntimeError as exc:
            unreal.log(f"[import_assets] staged coverage invalid ({exc}); re-staging")

    staging_dir = tempfile.mkdtemp(prefix=".coverage_staging_", dir=dst_dir)
    staging_paths = [os.path.join(staging_dir, name) for name in names]
    try:
        for source, staging_path in zip((bin_src, manifest_src), staging_paths):
            shutil.copyfile(source, staging_path)
        staged_identity, staged_digests = _validate_coverage_world(staging_dir)
        if staged_identity != identity or staged_digests != source_digests:
            raise RuntimeError("coverage staging: staged copy identity mismatch")
        # Publish the manifest last. A reader racing the update can only see the old valid pair or fail dry
        # while the new binary is in place; it cannot accept the new binary under an old matching manifest.
        os.replace(staging_paths[0], outputs[0])
        os.replace(staging_paths[1], outputs[1])
    finally:
        for path in staging_paths:
            if os.path.exists(path):
                os.remove(path)
        if os.path.isdir(staging_dir):
            os.rmdir(staging_dir)

    final_identity, final_digests = _validate_coverage_world(dst_dir)
    if final_identity != identity or final_digests != source_digests:
        raise RuntimeError("coverage staging: destination identity mismatch")
    pass_record("coverage_world_v3", identity)
    unreal.log(f"[import_assets] coverage world -> {dst_dir}: ACCV v3, "
               f"{os.path.getsize(bin_src):,}B, sha256={source_digests['sha256'][:12]}..")


def copy_terrain_world(src):
    """Copy datpipe's full-world terrain blobs (terrain_world.bin = heights/types, terrain_control.bin =
    per-landblock idx/wt control, terrain_world.json = metadata) into Content/AcAssets. These are raw
    binary the runtime streams (ADR 0003) -- NOT UE assets, so a plain byte copy (not Interchange import).
    The runtime generates each landblock's heightmesh + control textures from them on stream-in.

    FAIL-CLOSED terrain staging (conformance STAGE T1). The old gate hashed only size + first/last 1 MiB
    on the obsolete assumption that terrain_control.bin was ~32 GB; it is ~52 MiB now, so we full-content
    hash instead -- closing the equal-size interior-mutation hole -- and after copying we re-hash the
    destination and confirm it matches the source digest. A missing / partial / mismatched terrain blob
    RAISES rather than shipping stale or corrupt terrain. Unrelated placement blobs keep their generic
    large-blob behaviour (copy_placement_bins is unchanged). The gate/identity logic lives in the shared,
    unit-tested tools/terrain_conformance/artifact_identity.py -- a single source of truth."""
    import shutil
    import sys as _sys
    # The enforced identity logic is shared with the conformance suite + its tests. It lives at
    # <repo>/tools; this script is under <repo>/ue/Tools.
    repo_root = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
    if repo_root not in _sys.path:
        _sys.path.insert(0, repo_root)

    dst_dir = os.path.abspath(os.path.join(unreal.Paths.project_content_dir(), "AcAssets"))
    os.makedirs(dst_dir, exist_ok=True)
    world_src = os.path.join(src, "terrain_world.bin")
    control_src = os.path.join(src, "terrain_control.bin")
    if not (os.path.exists(world_src) and os.path.exists(control_src)):
        unreal.log(f"[import_assets] no terrain blobs under {src}; skipping "
                   "(run datpipe export-terrain-world)")
        return

    from tools.terrain_conformance import artifact_identity as ai

    # Fail closed if the manifest declares digests that don't match the on-disk blobs (manifest + blobs
    # from different exports). No-op when the manifest carries no identity block (older exports).
    ai.verify_source_against_manifest(src)

    # Content fingerprint gate: skip only when the exact bytes already staged. Any content change --
    # including an equal-size interior edit the old size-sample gate missed -- re-copies.
    fp = ai.terrain_stage_fingerprint(src)
    src_digests = ai.source_digests(src)   # {name: sha256} for the two .bin blobs
    blobs = ("terrain_world.bin", "terrain_control.bin", "terrain_world.json")
    if pass_should_skip("terrain_world", fp, [os.path.join(dst_dir, fn) for fn in blobs]):
        # Source unchanged AND destinations exist -- but also confirm the STAGED bytes still match the
        # source (a destination corrupted since the last run must re-stage, not be trusted on the gate
        # alone). Cheap now that the control blob is ~52 MiB.
        try:
            ai.verify_destination(dst_dir, src_digests)
            unreal.log("[import_assets] terrain world blobs: unchanged (content hash + destination verified)")
            return
        except ai.TerrainStagingError as e:
            unreal.log(f"[import_assets] staged terrain no longer matches source ({e}); re-staging")

    copied = []
    for fn in blobs:
        srcp = os.path.join(src, fn)
        if manifest_io.file_is_absent(srcp):
            if fn == "terrain_world.json":
                continue   # manifest is optional metadata
            raise ai.TerrainStagingError(f"terrain staging: required blob missing: {srcp}")
        shutil.copyfile(srcp, os.path.join(dst_dir, fn))
        copied.append(f"{fn} ({os.path.getsize(srcp):,}B)")

    # Re-hash the staged .bin destinations and confirm they match the source (fail closed on a partial
    # or corrupt copy). Only after this passes do we record the gate fingerprint.
    ai.verify_destination(dst_dir, src_digests)
    pass_record("terrain_world", fp)
    unreal.log(f"[import_assets] terrain world blobs -> {dst_dir}: {', '.join(copied)} "
               f"(verified world={src_digests['terrain_world.bin'][:12]}.. "
               f"control={src_digests['terrain_control.bin'][:12]}..)")
