"""Validate saved inn LOD budgets, shader cost and public dependencies."""
import json
from pathlib import Path
import sys
import unreal

sys.path.insert(0,str(Path(__file__).resolve().parent))
from public_closure import is_public_package
from import_sho_inn import payload,SOURCE,ROOT
from import_sho_smith import chain_matches, expected_chain
from manifest_io import write_json_atomic
from sho_validator_policy import has_disallowed_emissive, pixel_budget_for


def validate_building(payload,SOURCE,ROOT,label,report_stem,*,emissive_materials=(),pixel_budget=1600):
    """Run the shared Sho building checks and write Saved/<report_stem>Validation.json."""
    document=payload();policies=json.loads((SOURCE/'counts.json').read_text())
    meshes={};materials={};tiers=[]
    pending=list(unreal.EditorAssetLibrary.list_assets(ROOT,True,False));checked=set()
    registry=unreal.AssetRegistryHelpers.get_asset_registry();registry.search_all_assets(True)
    options=unreal.AssetRegistryDependencyOptions(include_soft_package_references=True,include_hard_package_references=True)
    while pending:
        path=str(pending.pop()).split('.')[0]
        if path in checked or path.startswith(('/Engine/','/Script/')):continue
        if not is_public_package(path):
            raise RuntimeError(label+' non-public dependency: '+path)
        asset=unreal.load_asset(path)
        if not asset:raise RuntimeError(label+' missing dependency: '+path)
        checked.add(path)
        # Only the kit's own meshes: a subfolder (the grocer's Shingled variant) has its own payload.
        if isinstance(asset,unreal.StaticMesh) and path.startswith(ROOT) and '/' not in path[len(ROOT):]:
            owner=asset.get_name().removeprefix('SM_');policy=policies[owner]
            triangles=[asset.get_num_triangles(i) for i in range(asset.get_num_lods())]
            sections=[asset.get_num_sections(i) for i in range(asset.get_num_lods())]
            if not chain_matches(triangles, sections, expected_chain(owner,policy,source=SOURCE,root=ROOT)):
                raise RuntimeError(label+' saved LOD mismatch: '+str((owner,triangles,sections)))
            if any(far>near for near,far in zip(triangles,triangles[1:])):
                raise RuntimeError(label+' LOD count increases with distance: '+owner)
            if not all(s.material_interface and s.material_interface.get_path_name().startswith('/Game/Mattekar/') for s in asset.static_materials):
                raise RuntimeError(label+' unsaved material: '+path)
            meshes[owner]=dict(triangles=triangles,sections=sections)
        if isinstance(asset,(unreal.Material,unreal.MaterialInstanceConstant)):
            errors=unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(asset)
            if errors:raise RuntimeError(path+': '+str(errors))
            if isinstance(asset,unreal.Material) and asset.get_name()!='M_hidden':
                stats=unreal.MaterialEditingLibrary.get_statistics(asset)
                cost=dict(pixel=stats.num_pixel_shader_instructions,vertex=stats.num_vertex_shader_instructions,samplers=stats.num_samplers)
                if not 0<cost['pixel']<=pixel_budget_for(path,pixel_budget) or not 0<=cost['samplers']<=8:raise RuntimeError(label+' shader budget: '+str((path,cost)))
                if asset.get_editor_property('blend_mode')!=unreal.BlendMode.BLEND_OPAQUE:raise RuntimeError(label+' material must be opaque: '+path)
                if path.startswith(ROOT) and has_disallowed_emissive(asset,path,emissive_materials=emissive_materials):
                    raise RuntimeError(label+' architecture must not emit light: '+path)
                materials[path]=cost
            elif '/SurfaceTiers/' in path:tiers.append(path)
        pending.extend(str(p) for p in (registry.get_dependencies(path,options) or []))
    if set(meshes)!=set(policies):raise RuntimeError(label+' saved mesh set is incomplete')
    report=dict(source_revision=document['source_revision'],packages=len(checked),meshes=meshes,materials=materials,tier_materials=sorted(tiers))
    write_json_atomic(Path(unreal.Paths.project_saved_dir())/(report_stem+'Validation.json'),report,
        indent=2,encoding='ascii',trailing_newline=True)
    return report


def validate():
    report=validate_building(payload,SOURCE,ROOT,'Inn','ShoInn')
    print('SHO_INN_VALIDATED',json.dumps(report))
    return report


if __name__=='__main__':validate()
