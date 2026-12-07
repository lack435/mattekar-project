"""Verify the saved large green tree, including all sixteen branch frames."""
import json
import math
from pathlib import Path
import struct
import sys
import unreal

sys.path.insert(0,str(Path(__file__).resolve().parent))
import authored_surface_tiers
from manifest_io import write_json_atomic

ROOT='/Game/Mattekar/Rendition/WorldArt/TemperateCorner'
ASSET='temperate-swamp-large-green-tree'


def source_frames(path):
    data=path.read_bytes();size=struct.unpack_from('<I',data,12)[0]
    document=json.loads(data[20:20+size]);binary=20+size+8;frames=set()
    for primitive in document['meshes'][0]['primitives']:
        channels=[]
        for name in ('TEXCOORD_1','TEXCOORD_2'):
            accessor=document['accessors'][primitive['attributes'][name]]
            if accessor['componentType']!=5126 or accessor['type']!='VEC2':
                raise RuntimeError('Expected floating point semantic pivot UVs')
            view=document['bufferViews'][accessor['bufferView']]
            offset=binary+view.get('byteOffset',0)+accessor.get('byteOffset',0)
            channels.append([struct.unpack_from('<ff',data,offset+i*view.get('byteStride',8))
                             for i in range(accessor['count'])])
        frames.update(xy+za for xy,za in zip(*channels))
    return frames


def verify():
    if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world():
        raise RuntimeError('Stop PIE before checking imported mesh data')
    source=Path(unreal.Paths.project_dir())/'SourceArt/Mattekar/Rendition/WorldArt/TemperateCorner'
    mesh=unreal.load_asset(f'{ROOT}/{ASSET}/StaticMeshes/{ASSET}')
    editor=unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
    if mesh.get_num_lods()!=4 or mesh.get_editor_property('nanite_settings').enabled:
        raise RuntimeError('Expected four non-Nanite authored LODs')
    if mesh.get_editor_property('lod_for_collision')!=3:raise RuntimeError('Wrong presentation collision LOD')
    maximum=json.loads((source/(ASSET+'.provenance.json')).read_bytes())['geometry']['maximum_wind_offset_cm']
    for name in ('positive_bounds_extension','negative_bounds_extension'):
        value=mesh.get_editor_property(name)
        if min(value.x,value.y,value.z)<maximum:raise RuntimeError('Large green tree motion bounds are too small')
    reports=[]
    for level in range(4):
        name=ASSET+('-lod'+str(level) if level else '')
        record=json.loads((source/(name+'.provenance.json')).read_bytes())
        count=mesh.get_num_triangles(level)
        if count!=record['geometry']['triangles'] or (reports and count>=reports[-1]['triangles']):
            raise RuntimeError('Wetland LOD triangle mismatch')
        settings=editor.get_lod_build_settings(mesh,level)
        if not settings.use_full_precision_u_vs or settings.use_high_precision_tangent_basis or settings.generate_lightmap_u_vs or editor.get_num_uv_channels(mesh,level)!=3:
            raise RuntimeError('Wetland LOD lost semantic UV settings')
        sections=[editor.get_lod_material_slot(mesh,level,s) for s in range(mesh.get_num_sections(level))]
        if set(sections)!={0,1}:raise RuntimeError('Wetland LOD lost a material section')
        expected=source_frames(source/(name+'.glb'))
        description=mesh.get_static_mesh_description(level)
        actual=set();leaf_corners=0
        for index in range(description.get_vertex_instance_count()):
            identity=unreal.VertexInstanceID(index)
            xy=description.get_vertex_instance_uv(identity,1);za=description.get_vertex_instance_uv(identity,2)
            actual.add((xy.x,xy.y,za.x,za.y))
            leaf_corners+=description.get_vertex_instance_uv(identity,0).x<1.5
        for a,b in ((actual,expected),(expected,actual)):
            if any(not any(max(abs(x-y) for x,y in zip(frame,wanted))<1e-5 for wanted in b) for frame in a):
                raise RuntimeError('Wetland branch frames changed in import')
        if len(actual)!=16 or not leaf_corners:raise RuntimeError('Large green LOD lost a crown family')
        dynamic=unreal.DynamicMesh()
        _,outcome=unreal.GeometryScript_AssetUtils.copy_mesh_from_static_mesh(mesh,dynamic,
            unreal.GeometryScriptCopyMeshFromAssetOptions(),unreal.GeometryScriptMeshReadLOD(
                lod_type=unreal.GeometryScriptLODType.RENDER_DATA,lod_index=level))
        if outcome!=unreal.GeometryScriptOutcomePins.SUCCESS:raise RuntimeError('Cannot inspect render data')
        anchored,moving=0,0
        for triangle in range(dynamic.get_triangle_count()):
            _,a,b,c,valid=dynamic.get_triangle_vertex_colors(triangle)
            if not valid:raise RuntimeError('Missing render vertex colors')
            for color in (a,b,c):
                if not math.isfinite(color.a) or not -.00001<=color.a<=1.00001:
                    raise RuntimeError('Invalid motion mask')
                anchored+=color.a<.00001;moving+=color.a>.99999
        if not anchored or not moving:raise RuntimeError('Lost anchored or moving geometry')
        reports.append(dict(level=level,triangles=count,render_vertices=mesh.get_num_vertices(level),
            sections=sections,frames=len(actual),leaf_corners=leaf_corners,anchored=anchored,moving=moving))
        print('WETLAND_LOD_VERIFIED',json.dumps(reports[-1]))
    masters=[f'{ROOT}/M_SwampLargeGreenBark',f'{ROOT}/M_SwampYellowLeaves']
    materials=[];statistics={}
    for master in masters:
        parent=unreal.load_asset(master);materials.append(parent)
        statistics[master]=str(unreal.MaterialEditingLibrary.get_statistics(parent))
        materials.extend(unreal.load_asset(authored_surface_tiers.contract.authored_variant_path(master,tier))
                         for tier in authored_surface_tiers.contract.TIERS)
    authored_surface_tiers.verify_shader_maps(materials)
    registry=unreal.AssetRegistryHelpers.get_asset_registry()
    options=unreal.AssetRegistryDependencyOptions(include_soft_package_references=True,include_hard_package_references=True)
    pending=[mesh.get_path_name().split('.')[0],*[m.get_path_name().split('.')[0] for m in materials]]
    visited=set()
    while pending:
        package=pending.pop()
        if package in visited:continue
        visited.add(package)
        for dependency in registry.get_dependencies(package,options):
            path=str(dependency)
            if any(marker in path for marker in ('_LocalArtAuditions','/Transient','/__TemperateLODImport')):
                raise RuntimeError('Saved wetland tree depends on an audition: '+path)
            if path.startswith('/Game/'):pending.append(path)
    report=dict(lods=reports,screens=list(editor.get_lod_screen_sizes(mesh)),statistics=statistics,
        saved_dependencies=len(visited),material_paths=[m.get_path_name() for m in materials])
    output=Path(unreal.Paths.project_saved_dir())/'LargeGreenTreeVerification.json'
    write_json_atomic(output,report,indent=2,encoding='ascii',trailing_newline=True)
    print('LARGE_GREEN_TREE_VERIFIED',json.dumps(report))


if __name__=='__main__':verify()
