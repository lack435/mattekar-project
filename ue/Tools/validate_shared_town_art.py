"""Validate saved shared art LODs, shader costs and distributable dependencies."""
import json
import sys
from pathlib import Path
import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
from public_closure import is_public_package
from import_shared_town_art import validate_source, ROOT


def validate():
    validate_source()
    from validate_aluvian_stone_trim import validate as validate_mage_trim
    validate_mage_trim(mage=True)
    paths = {p.split('.')[0] for p in unreal.EditorAssetLibrary.list_assets(ROOT+'Town/Sanctuary', True, False)}
    paths.update(ROOT+p for p in ('Town/DA_Mage','Town/Remaster/SM_MageExterior',
                                 'Town/Remaster/SM_necklace','Fixtures/SM_Well'))
    registry = unreal.AssetRegistryHelpers.get_asset_registry()
    registry.search_all_assets(True)
    options = unreal.AssetRegistryDependencyOptions(include_soft_package_references=True, include_hard_package_references=True)
    pending, checked, meshes, materials = list(paths), set(), {}, {}
    while pending:
        path = pending.pop().split('.')[0]
        if path in checked or path.startswith(('/Engine/','/Script/')):
            continue
        if not is_public_package(path):
            raise RuntimeError('Non-public dependency: '+path)
        asset = unreal.load_asset(path)
        if not asset:
            raise RuntimeError('Missing saved dependency: '+path)
        checked.add(path)
        if isinstance(asset, unreal.StaticMesh) and path in paths:
            count = asset.get_num_lods()
            expected = 4 if '/Sanctuary/' in path else 3
            triangles = [asset.get_num_triangles(i) for i in range(count)]
            if count != expected or not all(t>0 for t in triangles) or any(a<b for a,b in zip(triangles,triangles[1:])):
                raise RuntimeError('Invalid LODs: '+path+str(triangles))
            if triangles[0] > 20000 or triangles[-1] > max(64,triangles[0]*(.08 if expected==4 else .21)):
                raise RuntimeError('Geometry budget exceeded: '+path+str(triangles))
            if any(asset.get_num_sections(i) != 1 for i in range(count)):
                raise RuntimeError('Expected one material section: '+path)
            meshes[path] = triangles
        if isinstance(asset, unreal.Material):
            errors = unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(asset)
            if errors:
                raise RuntimeError(path+str(errors))
            stats = unreal.MaterialEditingLibrary.get_statistics(asset)
            cost = dict(pixel=stats.num_pixel_shader_instructions, vertex=stats.num_vertex_shader_instructions,
                        samplers=stats.num_samplers)
            if '/Sanctuary/' in path or path.endswith(('/M_Well','/M_Necklace')):
                # The budget includes the exterior weather stage (#2770), about 780 instructions.
                if not 0 < cost['pixel'] <= 1800 or not 0 < cost['samplers'] <= 16:
                    raise RuntimeError('Material budget exceeded: '+path+str(cost))
                if asset.get_editor_property('blend_mode') != unreal.BlendMode.BLEND_OPAQUE:
                    raise RuntimeError('Unexpected overdraw: '+path)
                materials[path] = cost
        pending.extend(str(p) for p in (registry.get_dependencies(path, options) or []))
    report = dict(packages=len(checked), meshes=meshes, materials=materials)
    print('SHARED_TOWN_ART_VALIDATED', json.dumps(report, sort_keys=True))
    return report


if __name__ == '__main__':
    validate()
