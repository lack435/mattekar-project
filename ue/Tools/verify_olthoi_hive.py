"""Read back the saved hive kit, its authored LODs and public dependency closure."""
from pathlib import Path
import json
from itertools import product
import sys
import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
from import_olthoi_hive import ROOT, SOURCE, payload
import dungeon_lod


def render_colour(colour):
    def encoded(value):
        value = min(1., max(0., value))
        return 12.92 * value if value <= .0031308 else 1.055 * value ** (1 / 2.4) - .055
    return tuple(round((encoded(value) if index < 3 else value) * 255) / 255
                 for index, value in enumerate(colour))


def verify():
    groups = payload()
    style = unreal.load_asset(ROOT + 'DA_HiveStyle')
    if not style:
        raise RuntimeError('Missing saved hive style')
    report = {}
    for name, group in groups.items():
        for piece in group['pieces']:
            authored = json.loads((SOURCE / 'Meshes' / (piece['name'] + '.json')).read_text(encoding='ascii'))['levels']
            path = ROOT + 'SM_' + piece['name']
            mesh = unreal.load_asset(path)
            if not mesh or mesh.get_num_lods() != 4:
                raise RuntimeError('Missing saved mesh/four levels: ' + path)
            counts = [mesh.get_num_triangles(i) for i in range(4)]
            if not all(a >= b > 0 for a, b in zip(counts, counts[1:])):
                raise RuntimeError('Invalid saved detail chain: ' + path)
            expected = unreal.load_asset(ROOT + 'M_' + name + '_' + piece['finish'])
            if not expected or len(mesh.static_materials) != 1 or mesh.get_material(0) != expected:
                raise RuntimeError('Incorrect saved finish: ' + path)
            problem = unreal.AcArchitectureLightingLibrary.check_dungeon_mesh_winding(mesh)
            if problem:
                raise RuntimeError(path + ': ' + problem)
            wanted = unreal.AcAuthoredMeshCollisionLibrary.get_wanted_collision_lod(mesh)
            if mesh.get_editor_property('lod_for_collision') != wanted:
                raise RuntimeError('Incorrect saved camera collision level: ' + path)
            selectors = set()
            uv_span = []
            for level in range(4):
                description = mesh.get_static_mesh_description(level)
                if not description or not description.get_vertex_instance_count():
                    raise RuntimeError('Missing editable saved level: ' + path)
                source = authored[level]
                if description.get_vertex_count() != len(source['vertices']):
                    raise RuntimeError('Saved vertex layout changed: ' + path)
                for index in range(0, len(source['vertices']), max(1, len(source['vertices']) // 100)):
                    position = description.get_vertex_position(unreal.VertexID(index))
                    if max(abs(getattr(position, c) - value) for c, value in zip(('x', 'y', 'z'), source['vertices'][index])) > .002:
                        raise RuntimeError('Saved relief changed: ' + path)
                for index in range(0, description.get_vertex_instance_count(), max(1, description.get_vertex_instance_count() // 100)):
                    vertex = unreal.VertexInstanceID(index)
                    uv = description.get_vertex_instance_uv(vertex, 0)
                    source_index = source['triangles'][(index // 3) * 3 + (0, 2, 1)[index % 3]]
                    if max(abs(getattr(uv, c) - value) for c, value in zip(('x', 'y'), source['uvs'][source_index])) > .0001:
                        raise RuntimeError('Saved UV orientation changed: ' + path)
                    uv_span.extend((uv.x, uv.y))
                expected = {}
                for point, colour in zip(source['vertices'], source['colors']):
                    expected.setdefault(tuple(round(value * 100) for value in point), set()).add((tuple(point), render_colour(colour)))
                dynamic = unreal.DynamicMesh()
                _, outcome = unreal.GeometryScript_AssetUtils.copy_mesh_from_static_mesh(
                    mesh, dynamic, unreal.GeometryScriptCopyMeshFromAssetOptions(),
                    unreal.GeometryScriptMeshReadLOD(lod_type=unreal.GeometryScriptLODType.RENDER_DATA, lod_index=level))
                if outcome != unreal.GeometryScriptOutcomePins.SUCCESS:
                    raise RuntimeError('Cannot read saved render fields: ' + path)
                for triangle in range(0, counts[level], max(1, counts[level] // 100)):
                    valid, *points = unreal.GeometryScript_MeshQueries.get_triangle_positions(dynamic, triangle)
                    _, *colours, valid_colours = unreal.GeometryScript_MeshQueries.get_triangle_vertex_colors(dynamic, triangle)
                    if not valid:
                        raise RuntimeError('Missing render fields: ' + path)
                    if not valid_colours:
                        # UE omits an all-white color buffer; VertexColor still reads white.
                        if not all(all(value == 1 for value in colour) for colour in source['colors']):
                            raise RuntimeError('Missing render colors: ' + path)
                        colours = [unreal.LinearColor(1, 1, 1, 1)] * 3
                    for point, colour in zip(points, colours):
                        position = tuple(getattr(point, c) for c in ('x', 'y', 'z'))
                        key = tuple(round(value * 100) for value in position)
                        values = tuple(getattr(colour, c) for c in ('r', 'g', 'b', 'a'))
                        candidates = (candidate for offset in product((-1, 0, 1), repeat=3)
                                      for candidate in expected.get(tuple(a + b for a, b in zip(key, offset)), ()))
                        if not any(max(abs(a - b) for a, b in zip(position, at)) < .002 and
                                   max(abs(a - b) for a, b in zip(values, candidate)) <= 1.1 / 255
                                   for at, candidate in candidates):
                            raise RuntimeError('Saved wear/attachment fields changed: ' + path + ' ' + str(key))
                        selectors.add(tuple(round(value * 255) for value in values))
            if max(uv_span) - min(uv_span) < .01 or not selectors:
                raise RuntimeError('Lost mapping or authored fields: ' + path)
            report[piece['name']] = dict(triangles=counts, **dungeon_lod.check(mesh))
    registry = unreal.AssetRegistryHelpers.get_asset_registry()
    options = unreal.AssetRegistryDependencyOptions(include_soft_package_references=True, include_hard_package_references=True)
    pending = [ROOT + 'DA_HiveStyle']
    visited = set()
    while pending:
        path = pending.pop()
        if path in visited:
            continue
        if not path.startswith('/Game/Mattekar/') or not unreal.EditorAssetLibrary.does_asset_exist(path):
            raise RuntimeError('Missing or non-public hive dependency: ' + path)
        visited.add(path)
        asset = unreal.load_asset(path)
        if isinstance(asset, unreal.Material):
            errors = unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(asset)
            if errors:
                raise RuntimeError(path + ': ' + str(errors))
        pending.extend(str(p) for p in registry.get_dependencies(path, options) or ()
                       if not str(p).startswith(('/Script/', '/Engine/')))
    result = dict(groups=len(groups), meshes=len(report), dependency_packages=len(visited), levels=report)
    print('OLTHOI_HIVE_VERIFIED', result['groups'], 'groups', result['meshes'], 'meshes',
          result['dependency_packages'], 'public packages; worst swap',
          round(max(px for data in report.values() for px in data['px_at_4k']), 3), 'px at 4K')
    return result


if __name__ == '__main__':
    verify()
