"""Verify the saved connector payload, semantics, authored LODs and public closure."""
import json
from pathlib import Path
import sys

import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
from import_earth_plaster_transition import EARTH, FINISHES, ROOT, payload


def verify(*, rows=None, root=ROOT):
    rows = payload() if rows is None else rows
    report = {}
    for name, row in rows.items():
        mesh = unreal.load_asset(root + 'SM_' + name)
        if not isinstance(mesh, unreal.StaticMesh) or mesh.get_num_lods() != 4:
            raise RuntimeError('Missing saved earth/plaster mesh or authored LODs: ' + name)
        counts = [mesh.get_num_triangles(level) for level in range(4)]
        if counts != row['triangles']:
            raise RuntimeError('Saved triangle chain differs from the source: ' + name)
        slots = [str(slot.material_slot_name) for slot in mesh.static_materials]
        roles = row['materials']
        if len(slots) != len(roles) or (len(roles) > 1 and sorted(slots) != sorted(roles)):
            raise RuntimeError('Saved semantic sections differ: ' + name)
        if any(mesh.get_num_sections(level) != len(roles) for level in range(4)):
            raise RuntimeError('An authored material section was lost in an LOD: ' + name)
        for index, slot in enumerate(slots):
            role = roles[0] if len(roles) == 1 else slot
            material = mesh.get_material(index)
            path = EARTH + 'CutEarth/M_CutEarth' if role == 'CutEarth' else FINISHES[role]
            if material != unreal.load_asset(path):
                raise RuntimeError('Wrong saved material binding: ' + name + ' ' + role)
            errors = unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(material)
            if errors:
                raise RuntimeError('Shared material failed: ' + str(errors))
        problem = unreal.AcArchitectureLightingLibrary.check_dungeon_mesh_winding(mesh)
        if problem:
            raise RuntimeError(name + ': ' + problem)
        # The source row measures LOD0. Render bounds also enclose the coarser LODs.
        description = mesh.get_static_mesh_description(0)
        positions = [description.get_vertex_position(unreal.VertexID(i)).to_tuple()
                     for i in range(description.get_vertex_count())]
        bounds = [[limit(axis) for axis in zip(*positions)] for limit in (min, max)]
        for actual, expected in zip(bounds, row['bounds_cm']):
            if any(abs(a - b) > .08 for a, b in zip(actual, expected)):
                raise RuntimeError('Saved canonical bounds differ: ' + name)
        if not mesh.get_editor_property('allow_cpu_access'):
            raise RuntimeError('Architecture validation needs the saved CPU geometry: ' + name)
        uv_min = [float('inf'), float('inf')]
        uv_max = [-float('inf'), -float('inf')]
        for index in range(description.get_vertex_instance_count()):
            uv = description.get_vertex_instance_uv(unreal.VertexInstanceID(index), 0)
            for channel, value in enumerate((uv.x, uv.y)):
                uv_min[channel] = min(uv_min[channel], value)
                uv_max[channel] = max(uv_max[channel], value)
        if any(abs(actual - expected) > .002 for values, source in zip((uv_min, uv_max), row['uv_range'])
               for actual, expected in zip(values, source)):
            raise RuntimeError('Authored metric UVs were changed during import: ' + name)
        if name == 'Collar':
            dynamic = unreal.DynamicMesh()
            _, outcome = unreal.GeometryScript_AssetUtils.copy_mesh_from_static_mesh(
                mesh, dynamic, unreal.GeometryScriptCopyMeshFromAssetOptions(),
                unreal.GeometryScriptMeshReadLOD(lod_type=unreal.GeometryScriptLODType.RENDER_DATA, lod_index=0))
            if outcome != unreal.GeometryScriptOutcomePins.SUCCESS:
                raise RuntimeError('Cannot inspect the saved collar channels')
            alpha = set()
            # FBX groups the opaque stone first and the masked apron last.
            for triangle in (0, counts[0] - 1):
                _, first, second, third, valid = unreal.GeometryScript_MeshQueries.get_triangle_vertex_colors(dynamic, triangle)
                if not valid:
                    raise RuntimeError('Missing saved collar selectors')
                alpha.update(round(value.a * 255) for value in (first, second, third))
            if not {128, 230}.issubset(alpha):
                raise RuntimeError('Saved stone/floor roles differ: ' + str(alpha))
        report[name] = dict(triangles=counts, sections=len(roles))
    registry = unreal.AssetRegistryHelpers.get_asset_registry()
    options = unreal.AssetRegistryDependencyOptions(include_soft_package_references=True, include_hard_package_references=True)
    pending = [root + 'SM_' + name for name in rows]
    visited = set()
    while pending:
        path = pending.pop()
        if path in visited:
            continue
        if not path.startswith('/Game/Mattekar/') or not unreal.EditorAssetLibrary.does_asset_exist(path):
            raise RuntimeError('Missing or non-public connector dependency: ' + path)
        visited.add(path)
        pending.extend(str(value) for value in registry.get_dependencies(path, options) or ()
                       if not str(value).startswith(('/Engine/', '/Script/')))
    print('EARTH_PLASTER_VERIFIED', json.dumps(report), len(visited), 'public packages')
    return report


if __name__ == '__main__':
    verify()
