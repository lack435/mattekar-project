"""Verify the saved lower crossing boundaries and their mixed-LOD seams."""
from pathlib import Path
import sys

import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
import dungeon_lod
from import_earth_lower_crossing import EARTH, ROOT, payload
from material_graph_edit import require_no_play_session
from verify_earth_crossing import points
from verify_earth_plaster_transition import verify as verify_meshes


def edge(mesh, level, y, mirror=False):
    return {(round(-p.x if mirror else p.x, 3), round(p.z, 3)) for p in points(mesh, level)
            if abs(p.y-y) < .01 and 5 < p.z < 375 and abs(p.x) < 270}


def verify():
    require_no_play_session('Verifying the saved lower crossing boundaries')
    rows = payload()
    unreal.AssetRegistryHelpers.get_asset_registry().scan_paths_synchronous([ROOT.rstrip('/')], True)
    report = verify_meshes(rows=rows, root=ROOT)
    assets = {name: unreal.load_asset(ROOT+'SM_'+name) for name in rows}
    mouth = unreal.load_asset(EARTH+'Crossing/SM_EarthMouth')
    chamber = unreal.load_asset(EARTH+'Crossing/SM_Chamber')
    if not mouth or not chamber:
        raise RuntimeError('The shared saved crossing kit is required')
    reference = edge(mouth, 0, 500)
    inner = edge(mouth, 0, 433.5)
    if min(len(reference), len(inner)) < 30:
        raise RuntimeError('The accepted crossing seam ring is unavailable')
    for level in range(4):
        if not reference.issubset(edge(assets['AlcoveEarth'], level, 500, mirror=True)):
            raise RuntimeError('Saved alcove and crossing mouth crack at mixed LODs')
        if not inner.issubset(edge(assets['NativeMouth'], level, 433.5)):
            raise RuntimeError('Saved retained-room mouth loses the fixed chamber ring')
        if not inner.issubset(edge(chamber, level, 433.5)):
            raise RuntimeError('Saved chamber loses the accepted shared mouth ring')
    for name, mesh in assets.items():
        report[name]['lod_policy'] = dungeon_lod.check(mesh)
        for level in range(4):
            dynamic = unreal.DynamicMesh()
            _, outcome = unreal.GeometryScript_AssetUtils.copy_mesh_from_static_mesh(
                mesh, dynamic, unreal.GeometryScriptCopyMeshFromAssetOptions(),
                unreal.GeometryScriptMeshReadLOD(lod_type=unreal.GeometryScriptLODType.RENDER_DATA, lod_index=level))
            if outcome != unreal.GeometryScriptOutcomePins.SUCCESS:
                raise RuntimeError('Cannot inspect saved lower crossing channels: '+name)
            floor = wall = False
            for triangle in range(mesh.get_num_triangles(level)):
                _, first, second, third, valid = unreal.GeometryScript_MeshQueries.get_triangle_vertex_colors(dynamic, triangle)
                if not valid:
                    raise RuntimeError('Missing saved lower crossing selectors: '+name)
                for color in (first, second, third):
                    floor |= abs(color.a-.5) < .005
                    wall |= color.a < .4
                if floor and wall:
                    break
            if not floor or not wall:
                raise RuntimeError('Lost lower crossing floor/wall selectors: '+name)
    print('EARTH_LOWER_CROSSING_VERIFIED', report, 'mixed-LOD seams match the shared crossing')
    return report


if __name__ == '__main__':
    verify()
