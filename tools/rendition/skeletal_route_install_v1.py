"""Prepare the ADR 0033 P3 Milestone C runtime-skeletal INSTALLED-SET Development-package smoke.

Unlike the Milestone B command-line gate (self-contained route provenance derived from the
configured archive), this installs an accepted Local set that lists the runtime-skeletal archive
as a loose artifact. The character presentation domain then binds the runtime route to the Local
content id and the recorded artifact hash (installed-set provenance), exactly as the setup-mesh
route already does. The Local set also carries a CHARACTERS-family catalog record for the slice
Setup so the installed catalog declares the skeletal character target; the runtime route itself is
self-contained and does not consume that record.
"""

from __future__ import annotations

import argparse
import hashlib
import shutil
from pathlib import Path

from tools.rendition import activation_v1 as activation
from tools.rendition import catalog_v1 as catalog
from tools.rendition import production_pack_v1 as production


SETUP_DID = 0x02000001
SETUP_KEY = f"0x{SETUP_DID:08X}"
MOTION_KEY = 0x003D0005
# Zero-cook world-art A2a: the gate's nominal catalog still names the single representative Setup, but
# it now resolves against the broadened rig corpus (which carries 0x02000001 among every skeletal Setup).
ARCHIVE_NAME = "runtime-rig-corpus.accontent"
RECIPE_ID = "runtime-skeletal-first-slice"


def family_specs() -> tuple[tuple[catalog.RecordSpec, ...], tuple[catalog.BundleSpec, ...]]:
    target = catalog.AssetKey(
        catalog.Namespace.AC_PORTAL,
        catalog.AssetKind.SETUP,
        catalog.AssetIdentity.did32(SETUP_DID),
    )
    # The runtime route is self-contained, so this cooked path is a nominal declaration only; it is
    # never resolved or loaded (the CHARACTERS record just names the skeletal character target).
    object_path = "/Game/AcAssets/RuntimeSkeletalCharacter.RuntimeSkeletalCharacter"
    authoring = hashlib.sha256(
        b"MattekarRuntimeSkeletalCharacterV1\0" + SETUP_KEY.encode("ascii") + b"\0" +
        object_path.encode("ascii")
    ).digest()
    record = catalog.RecordSpec(
        payload_key=target,
        target_key=target,
        family=catalog.PresentationFamily.CHARACTERS,
        rendition=catalog.Rendition.CLASSIC,
        expected_class="/Script/Engine.SkeletalMesh",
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
        family_mask=1 << int(catalog.PresentationFamily.CHARACTERS),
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
    work = repo / "ue" / "Saved" / "Rendition" / "CSkeletalRouteInstall"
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
    print(f"ADR0033 P3 Milestone C skeletal installed-set prepared content={content_id}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
