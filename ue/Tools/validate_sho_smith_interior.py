"""Validate saved Sho interior LODs, material cost and public dependency closure."""
import json
from pathlib import Path
import sys
import unreal

sys.path.insert(0,str(Path(__file__).resolve().parent))
from public_closure import is_public_package
from import_sho_smith_interior import payload,SOURCE
from sho_interior_materials import ROOT,LIGHTING
from import_sho_smith import chain_matches, expected_chain
from manifest_io import write_json_atomic


def validate():
    document=payload();policies=json.loads((SOURCE/'counts.json').read_text())
    meshes={};materials={};textures={};pending=[];tiers=[]
    for root in (ROOT,LIGHTING):
        pending.extend(path for path in unreal.EditorAssetLibrary.list_assets(root,True,False) if '/SurfaceTiers/' in path)
    for owner,policy in policies.items():
        path=policy['asset_root']+policy['asset_name'];asset=unreal.load_asset(path)
        if not isinstance(asset,unreal.StaticMesh):raise RuntimeError('Missing saved Sho mesh: '+path)
        triangles=[asset.get_num_triangles(i) for i in range(asset.get_num_lods())]
        sections=[asset.get_num_sections(i) for i in range(asset.get_num_lods())]
        if not chain_matches(triangles, sections, expected_chain(owner,policy,source=SOURCE,root=policy['asset_root'])):
            raise RuntimeError('Saved Sho LODs differ: '+str((owner,triangles,sections)))
        for slot in asset.static_materials:
            material=slot.material_interface
            if not material or not material.get_path_name().startswith('/Game/Mattekar/'):
                raise RuntimeError('Transient or missing Sho finish: '+path)
            pending.append(material.get_path_name())
        meshes[owner]=dict(triangles=triangles,sections=sections);pending.append(path)
    registry=unreal.AssetRegistryHelpers.get_asset_registry();registry.search_all_assets(True)
    options=unreal.AssetRegistryDependencyOptions(include_soft_package_references=True,include_hard_package_references=True)
    checked=set()
    while pending:
        path=pending.pop().split('.')[0]
        if path in checked or path.startswith(('/Engine/','/Script/')):continue
        if not is_public_package(path):
            raise RuntimeError('Non-public Sho dependency: '+path)
        asset=unreal.load_asset(path)
        if not asset:raise RuntimeError('Missing saved Sho dependency: '+path)
        checked.add(path)
        if isinstance(asset,unreal.MaterialInstanceConstant) and '/SurfaceTiers/' in path:
            errors=unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(asset)
            if errors:raise RuntimeError(path+': '+str(errors))
            tiers.append(path)
        if isinstance(asset,unreal.Material):
            errors=unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(asset)
            if errors:raise RuntimeError(path+': '+str(errors))
            if asset.get_name()!='M_hidden':
                stats=unreal.MaterialEditingLibrary.get_statistics(asset)
                cost=dict(pixel=stats.num_pixel_shader_instructions,vertex=stats.num_vertex_shader_instructions,samplers=stats.num_samplers)
                if not 0<cost['pixel']<=1600 or not 0<=cost['samplers']<=8:
                    raise RuntimeError('Sho shader budget exceeded: '+str((path,cost)))
                expected=unreal.BlendMode.BLEND_MASKED if asset.get_name().startswith('M_door_') else unreal.BlendMode.BLEND_OPAQUE
                if asset.get_editor_property('blend_mode')!=expected:raise RuntimeError('Unexpected Sho blend mode: '+path)
                materials[path]=cost
        if isinstance(asset,unreal.Texture2D) and '/Sho/SmithInterior/' in path:
            if asset.get_editor_property('max_texture_size')>2048:raise RuntimeError('Sho texture exceeds 2K: '+path)
            if asset.get_editor_property('mip_gen_settings')==unreal.TextureMipGenSettings.TMGS_NO_MIPMAPS:
                raise RuntimeError('Sho texture has no mipmaps: '+path)
            textures[path]=dict(source=[asset.blueprint_get_size_x(),asset.blueprint_get_size_y()],cap=asset.get_editor_property('max_texture_size'))
        pending.extend(str(p) for p in (registry.get_dependencies(path,options) or []))
    report=dict(source_revision=document['source_revision'],packages=len(checked),meshes=meshes,materials=materials,textures=textures,tier_materials=sorted(tiers))
    write_json_atomic(Path(unreal.Paths.project_saved_dir())/'ShoSmithInteriorValidation.json',report,indent=2,encoding='ascii',trailing_newline=True)
    print('SHO_INTERIOR_SAVED_VALIDATED',json.dumps(report,sort_keys=True))
    return report


if __name__=='__main__':validate()
