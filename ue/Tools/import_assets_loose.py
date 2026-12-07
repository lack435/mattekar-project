"""Stage loose runtime assets and nested dependency groups for the asset importer."""

import hashlib
import json
import os
import shutil
from pathlib import Path

import unreal

import manifest_io
from import_assets_manifests import manifest_path, pass_record, pass_should_skip

def copy_runtime_bound_mesh(src):
    """Stage the broadened ADR 0033 runtime-content bound-mesh corpus atomically."""
    import tempfile

    # Zero-cook world-art A1: the family-generic corpus carries every renderable Setup,
    # superseding the single-DID runtime-bound-mesh-0x02000001 slice.
    name = "runtime-bound-mesh-corpus.accontent"
    source = os.path.join(src, name)
    if not os.path.isfile(source):
        raise RuntimeError(
            f"runtime-bound mesh corpus is missing: {source} "
            "(run datpipe export-runtime-bound-static-mesh-corpus)")
    destination_dir = os.path.abspath(os.path.join(
        unreal.Paths.project_content_dir(), "AcAssets"))
    os.makedirs(destination_dir, exist_ok=True)
    destination = os.path.join(destination_dir, name)
    source_digest = hashlib.sha256(Path(source).read_bytes()).hexdigest()
    if os.path.isfile(destination):
        destination_digest = hashlib.sha256(Path(destination).read_bytes()).hexdigest()
        if destination_digest == source_digest:
            pass_record("runtime_bound_mesh", source_digest)
            unreal.log("[import_assets] runtime-bound mesh archive: unchanged (verified)")
            return

    handle, staging = tempfile.mkstemp(prefix=f".{name}.", dir=destination_dir)
    os.close(handle)
    try:
        shutil.copyfile(source, staging)
        if hashlib.sha256(Path(staging).read_bytes()).hexdigest() != source_digest:
            raise RuntimeError("runtime-bound mesh archive staging digest mismatch")
        os.replace(staging, destination)
    finally:
        if os.path.exists(staging):
            os.remove(staging)
    pass_record("runtime_bound_mesh", source_digest)
    unreal.log(f"[import_assets] runtime-bound mesh archive -> {destination}")


def stage_loose_runtime_manifest(name):
    """Mirror a UFS runtime manifest from AcAssets/manifests/ to the AcAssets ROOT so it is also
    an installed-set LOOSE artifact (production_pack_v1.RUNTIME_LOOSE_FILES).

    A cookless set has no pakchunk1 to UFS-serve manifests/<name>, so the runtime reads the loose
    copy from the accepted set root (AcAssetLibrary::LoadParticleManifests and
    UAcPreWorldArtSubsystem::Load resolve it via AcLooseArtifactPath when HasAcceptedLocal()). The
    manifests/ copy stays the cooked/hybrid UFS source; this is its loose twin -- the same dual
    placement runtime-cursors.json already uses. Idempotent: skip when the root copy already
    matches. Read manifests/<name> directly (never manifest_path for the root path -- manifest_path
    migrates a stray root file back into the subdir)."""
    source = manifest_path(name)  # AcAssets/manifests/<name>; produced by the import pass above
    if manifest_io.file_is_absent(source):
        unreal.log(f"[import_assets] no manifests/{name}; skipping its loose stage")
        return
    root = os.path.abspath(os.path.join(unreal.Paths.project_content_dir(), "AcAssets"))
    destination = os.path.join(root, name)
    source_digest = hashlib.sha256(Path(source).read_bytes()).hexdigest()
    if os.path.isfile(destination) and \
            hashlib.sha256(Path(destination).read_bytes()).hexdigest() == source_digest:
        unreal.log(f"[import_assets] loose {name}: unchanged (verified)")
        return
    import tempfile
    handle, staging = tempfile.mkstemp(prefix=f".{name}.", dir=root)
    os.close(handle)
    try:
        shutil.copyfile(source, staging)
        if hashlib.sha256(Path(staging).read_bytes()).hexdigest() != source_digest:
            raise RuntimeError(f"loose {name} staging digest mismatch")
        os.replace(staging, destination)
    finally:
        if os.path.exists(staging):
            os.remove(staging)
    unreal.log(f"[import_assets] loose {name} -> {destination}")


