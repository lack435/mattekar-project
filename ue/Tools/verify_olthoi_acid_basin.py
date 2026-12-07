"""Read back the saved acid basin, render fields, measured LODs and dependencies."""
from pathlib import Path
import sys
import unreal

sys.path.insert(0,str(Path(__file__).resolve().parent))
from import_olthoi_acid_basin import ROOT,payload,ROLES
import dungeon_lod
from verify_olthoi_tunnel_floor import verify_fields


def verify():
    record,data=payload();pending=[];report={}
    for name,levels in data.items():
        path=ROOT+'SM_'+name;mesh=unreal.load_asset(path)
        if not mesh or mesh.get_num_lods()!=4:raise RuntimeError('Missing saved acid basin: '+path)
        role=ROLES[name]
        material_path='/Game/Mattekar/Rendition/WorldArt/Dungeons/OlthoiTunnel/M_floor' if role=='roots' else ROOT+'M_'+role
        if mesh.get_material(0)!=unreal.load_asset(material_path):raise RuntimeError('Wrong saved finish: '+path)
        counts=[mesh.get_num_triangles(level) for level in range(4)]
        if counts!=record['triangles'][name]:raise RuntimeError('Changed acid basin topology: '+path)
        for level,authored in enumerate(levels):
            description=mesh.get_static_mesh_description(level)
            if not description or description.get_vertex_count()!=len(authored['vertices']):
                raise RuntimeError('Changed acid basin vertex layout: '+path)
            for index in range(0,len(authored['vertices']),max(1,len(authored['vertices'])//80)):
                point=description.get_vertex_position(unreal.VertexID(index))
                if max(abs(getattr(point,axis)-v) for axis,v in zip('xyz',authored['vertices'][index]))>.002:
                    raise RuntimeError('Changed acid basin silhouette: '+path)
            for index in range(0,description.get_vertex_instance_count(),max(1,description.get_vertex_instance_count()//80)):
                source=authored['triangles'][index//3*3+(0,2,1)[index%3]]
                uv=description.get_vertex_instance_uv(unreal.VertexInstanceID(index),0)
                if max(abs(getattr(uv,axis)-v) for axis,v in zip('xy',authored['uvs'][source]))>.0001:
                    raise RuntimeError('Changed acid basin UVs: '+path)
            if name=='bubbles':
                dynamic=unreal.DynamicMesh()
                _,outcome=unreal.GeometryScript_AssetUtils.copy_mesh_from_static_mesh(mesh,dynamic,
                    unreal.GeometryScriptCopyMeshFromAssetOptions(),unreal.GeometryScriptMeshReadLOD(
                        lod_type=unreal.GeometryScriptLODType.RENDER_DATA,lod_index=level))
                if outcome!=unreal.GeometryScriptOutcomePins.SUCCESS:raise RuntimeError('Cannot read bubble render fields')
                groups=set()
                for triangle in range(counts[level]):
                    _,*colours,valid=unreal.GeometryScript_MeshQueries.get_triangle_vertex_colors(dynamic,triangle)
                    if not valid:raise RuntimeError('Missing rendered bubble indices')
                    for colour in colours:
                        index=int(colour.r>.5)+2*int(colour.g>.5)+4*int(colour.b>.5)
                        groups.add(index)
                        if index>=6:raise RuntimeError('Invalid rendered bubble index')
                if groups!=set(range(6)):raise RuntimeError('Saved mesh lost bubble groups')
        if name not in ('pool','bubbles','vapor'):
            verify_fields(mesh,levels)
        report[name]=dict(triangles=counts,**dungeon_lod.check(mesh));pending.append(path)
    registry=unreal.AssetRegistryHelpers.get_asset_registry()
    options=unreal.AssetRegistryDependencyOptions(include_soft_package_references=True,include_hard_package_references=True)
    visited=set()
    while pending:
        path=pending.pop()
        if path in visited:continue
        if not path.startswith('/Game/Mattekar/') or not unreal.EditorAssetLibrary.does_asset_exist(path):
            raise RuntimeError('Missing/non-public acid dependency: '+path)
        visited.add(path);asset=unreal.load_asset(path)
        if isinstance(asset,unreal.Material):
            errors=unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(asset)
            if errors:raise RuntimeError(path+': '+str(errors))
        pending.extend(str(p) for p in registry.get_dependencies(path,options) or () if not str(p).startswith(('/Script/','/Engine/')))
    print('ACID_BASIN_SAVED_ONLY_VERIFIED',len(report),'meshes',len(visited),'public packages')
    return report


if __name__=='__main__':verify()
