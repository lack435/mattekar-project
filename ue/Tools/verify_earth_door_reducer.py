"""Verify the saved reducer geometry, channels, shader and public dependency closure."""
from pathlib import Path
import math
import sys

import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
from import_earth_door_reducer import ROOT, payload
from material_graph_edit import require_no_play_session
from verify_earth_plaster_transition import verify as verify_meshes
from verify_earth_tunnel import inner_edge, mouth_plane_points, polyline_distance


def verify_earth_mouth_seam():
    outlet = unreal.load_asset(ROOT.rsplit('DoorReducer/', 1)[0]+'SM_Outlet')
    mouth = unreal.load_asset(ROOT+'SM_Part0Earth')
    rings = [inner_edge(mouth_plane_points(outlet, level)) for level in range(4)]
    edges = []
    for level in range(4):
        description = mouth.get_static_mesh_description(level)
        points = {}
        for index in range(description.get_vertex_count()):
            point = description.get_vertex_position(unreal.VertexID(index))
            if abs(point.y+500) < .01 and point.z > 210:
                points[(round(point.x, 2), round(point.z, 2))] = (point.x, point.z)
        edges.append(inner_edge(sorted(points.values(), key=lambda p: math.atan2(p[1]-120, p[0]))))
    worst = 0.
    for ring in rings:
        for edge in edges:
            if len(ring) < 8 or len(edge) < 8:
                raise RuntimeError('Missing saved earth mouth boundary')
            worst = max(worst, *(polyline_distance(p, ring) for p in edge if p[1] > 250),
                        *(polyline_distance(p, edge) for p in ring if p[1] > 250))
    if worst > .05:
        raise RuntimeError('Saved earth mouth and outlet part by %.3f cm' % worst)
    print('EARTH_REDUCER_MOUTH_SEAM_CM', round(worst, 5))


def verify():
    require_no_play_session('Verifying the saved earth doorway reducer')
    rows = payload()
    result = verify_meshes(rows=rows, root=ROOT)
    for name in rows:
        mesh = unreal.load_asset(ROOT+'SM_'+name)
        for level in range(4):
            dynamic = unreal.DynamicMesh()
            _, outcome = unreal.GeometryScript_AssetUtils.copy_mesh_from_static_mesh(
                mesh, dynamic, unreal.GeometryScriptCopyMeshFromAssetOptions(),
                unreal.GeometryScriptMeshReadLOD(lod_type=unreal.GeometryScriptLODType.RENDER_DATA, lod_index=level))
            if outcome != unreal.GeometryScriptOutcomePins.SUCCESS:
                raise RuntimeError('Cannot inspect reducer render channels: '+name)
            floor = wall = False
            needs_floor = name in ('Part0', 'Part0Earth', 'Part2', 'Part3')
            for triangle in range(mesh.get_num_triangles(level)):
                _, first, second, third, valid = unreal.GeometryScript_MeshQueries.get_triangle_vertex_colors(dynamic, triangle)
                if not valid:
                    raise RuntimeError('Missing reducer vertex colors: '+name)
                for color in (first, second, third):
                    floor |= abs(color.a-.5) < .005
                    wall |= color.a < .4
                if wall and (floor or not needs_floor):
                    break
            if not wall or (needs_floor and not floor):
                raise RuntimeError('Lost earth/floor selector in '+name+' LOD'+str(level))
    verify_earth_mouth_seam()
    print('EARTH_REDUCER_VERIFIED', result)
    return result


if __name__ == '__main__':
    verify()
