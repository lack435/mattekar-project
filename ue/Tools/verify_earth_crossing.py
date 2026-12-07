"""Verify saved crossing payload, channels, public closure and fixed joins."""
from pathlib import Path
import sys

import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
import dungeon_lod
from import_earth_crossing import ROOT, payload
from material_graph_edit import require_no_play_session
from verify_earth_plaster_transition import verify as verify_meshes


def points(mesh, level):
    description = mesh.get_static_mesh_description(level)
    return [description.get_vertex_position(unreal.VertexID(index))
            for index in range(description.get_vertex_count())]


def verify():
    require_no_play_session('Verifying the saved four-way earth kit')
    rows = payload()
    result = verify_meshes(rows=rows, root=ROOT)
    assets = {name: unreal.load_asset(ROOT+'SM_'+name) for name in rows}
    chamber = [points(assets['Chamber'], level) for level in range(4)]
    reference = None
    for name in ('EarthMouth', 'PlasterMouth'):
        for level in range(4):
            ring = {(round(p.x, 3), round(p.z, 3)) for p in points(assets[name], level)
                    if abs(p.y-433.5) < .01 and 5 < p.z < 375 and abs(p.x) < 270}
            # Closed backing can cross this slice away from the visible edge.
            # Require every reference edge vertex, allowing those extra points.
            if len(ring) < 30 or (reference is not None and not reference.issubset(ring)):
                raise RuntimeError('Missing or changing saved chamber mouth: '+name)
            if reference is None:
                reference = ring
            for other in chamber:
                edge = [(p.x, p.z) for p in other if abs(p.y-433.5) < .01]
                if any(not any(abs(x-a) < .05 and abs(z-b) < .05 for a, b in edge) for x, z in reference):
                    raise RuntimeError('Saved mixed-LOD chamber/mouth crack: '+name)
    for name, mesh in assets.items():
        result[name]['lod_policy'] = dungeon_lod.check(mesh)
        for level in range(4):
            dynamic = unreal.DynamicMesh()
            _, outcome = unreal.GeometryScript_AssetUtils.copy_mesh_from_static_mesh(
                mesh, dynamic, unreal.GeometryScriptCopyMeshFromAssetOptions(),
                unreal.GeometryScriptMeshReadLOD(lod_type=unreal.GeometryScriptLODType.RENDER_DATA, lod_index=level))
            if outcome != unreal.GeometryScriptOutcomePins.SUCCESS:
                raise RuntimeError('Cannot inspect crossing selectors: '+name)
            floor = wall = False
            for triangle in range(mesh.get_num_triangles(level)):
                _, first, second, third, valid = unreal.GeometryScript_MeshQueries.get_triangle_vertex_colors(dynamic, triangle)
                if not valid:
                    raise RuntimeError('Missing saved crossing selectors: '+name)
                for color in (first, second, third):
                    floor |= abs(color.a-.5) < .005
                    wall |= color.a < .4
                if floor and wall:
                    break
            if not floor or not wall:
                raise RuntimeError('Lost crossing floor/wall selectors: '+name)
    print('EARTH_CROSSING_VERIFIED', result, 'fixed joins across all LODs')
    return result


if __name__ == '__main__':
    verify()
