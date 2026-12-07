"""Verify saved doorway materials, LODs, channels and public dependencies."""
from pathlib import Path
import sys

import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
import dungeon_lod
from import_earth_rect_door import ROOT, payload
from material_graph_edit import require_no_play_session
from verify_earth_plaster_transition import verify as verify_meshes


def verify():
    require_no_play_session('Verifying the saved rectangular doorway')
    rows = payload()
    # Newly saved imports need a registry refresh before dependency traversal.
    unreal.AssetRegistryHelpers.get_asset_registry().scan_paths_synchronous([ROOT.rstrip('/')], True)
    report = verify_meshes(rows=rows, root=ROOT)
    for name in rows:
        mesh = unreal.load_asset(ROOT+'SM_'+name)
        report[name]['lod_policy'] = dungeon_lod.check(mesh)
        for level in range(4):
            dynamic = unreal.DynamicMesh()
            _, outcome = unreal.GeometryScript_AssetUtils.copy_mesh_from_static_mesh(
                mesh, dynamic, unreal.GeometryScriptCopyMeshFromAssetOptions(),
                unreal.GeometryScriptMeshReadLOD(lod_type=unreal.GeometryScriptLODType.RENDER_DATA, lod_index=level))
            if outcome != unreal.GeometryScriptOutcomePins.SUCCESS:
                raise RuntimeError('Cannot inspect saved doorway channels: '+name)
            selectors = set()
            for triangle in range(mesh.get_num_triangles(level)):
                _, first, second, third, valid = unreal.GeometryScript_MeshQueries.get_triangle_vertex_colors(dynamic, triangle)
                if not valid:
                    raise RuntimeError('Missing saved doorway selectors: '+name)
                selectors.update(round(value.a*255) for value in (first, second, third))
            if name == 'Body' and not (128 in selectors and any(value < 100 for value in selectors)):
                raise RuntimeError('Lost earth floor/wall selectors')
    print('EARTH_RECT_DOOR_VERIFIED', report)
    return report


if __name__ == '__main__':
    verify()
