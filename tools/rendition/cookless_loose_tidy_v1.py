"""The cookless export's loose-root tidy (#4455, #4666, #8044): retired paths and a player cache's
editor sidecars are pruned, contract files and known byproducts stay, anything else is reported."""

from __future__ import annotations

import fnmatch
import os
import stat
from pathlib import Path

from tools.rendition import activation_v1 as activation
from tools.rendition import compact_files_v1
from tools.rendition import production_pack_v1 as production
from tools.rendition import shared_archives_v1 as shared_archives


# Paths, relative to the loose root, that an earlier export wrote and this one no longer does: Local
# contract files that left RUNTIME_LOOSE_FILES, and byproducts of steps that were retired or moved
# into a Base tier. The export never overwrites them, so without a prune they stay on disk
# indefinitely (a developer's ue/Content/AcAssets, a player's cache\AcAssets), where a stale copy can
# hide a producer that is gone (#4455; the wide Olthoi rooms hid their failed install that way,
# #1690). When an entry leaves RUNTIME_LOOSE_FILES, add it here.
RETIRED_LOOSE_PATHS = (
    "landblock_envcell_sweep.bin",                  # #4449: dungeon courses sweep at run time
    "landblock_olthoi_wide_rooms.bin",              # #4432: wide rooms generate at run time
    "runtime-restored-skins.accontent",             # #2722: per-part outfits replaced fused skins
    "runtime-restored-skins.json",
    "payload/environment/biome/biome_town_wear_catalog_v1.json",   # #2620: a Base tier now
    "payload/environment/biome/biome_town_wear_v1.acbw",
    "payload/environment/biome/biome_compact_coverage.acbc",       # #1295: a Base tier now
    "payload/environment/biome/biome_compact_coverage_report_v1.json",
    "biome_scenery_footprint_report_v1.json",       # no longer written by the footprint export
    "_biome_compact_a0b0",                          # scratch folder of the retired compact bake
)

# Top-level names the export writes beside RUNTIME_LOOSE_FILES and its declared step outputs:
# datpipe's diagnostic sidecars and reports. Anything else at the top of the loose root is reported,
# not deleted (another tool, such as the legacy UE importer, may own it).
# The editor glTF sidecars among them, which a player cache no longer receives (#8044).
EDITOR_SIDECAR_PATTERNS = (
    "envcell_0x*.bin", "envcell_0x*.gltf", "gfxobj_0x*.bin", "gfxobj_0x*.gltf",
    "envcell_surfaces.bin", "envcell_surfaces.gltf", "textures",
)
EXPORT_BYPRODUCT_PATTERNS = (
    *EDITOR_SIDECAR_PATTERNS,
    "ambient_coverage.json", "interface_coverage.json", "surface_response_coverage.json",
    "terrain_world.json", "biome_production_source_v1.json", "water_reconstruction_source_v1.json",
)


def _strictly_inside(root: Path, path: Path) -> bool:
    """Whether path resolves to something below root (not root itself, not elsewhere)."""
    root_real, path_real = os.path.realpath(root), os.path.realpath(path)
    try:
        return path_real != root_real and os.path.commonpath([root_real, path_real]) == root_real
    except ValueError:  # another drive
        return False


def _is_link(path: Path) -> bool:
    """A symlink or any Windows reparse point, from lstat (Path.is_junction is 3.12+; #8692)."""
    try:
        status = os.lstat(path)
    except (FileNotFoundError, NotADirectoryError):
        return False
    return stat.S_ISLNK(status.st_mode) or bool(
        getattr(status, "st_file_attributes", 0) & stat.FILE_ATTRIBUTE_REPARSE_POINT)


