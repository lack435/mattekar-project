"""Verify the accepted cave boulder also reaches native scenery batches."""
import json
from pathlib import Path
import sys
import unreal

HERE=Path(__file__).resolve().parent
sys.path.insert(0,str(HERE));sys.path.insert(0,str(HERE.parents[1]))
from tools.world_art import cave_boulder_catalog as boulder
from art_preview_session import TAG,source_tag


def saved():
    boulder.validate_source()
    metadata=json.loads((boulder.SOURCE/'provenance.json').read_bytes())
    large=boulder.validate_large_source()
    editor=unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
    for path,expected in ((boulder.MESH_PATH,metadata['triangles']['Boulder']),
                          (boulder.LARGE_MESH_PATH,large['triangles'])):
        mesh=unreal.load_asset(path)
        if not mesh or mesh.get_num_lods()!=3:raise RuntimeError('Missing boulder LOD chain: '+path)
        counts=[mesh.get_num_triangles(i) for i in range(3)]
        if counts!=expected or any(mesh.get_num_sections(i)!=1 for i in range(3)):
            raise RuntimeError('Boulder topology/sections changed: '+path)
        screens=editor.get_lod_screen_sizes(mesh)
        if len(screens)!=3 or any(abs(a-b)>.0001 for a,b in zip(screens,[1,.35,.12])):
            raise RuntimeError('Boulder LOD thresholds changed: '+path)
        if mesh.get_material(0).get_path_name()!=boulder.MATERIAL_PATH:
            raise RuntimeError('Boulder lost its shared cave finish: '+path)
        if path==boulder.LARGE_MESH_PATH and mesh.get_editor_property('lod_for_collision')!=unreal.AcAuthoredMeshCollisionLibrary.get_wanted_collision_lod(mesh):
            raise RuntimeError('Large boulder camera collision LOD changed')
        print('CAVE_BOULDER_SAVED_MESH',path,counts,list(screens))
    root=boulder.MESH_PATH.rsplit('/',1)[0]
    import surface_shader_variants as tiers
    master=root+'/M_Exterior'
    for path in [master]+[tiers.authored_variant_path(master,tier) for tier in tiers.TIERS]:
        material=unreal.load_asset(path)
        if not material:raise RuntimeError('Missing cave stone surface tier '+path)
        errors=unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(material)
        if errors:raise RuntimeError('Cave stone shader error '+str(errors))
    print('CAVE_BOULDER_SAVED_PASS','both shapes, shared cave finish and surface tiers')


def live():
    world=unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world()
    if not world:raise RuntimeError('Start PIE before checking scenery boulders')
    tags={source_tag(identity):path for identity,path in boulder.ROUTES.items()};counts={}
    components=0
    for actor in unreal.GameplayStatics.get_all_actors_of_class(world,unreal.Actor):
        if TAG in [str(t) for t in actor.tags]:raise RuntimeError('Temporary art preview remains')
        for component in actor.get_components_by_class(unreal.StaticMeshComponent):
            matches=set(tags).intersection(str(t) for t in component.component_tags)
            if not matches:continue
            if not component.static_mesh or any(component.static_mesh.get_path_name()!=tags[tag] for tag in matches):
                raise RuntimeError('Boulder did not select saved mesh: '+component.get_path_name())
            if component.get_editor_property('forced_lod_model')!=0:raise RuntimeError('Forced boulder LOD remains')
            number=component.get_instance_count() if isinstance(component,unreal.InstancedStaticMeshComponent) else 1
            components+=1
            for tag in matches:counts[tag]=counts.get(tag,0)+number
    if not counts:raise RuntimeError('No matching boulders resident')
    print('CAVE_BOULDER_LIVE_PASS',components,'components;',counts,'automatic saved LODs; no audition')


if __name__=='__main__':live() if len(sys.argv)>1 and sys.argv[1]=='live' else saved()
