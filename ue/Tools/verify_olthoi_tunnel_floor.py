"""Read saved floor bindings, geometry, fields, LODs and public dependencies."""
from pathlib import Path
import sys
import struct
import unreal

sys.path.insert(0,str(Path(__file__).resolve().parent))
from import_olthoi_tunnel_floor import payload,SOURCE,ROOT
import dungeon_lod
import json


def position_key(point):
    # The mesh build canonicalizes signed zero; both spellings are the same position.
    return struct.pack('<3f',*(0. if value==0. else value for value in point))


def verify_fields(mesh,levels):
    """The shader consumes packed controls and grain UVs, not just the silhouette."""
    for level,authored in enumerate(levels):
        description=mesh.get_static_mesh_description(level)
        if not description or description.get_vertex_count()!=len(authored['vertices']):
            raise RuntimeError('Changed vertex layout: '+mesh.get_path_name())
        for index in range(0,len(authored['vertices']),max(1,len(authored['vertices'])//80)):
            point=description.get_vertex_position(unreal.VertexID(index))
            if max(abs(getattr(point,axis)-v) for axis,v in zip('xyz',authored['vertices'][index]))>.002:
                raise RuntimeError('Changed saved silhouette: '+mesh.get_path_name())
        dynamic=unreal.DynamicMesh()
        _,outcome=unreal.GeometryScript_AssetUtils.copy_mesh_from_static_mesh(mesh,dynamic,
            unreal.GeometryScriptCopyMeshFromAssetOptions(),unreal.GeometryScriptMeshReadLOD(
                lod_type=unreal.GeometryScriptLODType.RENDER_DATA,lod_index=level))
        if outcome!=unreal.GeometryScriptOutcomePins.SUCCESS:raise RuntimeError('Cannot read saved floor fields')
        expected_at={}
        for point,fields in zip(authored['vertices'],authored['colors']):
            expected=[]
            for channel,value in enumerate(fields):
                value=max(0.,min(1.,value))
                if channel<3:value=12.92*value if value<=.0031308 else 1.055*value**(1./2.4)-.055
                expected.append(value)
            expected_at.setdefault(position_key(point),[]).append(expected)
        for index in range(0,description.get_vertex_instance_count(),max(1,description.get_vertex_instance_count()//80)):
            source=authored['triangles'][index//3*3+(0,2,1)[index%3]]
            uv=description.get_vertex_instance_uv(unreal.VertexInstanceID(index),0)
            if max(abs(getattr(uv,axis)-v) for axis,v in zip('xy',authored['uvs'][source]))>.0001:
                raise RuntimeError('Changed saved grain UV: '+mesh.get_path_name())
        count=mesh.get_num_triangles(level)
        for triangle in range(0,count,max(1,count//80)):
            _,*colours,valid=unreal.GeometryScript_MeshQueries.get_triangle_vertex_colors(dynamic,triangle)
            if not valid:raise RuntimeError('Missing saved floor fields')
            valid,*points=unreal.GeometryScript_MeshQueries.get_triangle_positions(dynamic,triangle)
            if not valid:raise RuntimeError('Missing saved triangle')
            # The full build may reorder render triangles for the vertex cache.
            for point,colour in zip(points,colours):
                candidates=expected_at.get(position_key((point.x,point.y,point.z)),[])
                if not any(max(abs(getattr(colour,axis)-v) for axis,v in zip('rgba',expected))<=1.1/255 for expected in candidates):
                    raise RuntimeError('Changed saved render control: '+mesh.get_path_name())


def dependencies(paths):
    registry=unreal.AssetRegistryHelpers.get_asset_registry()
    options=unreal.AssetRegistryDependencyOptions(include_soft_package_references=True,include_hard_package_references=True)
    pending=list(paths);visited=set()
    while pending:
        path=pending.pop()
        if path in visited:continue
        if not path.startswith('/Game/Mattekar/') or not unreal.EditorAssetLibrary.does_asset_exist(path):
            raise RuntimeError('Missing/non-public dependency: '+path)
        visited.add(path);asset=unreal.load_asset(path)
        if isinstance(asset,unreal.Material):
            errors=unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(asset)
            if errors:raise RuntimeError(path+': '+str(errors))
        pending.extend(str(p) for p in registry.get_dependencies(path,options) or () if not str(p).startswith(('/Script/','/Engine/')))
    return len(visited)


def verify():
    record=payload();report={}
    material=unreal.load_asset(ROOT+'M_floor')
    for profile,parts in record['profiles'].items():
        for part in parts:
            path=ROOT+'SM_'+profile+'_floor_'+part;mesh=unreal.load_asset(path)
            levels=json.loads((SOURCE/(profile+'_'+part+'.mesh.json')).read_bytes())
            if not mesh or mesh.get_num_lods()!=4:raise RuntimeError('Missing saved floor '+path)
            if mesh.get_material(0)!=material:raise RuntimeError('Wrong saved floor finish '+path)
            counts=[mesh.get_num_triangles(i) for i in range(4)]
            if counts!=[len(level['triangles'])//3 for level in levels]:raise RuntimeError('Changed floor topology '+path)
            verify_fields(mesh,levels)
            report[path]=dict(triangles=counts,**dungeon_lod.check(mesh))
    print('SAVED_TUNNEL_FLOOR_VERIFIED',len(report),'meshes',dependencies([*report,ROOT+'M_native_ground',ROOT+'M_native_ceiling']),'public packages')
    return report


if __name__=='__main__':verify()