def prune_retired_loose_paths(loose_root: Path, retired=RETIRED_LOOSE_PATHS) -> list[str]:
    """Delete the retired paths under loose_root; returns the ones removed.

    Never touches a current contract file, anything that resolves outside loose_root, or a link (a
    junction or symlink is reported and left alone). A path that cannot be removed is reported and
    kept: the reconcile itself does not depend on it."""
    loose_root = Path(loose_root)
    current = set(production.RUNTIME_LOOSE_FILES)
    removed = []
    for name in retired:
        if name in current:
            print(f"[cookless] WARNING: {name} is retired and in RUNTIME_LOOSE_FILES; kept")
            continue
        path = loose_root / name
        if not os.path.lexists(path):
            continue
        # Any link on the way (a junctioned payload folder, say) would redirect the delete.
        on_the_way = [loose_root.joinpath(*Path(name).parts[:depth])
                      for depth in range(1, len(Path(name).parts) + 1)]
        if any(_is_link(step) for step in on_the_way):
            print(f"[cookless] WARNING: retired {name} is or lies under a link; left in place")
            continue
        if not _strictly_inside(loose_root, path):
            print(f"[cookless] WARNING: retired {name} is outside the loose root; left in place")
            continue
        try:
            if path.is_dir():
                activation.remove_tree(path)
            else:
                activation.remove_name(path)
        except OSError as exc:
            print(f"[cookless] WARNING: could not remove retired {name}: {exc}")
            continue
        removed.append(name)
    return removed


def unrecognized_loose_entries(loose_root: Path, steps=()) -> list[str]:
    """Top-level entries of loose_root that neither the Local contract, a step's declared output nor
    a known export byproduct accounts for, sorted."""
    loose_root = Path(loose_root)
    known = {name.split("/", 1)[0] for name in production.RUNTIME_LOOSE_FILES}
    known.add(shared_archives.SHARED_DIRECTORY)
    for step in steps:
        for output in step.outputs:
            try:
                known.add(Path(output).relative_to(loose_root).parts[0])
            except ValueError:
                pass  # written outside the loose root (the export source folder)
    unknown = []
    with os.scandir(loose_root) as entries:
        for entry in entries:
            if entry.name in known or entry.name.startswith("."):
                continue
            if any(fnmatch.fnmatchcase(entry.name, pattern) for pattern in EXPORT_BYPRODUCT_PATTERNS):
                continue
            unknown.append(entry.name)
    return sorted(unknown)


def _editor_sidecars(loose_root: Path) -> list[str]:
    with os.scandir(loose_root) as entries:
        return sorted(entry.name for entry in entries
                      if any(fnmatch.fnmatchcase(entry.name, pattern) for pattern in EDITOR_SIDECAR_PATTERNS))


def tidy_loose_root(loose_root: Path, steps=(), *, player_cache=False) -> None:
    """For a player cache (an installed game's, or the one a developer's custom world is prepared in) compress
    the large files; prune the retired paths and, for a player cache, the editor sidecars an older export left;
    then report what else the export does not account for. Advisory: a failure here is reported and never fails
    the export."""
    try:
        if player_cache:
            compact_files_v1.compact_files(loose_root)
        removed = prune_retired_loose_paths(loose_root)
        sidecars = (prune_retired_loose_paths(loose_root, _editor_sidecars(loose_root))
                    if player_cache else [])
        unknown = unrecognized_loose_entries(loose_root, steps)
    except OSError as exc:
        print(f"[cookless] WARNING: could not tidy the loose root {loose_root}: {exc}")
        return
    if removed:
        print(f"[cookless] removed {len(removed)} retired loose file(s): {', '.join(removed)}",
              flush=True)
    if sidecars:
        print(f"[cookless] removed {len(sidecars)} editor glTF sidecar(s) a player cache does not use",
              flush=True)
    if unknown:
        shown = ", ".join(unknown[:10]) + (f" (+{len(unknown) - 10} more)" if len(unknown) > 10 else "")
        print(f"[cookless] WARNING: {len(unknown)} loose file(s) in {loose_root} that this export does "
              f"not produce: {shown}. If one was retired from the Local contract, add it to "
              "RETIRED_LOOSE_PATHS.", flush=True)
