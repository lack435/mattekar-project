"""Validate saved fence LOD budgets, shader cost and public dependencies."""
import json
from pathlib import Path
import sys
import unreal

sys.path.insert(0,str(Path(__file__).resolve().parent))
from public_closure import is_public_package
from import_sho_fences import payload,SOURCE,ROOT
from lod_chain import kept_levels
from manifest_io import write_json_atomic


def validate():
    document=payload();policies=json.loads((SOURCE/'counts.json').read_text())
    meshes={};materials={};tiers=[]
    pending=list(unreal.EditorAssetLibrary.list_assets(ROOT,True,False));checked=set()
    registry=unreal.AssetRegistryHelpers.get_asset_registry();registry.search_all_assets(True)
    options=unreal.AssetRegistryDependencyOptions(include_soft_package_references=True,include_hard_package_references=True)
    while pending:
        path=str(pending.pop()).split('.')[0]
        if path in checked or path.startswith(('/Engine/','/Script/')):continue
        if not is_public_package(path):
            raise RuntimeError('Non-public fence dependency: '+path)
        asset=unreal.load_asset(path)
        if not asset:raise RuntimeError('Missing fence dependency: '+path)
        checked.add(path)
        if isinstance(asset,unreal.StaticMesh) and path.startswith(ROOT):
            owner=asset.get_name().removeprefix('SM_');policy=policies[owner]
            triangles=[asset.get_num_triangles(i) for i in range(asset.get_num_lods())]
            sections=[asset.get_num_sections(i) for i in range(asset.get_num_lods())]
            if triangles!=[policy['triangles'][level] for level in kept_levels(policy['triangles'])] or any(n!=policy['sections'] for n in sections):
                raise RuntimeError('Fences saved LOD mismatch: '+str((owner,triangles,sections)))
            if not all(s.material_interface and s.material_interface.get_path_name().startswith('/Game/Mattekar/') for s in asset.static_materials):
                raise RuntimeError('Unsaved fence material: '+path)
            meshes[owner]=dict(triangles=triangles,sections=sections)
        if isinstance(asset,(unreal.Material,unreal.MaterialInstanceConstant)):
            errors=unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(asset)
            if errors:raise RuntimeError(path+': '+str(errors))
            if isinstance(asset,unreal.Material) and asset.get_name()!='M_hidden':
                problem=unreal.AcWorldMaterialWeatherLibrary.check_world_material_weather(asset,path)
                if problem:raise RuntimeError('Fences weather stage: '+str(problem))
                stats=unreal.MaterialEditingLibrary.get_statistics(asset)
                cost=dict(pixel=stats.num_pixel_shader_instructions,vertex=stats.num_vertex_shader_instructions,samplers=stats.num_samplers)
                if not 0<cost['pixel']<=1600 or not 0<=cost['samplers']<=8:raise RuntimeError('Fences shader budget: '+str((path,cost)))
                if asset.get_editor_property('blend_mode')!=unreal.BlendMode.BLEND_OPAQUE:raise RuntimeError('Fences material must be opaque: '+path)
                materials[path]=cost
            elif '/SurfaceTiers/' in path:tiers.append(path)
        pending.extend(str(p) for p in (registry.get_dependencies(path,options) or []))
    if set(meshes)!=set(policies):raise RuntimeError('Incomplete fence saved mesh set')
    for role,metadata in json.loads((SOURCE/'bells.json').read_text()).items():
        mesh=unreal.load_asset(ROOT+'SM_'+role)
        material=mesh.get_material(0)
        if not isinstance(material,unreal.MaterialInstanceConstant):raise RuntimeError('Bell instance is not saved: '+role)
        if unreal.MaterialEditingLibrary.get_material_instance_scalar_parameter_value(material,'BellMotion')<.5:
            raise RuntimeError('Bell motion disabled: '+role)
        for name,key in (('BellPivot','bell_pivot'),('ClapperPivot','clapper_pivot')):
            value=unreal.MaterialEditingLibrary.get_material_instance_vector_parameter_value(material,name)
            if any(abs(a-b)>.001 for a,b in zip((value.r,value.g,value.b),metadata[key])):
                raise RuntimeError('Bell pivot mismatch: '+role+' '+name)
    report=dict(source_revision=document['source_revision'],packages=len(checked),meshes=meshes,materials=materials,tier_materials=sorted(tiers))
    write_json_atomic(Path(unreal.Paths.project_saved_dir())/'ShoFencesValidation.json',report,
        indent=2,encoding='ascii',trailing_newline=True)
    print('SHO_FENCES_VALIDATED',json.dumps(report))
    return report


if __name__=='__main__':validate()
