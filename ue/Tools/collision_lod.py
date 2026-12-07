"""Collision LOD for authored static meshes (#3510).

Collision here is query-only presentation (camera, weather shelter, audio occlusion, picking:
ue/Plugins/AcBridge/.../Util/AcMeshCollision.h); the AC client owns gameplay physics. A mesh's
triangle body is cooked from its LOD for collision, which UE defaults to LOD0; on the big buildings
that copy was ~40% of the cooked package. The rule that picks a coarser LOD lives in C++
(AcAuthoredMeshCollision::WantedCollisionLod), which the save-time validator enforces.

Saving a mesh under /Game/Mattekar/Rendition in the editor applies the rule (#3891,
AcBridgeCommandletsModule), whichever importer wrote it; apply(mesh) sets it before the save, for a
script that reads the value back first. To bring saved meshes in line without a rebuild, run
`py <this file> [--apply] [--output <report.json>]` in the editor (or through the pythonscript
commandlet); without --apply it only reports. Logs a COLLISION_LOD summary line.
"""
import sys

import unreal

import dungeon_lod
from manifest_io import write_json_atomic

ROOT = "/Game/Mattekar/Rendition"


def apply(mesh):
    """Set the mesh's collision LOD by the rule; True when it changed (the caller saves)."""
    wanted = unreal.AcAuthoredMeshCollisionLibrary.get_wanted_collision_lod(mesh)
    if wanted == mesh.get_editor_property("lod_for_collision"):
        return False
    mesh.set_editor_property("lod_for_collision", wanted)
    return True


# The rule keeps the current LOD for a mesh with one LOD or under this many LOD0 triangles
# (MinCollisionLodTriangles in AcAuthoredMeshCollision.cpp), so the sweep skips those from their
# registry tags without loading them: a load builds a mesh the DDC lacks, minutes for a big set.
MIN_COLLISION_LOD_TRIANGLES = 10000


def _rule_keeps(data):
    """True when the registry tags show the rule cannot change this mesh; False when unknown."""
    lods = data.get_tag_value("LODs")
    triangles = data.get_tag_value("Triangles")
    if not lods or not triangles:
        return False
    try:
        return int(lods) <= 1 or int(triangles) < MIN_COLLISION_LOD_TRIANGLES
    except ValueError:
        return False


def sweep(save, output=None):
    registry = unreal.AssetRegistryHelpers.get_asset_registry()
    found = registry.get_assets(unreal.ARFilter(package_paths=[ROOT], recursive_paths=True,
                                                class_paths=[unreal.TopLevelAssetPath("/Script/Engine", "StaticMesh")]))
    changed = []
    loaded = 0
    for data in found:
        if _rule_keeps(data):
            continue
        loaded += 1
        mesh = data.get_asset()
        if not isinstance(mesh, unreal.StaticMesh):
            continue
        before = mesh.get_editor_property("lod_for_collision")
        if apply(mesh):
            after = mesh.get_editor_property("lod_for_collision")
            changed.append({"path": mesh.get_path_name().split(".")[0], "from": before, "to": after,
                            "triangles_from": mesh.get_num_triangles(before),
                            "triangles_to": mesh.get_num_triangles(after)})
            if save:
                dungeon_lod.enforce(mesh)
                if not unreal.EditorAssetLibrary.save_loaded_asset(mesh, only_if_is_dirty=False):
                    raise RuntimeError("could not save " + mesh.get_path_name())
    report = {"meshes": len(found), "loaded": loaded, "changed": len(changed), "saved": save,
              "triangles_removed": sum(c["triangles_from"] - c["triangles_to"] for c in changed),
              "changes": changed}
    if output:
        write_json_atomic(output, report, indent=1, encoding="ascii")
    unreal.log(f"COLLISION_LOD meshes={report['meshes']} loaded={loaded} changed={report['changed']} saved={save} "
               f"triangles_removed={report['triangles_removed']}")
    return report


if __name__ == "__main__":
    arguments = sys.argv[1:]
    sweep("--apply" in arguments, arguments[arguments.index("--output") + 1] if "--output" in arguments else None)
