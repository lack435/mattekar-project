"""Prepare the ADR 0033 P3 Interface Art Milestone C pre-world art INSTALLED-SET Development-package smoke.

Unlike the Milestone B command-line gate (which resolves the corpus through an -AcRuntimePreWorldArtArchive
override), this installs an accepted Local set that lists the runtime pre-world art ACTX corpus as a loose
artifact. The pre-world art route is DIRECT (a standalone by-key texture route keyed by icon DID, no
SelectRoute planner), but FMattekarContentBootstrap::ResolveLooseArtifact returns a path only for an
artifact the accepted Local set admits, so a ready route under this set is installed-set-provenanced --
the exact production packaging path a zero-cook player install exercises.

The Local set carries one nominal INTERFACE_ART-family catalog record for the pre-world art family. The
direct route never resolves it (it opens the loose corpus by icon DID); the record only lets the
installed catalog declare the family, mirroring how the particle installer carries a nominal EFFECTS
record and the envcell installer a nominal ENVIRONMENT record for their corpora.
"""

from __future__ import annotations

import argparse
import hashlib
import shutil
from pathlib import Path

from tools.rendition import activation_v1 as activation
from tools.rendition import catalog_v1 as catalog
from tools.rendition import production_pack_v1 as production


ARCHIVE_NAME = "runtime-preworld-art.accontent"
RECIPE_ID = "runtime-preworld-art"


def _sha256_file(path: Path) -> bytes:
    # The pre-world art corpus is small (~17 MB), but hash it in bounded chunks anyway to match the
    # other installers and keep the Local-set packaging path uniform.
    digest = hashlib.sha256()
    with path.open("rb") as handle:
        for chunk in iter(lambda: handle.read(1 << 20), b""):
            digest.update(chunk)
    return digest.digest()


def family_specs() -> tuple[tuple[catalog.RecordSpec, ...], tuple[catalog.BundleSpec, ...]]:
    # A nominal declaration keyed by a project slug (the pre-world art corpus is a collapsed per-icon
    # family keyed by icon DID, with no single retail DAT file id of its own). The direct route never
    # resolves this record; it exists only so the installed catalog names the INTERFACE_ART family.
    target = catalog.AssetKey(
        catalog.Namespace.MATTEKAR,
        catalog.AssetKind.UI_ART,
        catalog.AssetIdentity.project_slug("runtime-preworld-art"),
    )
    object_path = "/Game/AcAssets/RuntimePreWorldArts.RuntimePreWorldArts"
    authoring = hashlib.sha256(
        b"MattekarRuntimePreWorldArtsV1\0" + object_path.encode("ascii")
    ).digest()
    record = catalog.RecordSpec(
        payload_key=target,
        target_key=target,
        family=catalog.PresentationFamily.INTERFACE_ART,
        rendition=catalog.Rendition.CLASSIC,
        expected_class="/Script/Engine.Texture2D",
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
        family_mask=1 << int(catalog.PresentationFamily.INTERFACE_ART),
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
    work = repo / "ue" / "Saved" / "Rendition" / "CPreWorldArtRouteInstall"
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
        corpus=_sha256_file(archive),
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
    print(f"ADR0033 P3 Milestone C pre-world art installed-set prepared content={content_id}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
