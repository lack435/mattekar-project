"""Check saved town assets, distance budgets and public dependency closure."""
import json
from pathlib import Path
import sys
import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
from public_closure import is_public_package
from holtburg_town_remaster_source import validate as validate_source

BASE = '/Game/Mattekar/Rendition/Holtburg/'
ROOT = BASE + 'Town/Remaster'


def validate():
    source = validate_source()
    paths = set(unreal.EditorAssetLibrary.list_assets(ROOT, True, False))
    required = {ROOT + '/SM_' + p.stem for p in (source/'Props').glob('*.json')}
    listed = {p.split('.')[0] for p in paths}
    if required - listed:
        raise RuntimeError('Missing saved town props: ' + str(sorted(required-listed)))
    paths.update(unreal.EditorAssetLibrary.list_assets(BASE+'Town', False, False))
    registry = unreal.AssetRegistryHelpers.get_asset_registry()
    registry.search_all_assets(True)
    options = unreal.AssetRegistryDependencyOptions(include_soft_package_references=True,
                                                    include_hard_package_references=True)
    checked, meshes, materials, textures = set(), {}, {}, {}
    pending = list(paths)
    while pending:
        path = pending.pop().split('.')[0]
        if path in checked or path.startswith(('/Engine/', '/Script/')):
            continue
        if not is_public_package(path):
            raise RuntimeError('Non-public town dependency: ' + path)
        asset = unreal.load_asset(path)
        if not asset:
            raise RuntimeError('Missing town dependency: ' + path)
        checked.add(path)
        if isinstance(asset, unreal.StaticMesh) and path.startswith(ROOT+'/'):
            lods = asset.get_num_lods()
            roof = 'Thatch_' in asset.get_name()
            if lods != (4 if roof else 3):
                raise RuntimeError('Wrong distance LOD count: ' + path)
            triangles = [asset.get_num_triangles(i) for i in range(lods)]
            if any(n <= 0 for n in triangles) or any(a < b for a,b in zip(triangles,triangles[1:])):
                raise RuntimeError('Invalid distance geometry: ' + path)
            if triangles[0] > (30000 if roof else 6000) or triangles[-1] > max(64, triangles[0]*.25):
                raise RuntimeError('Town triangle budget exceeded: ' + path + str(triangles))
            if len(asset.get_editor_property('static_materials')) != 1 or any(asset.get_num_sections(i)!=1 for i in range(lods)):
                raise RuntimeError('Unexpected material sections: ' + path)
            if not asset.get_material(0):
                raise RuntimeError('Missing mesh material: ' + path)
            meshes[path] = triangles
        if isinstance(asset, unreal.Material):
            errors = unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(asset)
            if errors:
                raise RuntimeError(path + ': ' + '; '.join(errors))
            stats = unreal.MaterialEditingLibrary.get_statistics(asset)
            if path.startswith(ROOT+'/') or path in (BASE+'Grocer/M_Thatch', BASE+'Tavern/M_EaveFascia'):
                cost = dict(pixel=stats.num_pixel_shader_instructions,
                            vertex=stats.num_vertex_shader_instructions, samplers=stats.num_samplers)
                if not 0 < cost['pixel'] <= 1600 or not 0 < cost['samplers'] <= 16:
                    raise RuntimeError('Town material budget exceeded: '+path+str(cost))
                if asset.get_editor_property('blend_mode') != unreal.BlendMode.BLEND_OPAQUE:
                    raise RuntimeError('Town finish unexpectedly requires overdraw: '+path)
                materials[path] = cost
        if isinstance(asset, unreal.Texture2D) and path.startswith(ROOT+'/'):
            size = [asset.blueprint_get_size_x(), asset.blueprint_get_size_y()]
            limit = asset.get_editor_property('max_texture_size')
            if not 0 < limit <= 1024 or asset.get_editor_property('mip_gen_settings') == unreal.TextureMipGenSettings.TMGS_NO_MIPMAPS:
                raise RuntimeError('Missing texture cap or mipmaps: '+path)
            textures[path] = dict(source_size=size, runtime_cap=limit)
        pending.extend(str(p) for p in registry.get_dependencies(path, options))
    for title in ('Fletcher', 'Barn', 'Mage'):
        group = [v for k,v in meshes.items() if '/SM_'+title+'Thatch_' in k]
        if len(group)!=6 or sum(v[0] for v in group)>61000:
            raise RuntimeError('Incomplete or over-budget roof: '+title)
    asset = unreal.load_asset(BASE+'Town/DA_Surrounds')
    for part in asset.get_editor_property('parts'):
        additions = part.get_editor_property('additions')
        names = [m.get_path_name() for m in additions if m]
        if len(names)!=len(additions) or len(set(names))!=len(names):
            raise RuntimeError('Missing or duplicate surround addition')
    print('TOWN_REMASTER_VALIDATED', json.dumps(dict(packages=len(checked), meshes=meshes,
                                                   materials=materials, textures=textures), sort_keys=True))
    return dict(meshes=meshes, materials=materials, textures=textures)


if __name__ == '__main__':
    validate()
