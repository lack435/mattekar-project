"""Saved house LOD, material, dependency and payload checks; run in the editor."""
import json
from pathlib import Path
import sys
import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
from public_closure import is_public_package
from import_tower_house import ROOT, FINISHES, validate_source


def validate():
    data = validate_source()
    paths = {ROOT+'SM_'+p['name'] for p in data['meshes']}
    paths.update(ROOT+'M_'+name for name in (*FINISHES, 'interior_stone'))
    registry = unreal.AssetRegistryHelpers.get_asset_registry()
    registry.search_all_assets(True)
    options = unreal.AssetRegistryDependencyOptions(include_soft_package_references=True, include_hard_package_references=True)
    pending, checked, meshes, materials = list(paths), set(), {}, {}
    while pending:
        path = pending.pop().split('.')[0]
        if path in checked or path.startswith(('/Engine/', '/Script/')):
            continue
        if not is_public_package(path):
            raise RuntimeError('Non-public dependency: '+path)
        asset = unreal.load_asset(path)
        if not asset:
            raise RuntimeError('Missing saved dependency: '+path)
        checked.add(path)
        if path in paths and isinstance(asset, unreal.StaticMesh):
            triangles = [asset.get_num_triangles(i) for i in range(asset.get_num_lods())]
            if len(triangles) != 4 or not all(t>0 for t in triangles) or any(a<b for a,b in zip(triangles,triangles[1:])):
                raise RuntimeError('Invalid LODs: '+path+str(triangles))
            if any(asset.get_num_sections(i) != 1 for i in range(4)):
                raise RuntimeError('Expected one finish section: '+path)
            meshes[path.rsplit('/',1)[1]] = triangles
        if path in paths and isinstance(asset, unreal.Material):
            errors = unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(asset)
            if errors:
                raise RuntimeError(path+str(errors))
            stats = unreal.MaterialEditingLibrary.get_statistics(asset)
            cost = dict(pixel=stats.num_pixel_shader_instructions, vertex=stats.num_vertex_shader_instructions,
                        samplers=stats.num_samplers)
            # Exterior finishes carry the #2770 weather stage (roughly 400-800 instructions), so they share
            # the town and Sho architecture budget of 1600 rather than the pre-weather 1000 (#4217).
            if not 0 < cost['pixel'] <= 1600 or not 0 < cost['samplers'] <= 6:
                raise RuntimeError('Material budget exceeded: '+path+str(cost))
            if asset.get_editor_property('blend_mode') != unreal.BlendMode.BLEND_OPAQUE:
                raise RuntimeError('Unexpected house overdraw: '+path)
            materials[path.rsplit('/',1)[1]] = cost
        pending.extend(str(p) for p in registry.get_dependencies(path, options))
    totals = [sum(counts[lod] for counts in meshes.values()) for lod in range(4)]
    if totals[0] > 110000 or totals[-1] > 25000:
        raise RuntimeError('House geometry budget exceeded: '+str(totals))
    report = dict(packages=len(checked), totals=totals, meshes=meshes, materials=materials)
    print('TOWER_HOUSE_VALIDATED', json.dumps(report, sort_keys=True))
    return report


if __name__ == '__main__':
    validate()
