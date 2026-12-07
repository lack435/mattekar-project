"""Verify saved brazier LODs, render channels, shader maps and public closure."""
from pathlib import Path
import sys
import unreal

sys.path.insert(0,str(Path(__file__).resolve().parent))
from import_stone_brazier import check_payload
from import_stone_brazier_materials import ASSET_ROOT


def verify():
    check_payload();report={}
    # The fire is the fire kit's (build_fire_kit.py); the brazier is its body, fuel and embers.
    for part in ('stone','fuel','ember'):
        mesh=unreal.load_asset(ASSET_ROOT+'SM_'+part)
        if not mesh or mesh.get_num_lods()!=4:
            raise RuntimeError('Missing saved four-LOD mesh: '+part)
        counts=[mesh.get_num_triangles(level) for level in range(4)]
        if not all(a>=b>0 for a,b in zip(counts,counts[1:])):
            raise RuntimeError('Invalid LOD chain: '+part+str(counts))
        if counts[-1]>=counts[0]:
            raise RuntimeError('No effective reduction: '+part)
        material=unreal.load_asset(ASSET_ROOT+'M_'+part)
        if len(mesh.static_materials)!=1 or mesh.get_material(0)!=material:
            raise RuntimeError('Incorrect material: '+part)
        for level in range(4):
            description=mesh.get_static_mesh_description(level)
            if not description or not description.get_vertex_instance_count():
                raise RuntimeError('Missing editable LOD: '+part)
            values=[]
            for index in range(0,description.get_vertex_instance_count(),max(1,description.get_vertex_instance_count()//100)):
                uv=description.get_vertex_instance_uv(unreal.VertexInstanceID(index),0)
                values.extend((uv.x,uv.y))
            if max(values)-min(values)<.1:
                raise RuntimeError('Missing UVs: '+part)
            if part!='stone':
                dynamic=unreal.DynamicMesh()
                _,outcome=unreal.GeometryScript_AssetUtils.copy_mesh_from_static_mesh(mesh,dynamic,
                    unreal.GeometryScriptCopyMeshFromAssetOptions(),
                    unreal.GeometryScriptMeshReadLOD(lod_type=unreal.GeometryScriptLODType.RENDER_DATA,lod_index=level))
                if outcome!=unreal.GeometryScriptOutcomePins.SUCCESS:
                    raise RuntimeError('Missing render data: '+part)
                for triangle in range(0,counts[level],max(1,counts[level]//100)):
                    _,a,b,c,valid=unreal.GeometryScript_MeshQueries.get_triangle_vertex_colors(dynamic,triangle)
                    if not valid:raise RuntimeError('Missing render selectors: '+part)
        report[part]=counts
    normal=unreal.load_asset(ASSET_ROOT+'T_Stone_normal')
    if normal.get_editor_property('srgb') or not normal.get_editor_property('flip_green_channel'):
        raise RuntimeError('Incorrect normal map convention')
    registry=unreal.AssetRegistryHelpers.get_asset_registry()
    options=unreal.AssetRegistryDependencyOptions(include_soft_package_references=True,include_hard_package_references=True)
    pending=[str(a.package_name) for a in registry.get_assets_by_path(ASSET_ROOT.rstrip('/'),recursive=True)]
    visited=set()
    while pending:
        path=pending.pop()
        if path in visited:continue
        if not path.startswith('/Game/Mattekar/') or not unreal.EditorAssetLibrary.does_asset_exist(path):
            raise RuntimeError('Missing or non-public dependency: '+path)
        visited.add(path);asset=unreal.load_asset(path)
        if isinstance(asset,unreal.Material):
            errors=unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(asset)
            if errors:raise RuntimeError(path+str(errors))
        pending.extend(str(p) for p in registry.get_dependencies(path,options) or ()
                       if not str(p).startswith(('/Script/','/Engine/')))
    print('STONE_BRAZIER_VERIFIED',report,len(visited),'public packages')
    return report


if __name__=='__main__':
    verify()
