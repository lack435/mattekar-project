"""Read saved tunnel geometry, fields, shaders, useful LODs and public dependencies."""
from pathlib import Path
from itertools import product
import json
import sys
import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
from import_olthoi_tunnel import ROOT, SOURCE, payload, split_roof_caps
from verify_olthoi_hive import render_colour
import dungeon_lod


def verify(source=SOURCE):
    profiles = payload(source)
    report = {}
    pending = [ROOT+'M_infill']
    for pieces in profiles.values():
        for piece in pieces:
            path = ROOT+'SM_'+piece['name']
            mesh = unreal.load_asset(path)
            if not mesh or mesh.get_num_lods() != 4:
                raise RuntimeError('Missing tunnel/four detail levels: '+path)
            material = unreal.load_asset(ROOT+'M_'+piece['role'])
            if not material or len(mesh.static_materials) != 1 or mesh.get_material(0) != material:
                raise RuntimeError('Wrong saved tunnel finish: '+path)
            if material.get_editor_property('dithered_lod_transition'):
                raise RuntimeError('Architecture must use measured non-dithered swaps: '+path)
            problem = unreal.AcArchitectureLightingLibrary.check_dungeon_mesh_winding(mesh)
            if problem:
                raise RuntimeError(path+': '+problem)
            wanted_collision = unreal.AcAuthoredMeshCollisionLibrary.get_wanted_collision_lod(mesh)
            if mesh.get_editor_property('lod_for_collision') != wanted_collision:
                raise RuntimeError('Wrong camera collision detail: '+path)
            counts = [mesh.get_num_triangles(level) for level in range(4)]
            if not all(a >= b > 0 for a, b in zip(counts, counts[1:])):
                raise RuntimeError('Invalid tunnel detail chain: '+path)
            levels = json.loads((source/'Meshes'/(piece['name']+'.json')).read_text())['levels']
            for level, authored in enumerate(levels):
                if piece['role'] == 'bed':
                    authored = split_roof_caps(authored)
                description = mesh.get_static_mesh_description(level)
                if not description or description.get_vertex_count() != len(authored['vertices']):
                    raise RuntimeError('Saved tunnel vertex layout changed: '+path)
                for index in range(0, len(authored['vertices']), max(1, len(authored['vertices'])//100)):
                    point = description.get_vertex_position(unreal.VertexID(index))
                    if max(abs(getattr(point, axis)-value) for axis, value in zip(('x', 'y', 'z'), authored['vertices'][index])) > .002:
                        raise RuntimeError('Saved tunnel relief changed: '+path)
                for index in range(0, description.get_vertex_instance_count(), max(1, description.get_vertex_instance_count()//100)):
                    vertex = unreal.VertexInstanceID(index)
                    source_index = authored['triangles'][index//3*3+(0, 2, 1)[index%3]]
                    uv = description.get_vertex_instance_uv(vertex, 0)
                    if max(abs(getattr(uv, axis)-value) for axis, value in zip(('x', 'y'), authored['uvs'][source_index])) > .0001:
                        raise RuntimeError('Saved metric UVs changed: '+path)
                dynamic = unreal.DynamicMesh()
                _, outcome = unreal.GeometryScript_AssetUtils.copy_mesh_from_static_mesh(mesh, dynamic,
                    unreal.GeometryScriptCopyMeshFromAssetOptions(), unreal.GeometryScriptMeshReadLOD(
                        lod_type=unreal.GeometryScriptLODType.RENDER_DATA, lod_index=level))
                if outcome != unreal.GeometryScriptOutcomePins.SUCCESS:
                    raise RuntimeError('Cannot read render fields: '+path)
                expected = {}
                for point, colour in zip(authored['vertices'], authored['colors']):
                    expected.setdefault(tuple(round(x*100) for x in point), set()).add(render_colour(colour))
                for triangle in range(0, counts[level], max(1, counts[level]//80)):
                    valid, *points = unreal.GeometryScript_MeshQueries.get_triangle_positions(dynamic, triangle)
                    _, *colours, valid_colours = unreal.GeometryScript_MeshQueries.get_triangle_vertex_colors(dynamic, triangle)
                    if not valid or not valid_colours:
                        raise RuntimeError('Missing render fields: '+path)
                    for point, colour in zip(points, colours):
                        key = tuple(round(getattr(point, axis)*100) for axis in ('x', 'y', 'z'))
                        candidates = (value for offset in product((-1, 0, 1), repeat=3)
                                      for value in expected.get(tuple(a+b for a, b in zip(key, offset)), ()))
                        if not any(max(abs(getattr(colour, axis)-value) for axis, value in zip(('r', 'g', 'b', 'a'), wanted)) <= 1.1/255
                                   for wanted in candidates):
                            raise RuntimeError('Saved render growth fields changed: '+path)
            report[piece['name']] = dict(triangles=counts, **dungeon_lod.check(mesh))
            pending.append(path)
    registry = unreal.AssetRegistryHelpers.get_asset_registry()
    options = unreal.AssetRegistryDependencyOptions(include_soft_package_references=True, include_hard_package_references=True)
    visited = set()
    while pending:
        path = pending.pop()
        if path in visited:
            continue
        if not path.startswith('/Game/Mattekar/') or not unreal.EditorAssetLibrary.does_asset_exist(path):
            raise RuntimeError('Missing/non-public tunnel dependency: '+path)
        visited.add(path)
        asset = unreal.load_asset(path)
        if isinstance(asset, unreal.Material):
            errors = unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(asset)
            if errors:
                raise RuntimeError(path+': '+str(errors))
        pending.extend(str(p) for p in registry.get_dependencies(path, options) or ()
                       if not str(p).startswith(('/Script/', '/Engine/')))
    result = dict(profiles=len(profiles), meshes=len(report), public_packages=len(visited), levels=report)
    print('OLTHOI_TUNNEL_VERIFIED', result['profiles'], result['meshes'], result['public_packages'],
          'worst swap', max(px for level in report.values() for px in level['px_at_4k']), 'px at 4K')
    return result


if __name__ == '__main__':
    verify()
