"""Validate public payload integrity, saved LODs, shader costs and dependencies."""
import json
from pathlib import Path
import sys

import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
from public_closure import is_public_package
from import_sho_smith import chain_matches, distant_bake, expected_chain, payload, ROOT, SOURCE
from manifest_io import write_json_atomic
from sho_validator_policy import pixel_budget_for


def validate():
    payload()
    policies = json.loads((SOURCE / 'counts.json').read_text(encoding='ascii'))
    paths = {p.split('.')[0] for p in unreal.EditorAssetLibrary.list_assets(ROOT, True, False)}
    registry = unreal.AssetRegistryHelpers.get_asset_registry()
    registry.search_all_assets(True)
    options = unreal.AssetRegistryDependencyOptions(include_soft_package_references=True, include_hard_package_references=True)
    pending, checked, meshes, materials, textures = list(paths), set(), {}, {}, {}
    while pending:
        path = pending.pop().split('.')[0]
        if path in checked or path.startswith(('/Engine/', '/Script/')):
            continue
        if not is_public_package(path):
            raise RuntimeError('Non-public Sho dependency: ' + path)
        asset = unreal.load_asset(path)
        if not asset:
            raise RuntimeError('Missing saved Sho dependency: ' + path)
        checked.add(path)
        if isinstance(asset, unreal.StaticMesh) and path.startswith(ROOT):
            owner = asset.get_name().removeprefix('SM_')
            triangles = [asset.get_num_triangles(i) for i in range(asset.get_num_lods())]
            sections = [asset.get_num_sections(i) for i in range(asset.get_num_lods())]
            if not chain_matches(triangles, sections, expected_chain(owner, policies[owner], source=SOURCE, root=ROOT)):
                raise RuntimeError('Saved Sho LODs differ: ' + str((owner, triangles, sections)))
            for slot in asset.static_materials:
                if not slot.material_interface or not slot.material_interface.get_path_name().startswith(ROOT):
                    raise RuntimeError('Unsaved Sho mesh material: ' + path)
            meshes[owner] = dict(triangles=triangles, sections=sections)
        if isinstance(asset, unreal.Material) and path.startswith(ROOT):
            errors = unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(asset)
            if errors:
                raise RuntimeError(path + ': ' + str(errors))
            if asset.get_name() != 'M_hidden':
                stats = unreal.MaterialEditingLibrary.get_statistics(asset)
                cost = dict(pixel=stats.num_pixel_shader_instructions, vertex=stats.num_vertex_shader_instructions,
                            samplers=stats.num_samplers)
                if not 0 < cost['pixel'] <= pixel_budget_for(path, 1600) or not 0 < cost['samplers'] <= 16:
                    raise RuntimeError('Sho material budget exceeded: ' + str((path, cost)))
                expected = unreal.BlendMode.BLEND_MASKED if asset.get_name().startswith('M_door_') else unreal.BlendMode.BLEND_OPAQUE
                if asset.get_editor_property('blend_mode') != expected:
                    raise RuntimeError('Unexpected Sho material blend mode: ' + path)
                materials[asset.get_name()] = cost
        if isinstance(asset, unreal.Texture2D) and path.startswith(ROOT):
            if asset.get_editor_property('max_texture_size') > 2048:
                raise RuntimeError('Sho texture exceeds 2K cap: ' + path)
            if asset.get_editor_property('mip_gen_settings') == unreal.TextureMipGenSettings.TMGS_NO_MIPMAPS:
                raise RuntimeError('Sho texture has no mipmaps: ' + path)
            textures[asset.get_name()] = dict(source=[asset.blueprint_get_size_x(), asset.blueprint_get_size_y()],
                                            cap=asset.get_editor_property('max_texture_size'))
        pending.extend(str(p) for p in (registry.get_dependencies(path, options) or []))
    # A distant bake brings its own material and four maps (import_sho_smith.install_distant).
    baked = 1 if distant_bake(SOURCE, ROOT, 'exterior') else 0
    if set(meshes) != {'exterior', 'door'} or len(materials) != 9 + baked or len(textures) != 1 + 4 * baked:
        raise RuntimeError('Incomplete Sho saved bundle: ' + str((meshes.keys(), materials.keys(), textures.keys())))
    report = dict(packages=len(checked), meshes=meshes, materials=materials, textures=textures)
    write_json_atomic(Path(unreal.Paths.project_saved_dir()) / 'ShoSmithValidation.json', report,
                      indent=2, encoding='ascii', trailing_newline=True)
    print('SHO_SMITH_VALIDATED', json.dumps(report, sort_keys=True))
    return report


if __name__ == '__main__':
    validate()
