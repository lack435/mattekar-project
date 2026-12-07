"""Prepare the ADR 0033 P3 sound Milestone C runtime-wave INSTALLED-SET Development-package smoke.

Unlike the Milestone B command-line gate (which resolves the corpus through an -AcRuntimeSoundArchive
override), this installs an accepted Local set that lists the runtime sound corpus as a loose
artifact. The sound rendition route is a SelectRoute route (like skeletal): ConfigureRuntimeSoundArchive
binds the exact-artifact PackContentId/Sha256 from the accepted Local set that admits the corpus, so a
ready route under this set is installed-set-provenanced -- the exact production packaging path a
zero-cook player install exercises.

The Local set carries one nominal AUDIO_SOURCES-family catalog record for the sound runtime-wave
family. The self-contained route never resolves it (it opens the loose corpus by name and builds the
requested wave record from it); the record only lets the installed catalog declare the family,
mirroring how the envcell installer carries a nominal ENVIRONMENT record for its corpus.
"""

from __future__ import annotations

import argparse
import hashlib
import shutil
from pathlib import Path

from tools.rendition import activation_v1 as activation
from tools.rendition import catalog_v1 as catalog
from tools.rendition import production_pack_v1 as production


ARCHIVE_NAME = "runtime-sounds.accontent"
RECIPE_ID = "runtime-sounds"


def family_specs() -> tuple[tuple[catalog.RecordSpec, ...], tuple[catalog.BundleSpec, ...]]:
    # A nominal declaration keyed by a project slug (the runtime sound corpus is a collapsed per-wave
    # family keyed by wave id, with no single retail DAT file id of its own). The self-contained
    # rendition route never resolves this record; it exists only so the installed catalog names the
    # AUDIO_SOURCES family.
    target = catalog.AssetKey(
        catalog.Namespace.MATTEKAR,
        catalog.AssetKind.WAVE,
        catalog.AssetIdentity.project_slug("runtime-sounds"),
    )
    object_path = "/Game/AcAssets/RuntimeSounds.RuntimeSounds"
    authoring = hashlib.sha256(
        b"MattekarRuntimeSoundsV1\0" + object_path.encode("ascii")
    ).digest()
    record = catalog.RecordSpec(
        payload_key=target,
        target_key=target,
        family=catalog.PresentationFamily.AUDIO_SOURCES,
        rendition=catalog.Rendition.CLASSIC,
        expected_class="/Script/Engine.SoundWave",
        paths=(object_path,),
        bundle_key=target,
        source_hash=hashlib.sha256(ARCHIVE_NAME.encode("ascii")).digest(),
        authoring_hash=authoring,
        recipe_id=RECIPE_ID,
        recipe_revision=1,
        provenance=catalog.ProvenanceKind.DERIVED_DAT,
        license_id="local-dat",
    )
    bundle = catalog.BundleSpec(
        key=target,
        rendition=catalog.Rendition.CLASSIC,
        family_mask=1 << int(catalog.PresentationFamily.AUDIO_SOURCES),
        members=(catalog.BundleMemberSpec(record.core_id()),),
        recipe_id=RECIPE_ID,
        recipe_revision=1,
    )
    return (record,), (bundle,)


def build_catalog(output_path: Path) -> Path:
    records, bundles = family_specs()
    output_path.parent.mkdir(parents=True, exist_ok=True)
    output_path.write_bytes(catalog.build_catalog(records, bundles).data)
    return output_path


def prepare_content_root(repo: Path, content_root: Path) -> str:
    content_root = content_root.resolve()
    staged_paks = content_root / "Paks"
    source_base = repo / "ue" / "Content" / "Mattekar" / "Rendition" / "Base"
    base_id = production.publish_base_identity(
        source_root=source_base,
        installed_paks=staged_paks,
        destination_root=content_root / "Mattekar" / "Rendition" / "Base",
    )
    work = repo / "ue" / "Saved" / "Rendition" / "CSoundRouteInstall"
    catalog_path = build_catalog(work / "rendition_catalog.bin")
    loose_root = repo / "ue" / "Content" / "AcAssets"
    archive = loose_root / ARCHIVE_NAME
    # The whole shared runtime loose set must exist before assembly (see RUNTIME_LOOSE_FILES).
    production.require_runtime_loose_files(loose_root)
    generation = production.next_generation(
        content_root / "Mattekar" / "Rendition" / "Local")
    candidate = production.assemble_local_candidate(
        catalog_path=catalog_path,
        loose_root=loose_root,
        work_root=work,
        built_against_base_content_id=base_id,
        corpus=hashlib.sha256(archive.read_bytes()).digest(),
        commit_generation=generation,
    )

    def retire_fixed_local_containers() -> None:
        production.retire_fixed_local_containers(staged_paks)

    result = activation.activate(
        content_root / "Mattekar" / "Rendition" / "Local",
        candidate.install,
        candidate.sources,
        before_pointer_commit=retire_fixed_local_containers,
    )
    return result.active.content_id


def prepare(repo: Path, stage: Path) -> str:
    stage = stage.resolve()
    built_exe = repo / "ue" / "Binaries" / "Win64" / "Mattekar.exe"
    staged_exe = stage / "Mattekar" / "Binaries" / "Win64" / "Mattekar.exe"
    if not built_exe.is_file() or not staged_exe.parent.is_dir():
        raise production.ProductionPackError("Development game binary or staged root is missing")
    shutil.copy2(built_exe, staged_exe)
    return prepare_content_root(repo, stage / "Mattekar" / "Content")


def main() -> int:
    parser = argparse.ArgumentParser()
    destination = parser.add_mutually_exclusive_group(required=True)
    destination.add_argument("--stage", type=Path)
    destination.add_argument("--project-content", type=Path)
    parser.add_argument("--repo", type=Path, default=Path(__file__).resolve().parents[2])
    args = parser.parse_args()
    content_id = (prepare(args.repo.resolve(), args.stage)
                  if args.stage is not None else
                  prepare_content_root(args.repo.resolve(), args.project_content))
    print(f"ADR0033 P3 Milestone C sound installed-set prepared content={content_id}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
