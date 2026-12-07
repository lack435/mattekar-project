"""Verify saved table budgets, dependency closure and normal native resolution."""
from pathlib import Path
import sys
import unreal

HERE=Path(__file__).resolve().parent
sys.path.insert(0,str(HERE))
sys.path.insert(0,str(HERE.parents[1]))
from tools.world_art import sho_table_catalog as table
from art_preview_session import TAG, source_tag
from art_asset_audit import dependencies
from material_weather_intent import require


def saved():
    payload,data=table.validate_source()
    mesh=unreal.load_asset(table.MESH_PATH)
    material=unreal.load_asset(table.MATERIAL_PATH)
    if not isinstance(mesh,unreal.StaticMesh) or mesh.get_num_lods()!=3:
        raise RuntimeError('Missing saved table LODs')
    editor=unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
    counts=[mesh.get_num_triangles(i) for i in range(3)]
    if counts!=payload['triangles'] or any(mesh.get_num_sections(i)!=1 for i in range(3)):
        raise RuntimeError('Saved table topology/sections changed')
    if any(abs(a-b)>.0001 for a,b in zip(editor.get_lod_screen_sizes(mesh),data['screen_sizes'],strict=True)):
        raise RuntimeError('Saved table LOD thresholds changed')
    if mesh.get_material(0)!=material or len(mesh.get_editor_property('static_materials'))!=1:
        raise RuntimeError('Saved table lost its accepted material')
    if mesh.get_editor_property('nanite_settings').enabled or mesh.get_editor_property('generate_mesh_distance_field'):
        raise RuntimeError('Unexpected dense table representation')
    if mesh.get_editor_property('lod_for_collision')!=unreal.AcAuthoredMeshCollisionLibrary.get_wanted_collision_lod(mesh):
        raise RuntimeError('Table camera collision LOD differs from policy')
    require(material,table.MATERIAL_PATH)
    errors=unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(material)
    if errors:
        raise RuntimeError(str(errors))
    for path in table.TEXTURES.values():
        texture=unreal.load_asset(path)
        if (not isinstance(texture,unreal.Texture2D) or texture.get_editor_property('never_stream')
                or texture.get_editor_property('mip_gen_settings')==unreal.TextureMipGenSettings.TMGS_NO_MIPMAPS):
            raise RuntimeError('Shared table texture is missing or not streaming/mipped: '+path)
    packages,warnings=dependencies([table.MESH_PATH])
    wanted={'ue/Content/'+path.split('.')[0][len('/Game/'):]+'.uasset'
            for path in [table.MESH_PATH,table.MATERIAL_PATH,*table.TEXTURES.values()]}
    if warnings or set(packages)!=wanted:
        raise RuntimeError('Unexpected table dependency closure: '+str((packages,warnings)))
    print('SHO_TABLE_SAVED_PASS',counts,'packages',packages)
    print('SHO_TABLE_SHADER_STATS',unreal.MaterialEditingLibrary.get_statistics(material))


def live():
    world=unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world()
    if not world:
        raise RuntimeError('Start PIE to verify normal table resolution')
    count=0
    for actor in unreal.GameplayStatics.get_all_actors_of_class(world,unreal.Actor):
        if TAG in [str(tag) for tag in actor.tags]:
            raise RuntimeError('An art audition actor remains')
        for component in actor.get_components_by_class(unreal.StaticMeshComponent):
            if source_tag(table.IDENTITY) not in [str(tag) for tag in component.component_tags]:
                continue
            if not component.static_mesh or component.static_mesh.get_path_name()!=table.MESH_PATH:
                raise RuntimeError('Table did not resolve its saved mesh: '+component.get_path_name())
            if component.get_editor_property('forced_lod_model')!=0:
                raise RuntimeError('Forced table LOD remains')
            material=component.get_material(0)
            base=material if isinstance(material,unreal.Material) else material.get_base_material() if material else None
            if not base or base.get_path_name().split('.')[0]!=table.MATERIAL_PATH:
                raise RuntimeError('Table retained an audition/retail material')
            count+=component.get_instance_count() if isinstance(component,unreal.InstancedStaticMeshComponent) else 1
    if not count:
        raise RuntimeError('No table is resident')
    print('SHO_TABLE_LIVE_PASS',count,'native placements; automatic saved LODs; no audition')


if __name__=='__main__':
    live() if len(sys.argv)>1 and sys.argv[1]=='live' else saved()
