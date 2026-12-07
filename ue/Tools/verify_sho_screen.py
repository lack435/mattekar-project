"""Verify the saved screen, its dependency closure and normal live resolution."""
from pathlib import Path
import sys
import unreal

HERE = Path(__file__).resolve().parent
sys.path.insert(0,str(HERE))
sys.path.insert(0,str(HERE.parents[1]))
from tools.world_art import sho_screen_catalog as screen
from art_preview_session import TAG, source_tag
from material_weather_intent import require
from art_asset_audit import dependencies


def saved():
    payload, data = screen.validate_source()
    mesh = unreal.load_asset(screen.MESH_PATH)
    finish = unreal.load_asset(screen.MATERIAL_PATH)
    texture = unreal.load_asset(screen.TEXTURE_PATH)
    if not isinstance(mesh,unreal.StaticMesh) or mesh.get_num_lods()!=len(data['lods']):
        raise RuntimeError('Missing saved screen LODs')
    editor = unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
    counts = [mesh.get_num_triangles(i) for i in range(mesh.get_num_lods())]
    if counts!=payload['triangles'] or any(mesh.get_num_sections(i)!=1 for i in range(3)):
        raise RuntimeError('Saved screen topology or material sections changed')
    if any(abs(a-b)>.0001 for a,b in zip(editor.get_lod_screen_sizes(mesh),data['screen_sizes'],strict=True)):
        raise RuntimeError('Screen LOD thresholds changed')
    if mesh.get_material(0)!=finish or len(mesh.get_editor_property('static_materials'))!=1:
        raise RuntimeError('Screen lost its accepted saved material')
    if mesh.get_editor_property('nanite_settings').enabled or mesh.get_editor_property('generate_mesh_distance_field'):
        raise RuntimeError('Unexpected dense screen representation')
    if mesh.get_editor_property('lod_for_collision')!=unreal.AcAuthoredMeshCollisionLibrary.get_wanted_collision_lod(mesh):
        raise RuntimeError('Screen camera collision LOD differs from policy')
    if not isinstance(texture,unreal.Texture2D) or texture.get_editor_property('never_stream'):
        raise RuntimeError('Screen painting is missing or cannot stream')
    if (texture.get_editor_property('mip_gen_settings')==unreal.TextureMipGenSettings.TMGS_NO_MIPMAPS
            or max(texture.blueprint_get_size_x(),texture.blueprint_get_size_y())>2048):
        raise RuntimeError('Screen painting lost its mipmap or resolution budget')
    require(finish,screen.MATERIAL_PATH)
    errors = unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(finish)
    if errors:
        raise RuntimeError(str(errors))
    packages, warnings = dependencies([screen.MESH_PATH])
    wanted = {'ue/Content/'+path.split('.')[0][len('/Game/'):]+'.uasset'
              for path in (screen.MESH_PATH,screen.MATERIAL_PATH,screen.TEXTURE_PATH)}
    if warnings or not wanted <= set(packages):
        raise RuntimeError('Screen saved dependency closure failed: '+str(warnings))
    print('SHO_SCREEN_SAVED_PASS',counts,'packages',packages)
    print('SHO_SCREEN_SHADER_STATS',unreal.MaterialEditingLibrary.get_statistics(finish))
    print('SHO_SCREEN_TEXTURE',texture.blueprint_get_size_x(),texture.blueprint_get_size_y(),
          texture.get_editor_property('power_of_two_mode'),texture.get_editor_property('mip_gen_settings'))


def live():
    world = unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world()
    if not world:
        raise RuntimeError('Start PIE before verifying screen resolution')
    count = 0
    for actor in unreal.GameplayStatics.get_all_actors_of_class(world,unreal.Actor):
        if TAG in [str(tag) for tag in actor.tags]:
            raise RuntimeError('An art audition actor remains')
        for component in actor.get_components_by_class(unreal.StaticMeshComponent):
            if source_tag(screen.IDENTITY) not in [str(tag) for tag in component.component_tags]:
                continue
            if not component.static_mesh or component.static_mesh.get_path_name()!=screen.MESH_PATH:
                raise RuntimeError('Screen did not resolve its saved mesh: '+component.get_path_name())
            if component.get_editor_property('forced_lod_model')!=0:
                raise RuntimeError('Forced screen LOD remains')
            material = component.get_material(0)
            base = material if isinstance(material,unreal.Material) else material.get_base_material() if material else None
            if not base or base.get_path_name().split('.')[0]!=screen.MATERIAL_PATH:
                raise RuntimeError('Screen retained a retail or audition material')
            count += component.get_instance_count() if isinstance(component,unreal.InstancedStaticMeshComponent) else 1
    if not count:
        raise RuntimeError('No screen is resident')
    print('SHO_SCREEN_LIVE_PASS',count,'native placements, automatic saved LODs, no audition')


if __name__=='__main__':
    live() if len(sys.argv)>1 and sys.argv[1]=='live' else saved()
