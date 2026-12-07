"""Navigation data off for authored static meshes (#4807).

Mattekar has no navigation system: the AC client moves every creature and the player. A static mesh still keeps
navigation data by default, and each saved mesh carried a UNavCollision, about 160 MB in a packaged town. Saving a
mesh under /Game/Mattekar drops it (AcBridgeCommandletsModule, AcAuthoredMeshCollision::ClearNavigationData),
whichever importer wrote it. To bring saved meshes in line, run `py <this file> [--apply] [--output <report.json>]`
in the editor (or through the pythonscript commandlet); without --apply it only reports. Logs a NAVIGATION_DATA
summary line.
"""
import os
import sys

import unreal

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from manifest_io import write_json_atomic  # noqa: E402

ROOT = "/Game/Mattekar"


def sweep(save, output=None):
    registry = unreal.AssetRegistryHelpers.get_asset_registry()
    found = registry.get_assets(unreal.ARFilter(package_paths=[ROOT], recursive_paths=True,
                                                class_paths=[unreal.TopLevelAssetPath("/Script/Engine", "StaticMesh")]))
    with_navigation = []
    for data in found:
        mesh = data.get_asset()
        if not isinstance(mesh, unreal.StaticMesh) or not mesh.get_editor_property("has_navigation_data"):
            continue
        path = mesh.get_path_name().split(".")[0]
        with_navigation.append(path)
        if not save:
            continue
        # Only the navigation flag changes, so the LOD gates (dungeon_lod, which needs the editor's static mesh
        # subsystem a commandlet lacks) have nothing to check; the C++ save guards still run on the save. The
        # save hook clears the flag and the NavCollision subobject.
        mesh.set_editor_property("has_navigation_data", False)
        if not unreal.EditorAssetLibrary.save_loaded_asset(mesh, only_if_is_dirty=False):
            raise RuntimeError("could not save " + mesh.get_path_name())
    report = {"meshes": len(found), "with_navigation": len(with_navigation), "saved": save,
              "paths": with_navigation}
    if output:
        write_json_atomic(output, report, indent=1, encoding="ascii")
    unreal.log(f"NAVIGATION_DATA meshes={report['meshes']} with_navigation={report['with_navigation']} saved={save}")
    return report


if __name__ == "__main__":
    arguments = sys.argv[1:]
    sweep("--apply" in arguments, arguments[arguments.index("--output") + 1] if "--output" in arguments else None)
