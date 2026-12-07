"""Prepare the ADR 0033 P3 Development-package runtime cursor route smoke install.

The cursors slice is the last per-player cook-blocker. Like the runtime pre-world art, particle,
and envcell routes it installs no Local set at this milestone: the runtime cursor corpus (the ACTX
archive runtime-cursors.accontent plus its runtime-cursors.json manifest) is handed to the packaged
proof on the command line (`-AcRuntimeCursorArchive=` / `-AcRuntimeCursorManifest=`). The only staging
steps are copying the freshly built Development game binary into the staged tree and re-publishing the
Base identity so the packaged client boots against the current Base (the direct cursor route needs no
representation-policy row of its own).
"""

from __future__ import annotations

import argparse
import shutil
from pathlib import Path

from tools.rendition import production_pack_v1 as production


def prepare_content_root(repo: Path, content_root: Path) -> str:
    content_root = content_root.resolve()
    staged_paks = content_root / "Paks"
    source_base = repo / "ue" / "Content" / "Mattekar" / "Rendition" / "Base"
    return production.publish_base_identity(
        source_root=source_base,
        installed_paks=staged_paks,
        destination_root=content_root / "Mattekar" / "Rendition" / "Base",
    )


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
    base_id = (prepare(args.repo.resolve(), args.stage)
               if args.stage is not None else
               prepare_content_root(args.repo.resolve(), args.project_content))
    print(f"ADR0033 P3 cursor route package smoke prepared base={base_id}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
