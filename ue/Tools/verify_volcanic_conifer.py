"""Verify saved LODs, bough semantics, shader resources and permanent dependencies."""
import json
import struct
from pathlib import Path
import sys
import unreal

sys.path.insert(0,str(Path(__file__).resolve().parent))
sys.path.insert(0,str(Path(__file__).resolve().parents[2]))
from tools.world_art.volcanic_conifer_catalog import SOURCE,ROOT,MESH_PATH,validate_source
import authored_surface_tiers
from manifest_io import write_json_atomic


def source_frames(path):
    data=path.read_bytes();size=struct.unpack_from('<I',data,12)[0]
    document=json.loads(data[20:20+size]);binary=28+size
    all_frames=set();needles=set()
    for primitive in document['meshes'][0]['primitives']:
        coordinates=[]
        for name in ('TEXCOORD_1','TEXCOORD_2'):
            accessor=document['accessors'][primitive['attributes'][name]]
            assert accessor['componentType']==5126 and accessor['type']=='VEC2'
            view=document['bufferViews'][accessor['bufferView']]
            offset=binary+view.get('byteOffset',0)+accessor.get('byteOffset',0)
            coordinates.append([struct.unpack_from('<ff',data,offset+i*view.get('byteStride',8)) for i in range(accessor['count'])])
        frames={xy+za for xy,za in zip(*coordinates)};all_frames.update(frames)
        if primitive['material']==1:needles.update(frames)
    return all_frames,needles


def verify():
    if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world():
        raise RuntimeError('Stop PIE before inspecting saved conifer descriptions')
    record=validate_source();mesh=unreal.load_asset(MESH_PATH)
    editor=unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
    assert mesh.get_num_lods()==4 and not mesh.get_editor_property('nanite_settings').enabled
    assert mesh.get_editor_property('lod_for_collision')==3 and editor.get_simple_collision_count(mesh)==0
    assert all(abs(a-b)<1e-6 for a,b in zip(editor.get_lod_screen_sizes(mesh),record['screen_sizes']))
    reports=[];first_needle_roots=None
    for level,lod in enumerate(record['lods']):
        assert mesh.get_num_triangles(level)==lod['triangles'] and editor.get_num_uv_channels(mesh,level)==3
        settings=editor.get_lod_build_settings(mesh,level)
        assert settings.use_full_precision_u_vs and not settings.use_high_precision_tangent_basis
        assert not settings.generate_lightmap_u_vs
        assert [editor.get_lod_material_slot(mesh,level,i) for i in range(mesh.get_num_sections(level))]==[0,1]
        description=mesh.get_static_mesh_description(level)
        expected,needle_roots=source_frames(SOURCE/lod['file']);actual=set()
        for index in range(description.get_vertex_instance_count()):
            identity=unreal.VertexInstanceID(index)
            xy=description.get_vertex_instance_uv(identity,1);za=description.get_vertex_instance_uv(identity,2)
            actual.add((xy.x,xy.y,za.x,za.y))
        for first,second in ((actual,expected),(expected,actual)):
            assert all(any(max(abs(a-b) for a,b in zip(frame,wanted))<1e-5 for wanted in second) for frame in first),'Imported wind pivots changed'
        dynamic=unreal.DynamicMesh()
        _,outcome=unreal.GeometryScript_AssetUtils.copy_mesh_from_static_mesh(mesh,dynamic,
            unreal.GeometryScriptCopyMeshFromAssetOptions(),unreal.GeometryScriptMeshReadLOD(
                lod_type=unreal.GeometryScriptLODType.RENDER_DATA,lod_index=level))
        assert outcome==unreal.GeometryScriptOutcomePins.SUCCESS
        wood=0;needles=0;stationary=0
        for triangle in range(dynamic.get_triangle_count()):
            _,a,b,c,valid=dynamic.get_triangle_vertex_colors(triangle);assert valid
            for color in (a,b,c):
                assert any(abs(color.a-value)<.005 for value in (0,.85,1)),color
                if color.a>.99:needles+=1
                elif color.a<.01:stationary+=1
                else:wood+=1
        assert stationary>0 and needles>0 and (wood>0 if level<3 else wood==0)
        if first_needle_roots is None:first_needle_roots=needle_roots
        else:assert needle_roots==first_needle_roots,'A distance LOD lost an entire needle bough'
        reports.append(dict(level=level,triangles=mesh.get_num_triangles(level),vertices=mesh.get_num_vertices(level),
            needle_boughs=len(needle_roots),stationary_vertices=stationary,moving_wood_vertices=wood))
    masters=[ROOT+'/Materials/M_Conifer'+role for role in ('Bark','Needles')]
    assert [s.material_interface.get_path_name().split('.')[0] for s in mesh.static_materials]==masters
    materials=[];statistics={}
    for path in masters:
        material=unreal.load_asset(path);materials.append(material)
        statistics[path]=str(unreal.MaterialEditingLibrary.get_statistics(material))
        materials.extend(unreal.load_asset(authored_surface_tiers.contract.authored_variant_path(path,tier))
                         for tier in authored_surface_tiers.contract.TIERS)
    authored_surface_tiers.verify_shader_maps(materials)
    for role in ('basecolor','normal','mask'):
        texture=unreal.load_asset(ROOT+'/Textures/T_ConiferBark_'+role)
        assert texture.blueprint_get_size_x()==1024 and texture.blueprint_get_size_y()==1024
        assert texture.get_editor_property('srgb')==(role=='basecolor')
        assert not texture.get_editor_property('never_stream')
        if role=='normal':assert texture.get_editor_property('flip_green_channel')
    registry=unreal.AssetRegistryHelpers.get_asset_registry()
    options=unreal.AssetRegistryDependencyOptions(include_soft_package_references=True,include_hard_package_references=True)
    pending=[mesh.get_path_name().split('.')[0],*[m.get_path_name().split('.')[0] for m in materials]];visited=set()
    while pending:
        package=pending.pop()
        if package in visited:continue
        visited.add(package)
        for dependency in registry.get_dependencies(package,options):
            path=str(dependency)
            if any(marker in path for marker in ('_LocalArtAuditions','/Transient','/__VolcanicConiferLODImport')):
                raise RuntimeError('Saved conifer depends on a temporary asset: '+path)
            if path.startswith('/Game/'):pending.append(path)
    report=dict(lods=reports,screen_sizes=list(editor.get_lod_screen_sizes(mesh)),statistics=statistics,
        saved_dependencies=len(visited),bounds=str(mesh.get_bounds()))
    write_json_atomic(Path(unreal.Paths.project_saved_dir())/'VolcanicConiferVerification.json',report,
        indent=2,encoding='ascii',trailing_newline=True)
    print('VOLCANIC_CONIFER_VERIFIED',json.dumps(report))


if __name__=='__main__':verify()
