"""Verify saved palm LODs, surface tiers and native permanent placement routing."""
from pathlib import Path
import sys

import unreal

HERE=Path(__file__).resolve().parent
sys.path.insert(0,str(HERE))
sys.path.insert(0,str(HERE.parents[1]))
from tools.world_art.beach_palm_catalog import ASSET_ROOT,MESH_PATH,IDENTITIES,validate_source
from art_preview_session import TAG,source_tag


def saved():
    data=validate_source()
    mesh=unreal.load_asset(MESH_PATH)
    if not mesh or mesh.get_num_lods()!=5:raise RuntimeError('Missing saved palm LOD chain')
    counts=[mesh.get_num_triangles(level) for level in range(5)]
    if counts!=[len(g['triangles'])//3 for g in data['lods']]:raise RuntimeError('Palm topology changed')
    editor=unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
    screens=editor.get_lod_screen_sizes(mesh)
    if len(screens)!=5 or any(abs(a-b)>.0001 for a,b in zip(screens,data['screen_sizes'])):
        raise RuntimeError('Palm screen thresholds changed: '+str(screens))
    if mesh.get_editor_property('nanite_settings').enabled:raise RuntimeError('Unexpected Nanite palm')
    if editor.get_simple_collision_count(mesh) or editor.get_convex_collision_count(mesh):
        raise RuntimeError('Authored palm must retain native gameplay collision')
    for level in range(5):
        if mesh.get_num_sections(level)!=1:raise RuntimeError('Palm lost single-material draw')
    master=ASSET_ROOT+'/M_BeachPalm'
    if mesh.get_material(0).get_path_name()!=master+'.M_BeachPalm':raise RuntimeError('Palm material binding changed')
    import surface_shader_variants as tiers
    for path in [master]+[tiers.authored_variant_path(master,tier) for tier in tiers.TIERS]:
        material=unreal.load_asset(path)
        if not material:raise RuntimeError('Missing saved palm surface tier '+path)
        errors=unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(material)
        if errors:raise RuntimeError('Palm shader error '+str(errors))
    print('PALM_SAVED_PASS',counts,'screen sizes',screens,'one material; native collision; five shader maps')


def live():
    world=unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world()
    if not world:raise RuntimeError('Start PIE before checking permanent palms')
    tags={source_tag(identity) for identity in IDENTITIES}
    components=instances=0
    for actor in unreal.GameplayStatics.get_all_actors_of_class(world,unreal.Actor):
        if TAG in [str(tag) for tag in actor.tags]:raise RuntimeError('Temporary art preview remains active')
        for component in actor.get_components_by_class(unreal.StaticMeshComponent):
            if not tags.intersection(str(tag) for tag in component.component_tags):continue
            if not component.static_mesh or component.static_mesh.get_path_name()!=MESH_PATH:
                raise RuntimeError('Native palm did not select saved replacement')
            if component.get_editor_property('forced_lod_model')!=0:
                raise RuntimeError('Permanent palm has forced preview LOD')
            count=component.get_instance_count() if isinstance(component,unreal.InstancedStaticMeshComponent) else 1
            components+=1;instances+=count
    if not instances:raise RuntimeError('No permanent white-barked palms resident')
    print('PALM_LIVE_PASS',components,'native components;',instances,'placements; automatic LODs; no preview')


if __name__=='__main__':live() if len(sys.argv)>1 and sys.argv[1]=='live' else saved()
