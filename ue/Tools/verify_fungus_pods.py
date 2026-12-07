"""Verify saved fungal render LODs, semantic channels, shader and dependency closure."""
import json
import math
from pathlib import Path
import sys
import unreal

sys.path.insert(0,str(Path(__file__).resolve().parent))
import authored_surface_tiers
from import_fungus_pods import ASSETS,MATERIAL,ROOT


def verify():
    if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world():
        raise RuntimeError('Stop PIE before verifying saved fungal source meshes')
    source=Path(unreal.Paths.project_dir())/'SourceArt/Mattekar/Rendition/WorldArt/TemperateCorner'
    editor=unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
    master=ROOT+'/'+MATERIAL
    material=unreal.load_asset(master)
    if not material.get_editor_property('dithered_lod_transition'):
        raise RuntimeError('Fungal LOD transitions must be dithered')
    if not unreal.MaterialEditingLibrary.get_material_property_input_node(material,unreal.MaterialProperty.MP_EMISSIVE_COLOR):
        raise RuntimeError('Missing fungal bioluminescence')
    materials=[material]+[unreal.load_asset(authored_surface_tiers.contract.authored_variant_path(master,tier))
                          for tier in authored_surface_tiers.contract.TIERS]
    authored_surface_tiers.verify_shader_maps(materials)
    texture=unreal.load_asset(ROOT+'/T_FungusPodPigment')
    if not texture or texture.srgb or texture.compression_settings!=unreal.TextureCompressionSettings.TC_GRAYSCALE:
        raise RuntimeError('Pod pigment mask must be linear grayscale')
    if [texture.blueprint_get_size_x(),texture.blueprint_get_size_y()]!=[512,1024]:
        raise RuntimeError('Pod pigment mask dimensions changed')
    meshes=[];reports={}
    for name in ASSETS:
        mesh=unreal.load_asset(ROOT+'/'+name+'/StaticMeshes/'+name)
        meshes.append(mesh)
        if mesh.get_num_lods()!=4 or mesh.get_editor_property('nanite_settings').enabled:
            raise RuntimeError('Expected four classic authored fungal LODs')
        if editor.get_simple_collision_count(mesh) or editor.get_convex_collision_count(mesh) or mesh.get_editor_property('has_navigation_data'):
            raise RuntimeError('Fungal visual replacement must retain native collision/navigation')
        record=json.loads((source/(name+'.provenance.json')).read_bytes())
        if any(abs(a-b)>.0001 for a,b in zip(editor.get_lod_screen_sizes(mesh),record['lod']['screen_sizes'])):
            raise RuntimeError('Fungal screen thresholds changed')
        for key in ('positive_bounds_extension','negative_bounds_extension'):
            value=mesh.get_editor_property(key)
            if min(value.x,value.y,value.z)<record['geometry']['maximum_wind_offset_cm']:
                raise RuntimeError('Fungal wind bounds too small')
        counts=[]
        for level in range(4):
            lod_name=name+('-lod'+str(level) if level else '')
            expected=json.loads((source/(lod_name+'.provenance.json')).read_bytes())
            count=mesh.get_num_triangles(level);counts.append(count)
            if count!=expected['geometry']['triangles']:
                raise RuntimeError('Fungal render topology changed: '+lod_name)
            build=editor.get_lod_build_settings(mesh,level)
            if not build.use_full_precision_u_vs or build.generate_lightmap_u_vs or editor.get_num_uv_channels(mesh,level)!=3:
                raise RuntimeError('Fungal semantic UV settings changed')
            for section in range(mesh.get_num_sections(level)):
                slot=editor.get_lod_material_slot(mesh,level,section)
                if slot!=0 or mesh.get_material(slot)!=material:
                    raise RuntimeError('Fungal LOD lost saved material')
            description=mesh.get_static_mesh_description(level)
            veins=blades=husks=0
            for index in range(description.get_vertex_instance_count()):
                identity=unreal.VertexInstanceID(index)
                uv=description.get_vertex_instance_uv(identity,0)
                if not (abs(uv.x)<1e-5 or 1-1e-5<=uv.x<=1.40001 or abs(uv.x-2)<1e-5):raise RuntimeError('Fungal tissue regions mixed during reduction')
                veins+=abs(uv.x-2)<1e-5
                blades+=.5<uv.x<1.5
                husks+=abs(uv.x)<1e-5
                for channel in (1,2):
                    pivot=description.get_vertex_instance_uv(identity,channel)
                    if max(abs(pivot.x),abs(pivot.y))>1e-5:
                        raise RuntimeError('Fungal rooted pivot changed during import')
            if min(veins,blades,husks)<18:
                raise RuntimeError('Fungal LOD lost a tissue/lesion channel')
            dynamic=unreal.DynamicMesh()
            _,outcome=unreal.GeometryScript_AssetUtils.copy_mesh_from_static_mesh(
                mesh,dynamic,unreal.GeometryScriptCopyMeshFromAssetOptions(),
                unreal.GeometryScriptMeshReadLOD(lod_type=unreal.GeometryScriptLODType.RENDER_DATA,lod_index=level))
            if outcome!=unreal.GeometryScriptOutcomePins.SUCCESS:
                raise RuntimeError('Cannot inspect fungal render colors')
            low=1;high=0
            for triangle in range(dynamic.get_triangle_count()):
                _,a,b,c,valid=dynamic.get_triangle_vertex_colors(triangle)
                if not valid:raise RuntimeError('Fungal render colors missing')
                for color in (a,b,c):
                    if not math.isfinite(color.a) or not 0<=color.a<=.079:
                        raise RuntimeError('Fungal motion alpha corrupt')
                    low=min(low,color.a);high=max(high,color.a)
            if low>.001 or high<.06:raise RuntimeError('Fungal anchored/moving mask lost')
            print('FUNGAL_LOD_VERIFIED',lod_name,count,'vein/blade/husk corners',veins,blades,husks)
        if any(a<=b for a,b in zip(counts,counts[1:])):raise RuntimeError('Fungal LOD counts must decrease')
        reports[name]=counts
    registry=unreal.AssetRegistryHelpers.get_asset_registry()
    options=unreal.AssetRegistryDependencyOptions(include_soft_package_references=True,include_hard_package_references=True)
    pending=[asset.get_path_name().split('.')[0] for asset in meshes+materials];visited=set()
    while pending:
        package=pending.pop()
        if package in visited:continue
        visited.add(package)
        for dependency in registry.get_dependencies(package,options):
            path=str(dependency)
            if any(marker in path for marker in ('_LocalArtAuditions','/Transient','/__TemperateLODImport')):
                raise RuntimeError('Saved fungus depends on an audition: '+path)
            if path.startswith('/Game/'):pending.append(path)
    print('FUNGUS_POD_FAMILY_VERIFIED',json.dumps(reports),'saved packages',len(visited))


if __name__=='__main__':verify()