def copy_loose_artifact_group(src, family, names, pass_key):
    """Stage one exact nested loose-file group with digest-checked replacement."""
    import tempfile

    source_dir = os.path.join(src, "payload", "environment", family)
    sources = [os.path.join(source_dir, name) for name in names]
    present = [os.path.isfile(path) for path in sources]
    if not any(present):
        unreal.log(f"[import_assets] no {family} dependency group under {source_dir}; skipping")
        return
    if not all(present):
        missing = [name for name, exists in zip(names, present) if not exists]
        raise RuntimeError(f"{family} artifact staging: incomplete dependency group: {missing}")

    destination_dir = os.path.abspath(os.path.join(
        unreal.Paths.project_content_dir(), "AcAssets", "payload", "environment", family))
    os.makedirs(destination_dir, exist_ok=True)
    outputs = [os.path.join(destination_dir, name) for name in names]
    source_digests = {
        name: hashlib.sha256(Path(path).read_bytes()).hexdigest()
        for name, path in zip(names, sources)
    }
    fingerprint = hashlib.sha256(json.dumps(
        source_digests, sort_keys=True, separators=(",", ":")).encode("ascii")).hexdigest()
    if pass_should_skip(pass_key, fingerprint, outputs):
        staged_digests = {
            name: hashlib.sha256(Path(path).read_bytes()).hexdigest()
            for name, path in zip(names, outputs)
        }
        if staged_digests == source_digests:
            unreal.log(f"[import_assets] {family} dependency group: unchanged (verified)")
            return

    staging_dir = tempfile.mkdtemp(prefix=f".{family}_staging_", dir=destination_dir)
    staging_paths = [os.path.join(staging_dir, name) for name in names]
    try:
        for source, staging_path in zip(sources, staging_paths):
            shutil.copyfile(source, staging_path)
        staged_digests = {
            name: hashlib.sha256(Path(path).read_bytes()).hexdigest()
            for name, path in zip(names, staging_paths)
        }
        if staged_digests != source_digests:
            raise RuntimeError(f"{family} artifact staging: staged dependency digest mismatch")
        for staging_path, output in zip(staging_paths, outputs):
            os.replace(staging_path, output)
    finally:
        for path in staging_paths:
            if os.path.exists(path):
                os.remove(path)
        if os.path.isdir(staging_dir):
            os.rmdir(staging_dir)

    final_digests = {
        name: hashlib.sha256(Path(path).read_bytes()).hexdigest()
        for name, path in zip(names, outputs)
    }
    if final_digests != source_digests:
        raise RuntimeError(f"{family} artifact staging: destination dependency digest mismatch")
    pass_record(pass_key, fingerprint)
    unreal.log(f"[import_assets] staged {family} dependency group -> {destination_dir}")


def copy_water_artifacts(src):
    """Stage the exact ADR 0031 dependency group as nested Local loose-file inputs."""
    copy_loose_artifact_group(
        src, "water",
        ("water_surface_registry.acwr", "water_index.acwb",
         "water_tiles.acwt", "water_masks.acwm"),
          "water_artifacts_v1")


def validate_biome_artifact_group(src, artifacts):
    """Reject a mixed-generation biome group using its producer commit marker."""
    source_dir = os.path.join(src, "payload", "environment", "biome")
    binding_name = "biome_species_bindings.json"
    names = [canonical_name for _role, canonical_name in artifacts] + [binding_name]
    sources = [os.path.join(source_dir, name) for name in names]
    if not any(os.path.isfile(path) for path in sources):
        return
    report_path = os.path.join(source_dir, "production_report_v1.json")
    if not os.path.isfile(report_path):
        raise RuntimeError("biome artifact staging: missing production_report_v1.json")
    try:
        with open(report_path, "r", encoding="utf-8") as stream:
            report = json.load(stream)
            entries = report["artifacts"]
    except (OSError, ValueError, KeyError, TypeError) as exc:
        raise RuntimeError(f"biome artifact staging: invalid production report: {exc}")
    for (role, canonical_name), path in zip(artifacts, sources):
        if not os.path.isfile(path):
            raise RuntimeError(
                f"biome artifact staging: incomplete dependency group: {canonical_name}")
        payload = Path(path).read_bytes()
        entry = entries.get(role)
        if (not isinstance(entry, dict)
                or entry.get("bytes") != len(payload)
                or entry.get("sha256") != hashlib.sha256(payload).hexdigest()):
                raise RuntimeError(
                    f"biome artifact staging: production identity mismatch: {canonical_name}")
    binding_path = os.path.join(source_dir, binding_name)
    binding_payload = Path(binding_path).read_bytes()
    binding_entry = report.get("species_bindings")
    if (not isinstance(binding_entry, dict)
            or binding_entry.get("path") != binding_name
            or binding_entry.get("sha256") != hashlib.sha256(binding_payload).hexdigest()):
        raise RuntimeError(
            f"biome artifact staging: production identity mismatch: {binding_name}")


def copy_biome_artifacts(src):
    """Stage the complete canonical ADR 0030 artifact group as one import pass."""
    artifacts = (
        ("ACBR", "semantic_clearance_registry.bin"),
        ("ACBO", "dynamic_bounds.bin"),
        ("ACBX", "biome_exclusions.bin"),
        ("ACBD", "biome_dressing.bin"),
    )
    names = tuple(canonical_name for _role, canonical_name in artifacts) + (
        "biome_species_bindings.json",)
    validate_biome_artifact_group(src, artifacts)
    copy_loose_artifact_group(
        src, "biome", names,
        "biome_artifacts_v1")
