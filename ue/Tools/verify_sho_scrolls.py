"""Saved scroll budgets/dependencies and live native-painting bindings."""
from pathlib import Path
import sys
import unreal

HERE=Path(__file__).resolve().parent
sys.path.insert(0,str(HERE))
sys.path.insert(0,str(HERE.parents[1]))
from tools.world_art import sho_scroll_catalog as scrolls
from art_asset_audit import dependencies
from art_preview_session import TAG,source_tag
from material_weather_intent import require


def saved():
    payload,_=scrolls.validate_source()
    editor=unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
    material=unreal.load_asset(scrolls.MATERIAL_PATH)
    require(material,scrolls.MATERIAL_PATH)
    errors=unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(material)
    if errors:
        raise RuntimeError(str(errors))
    for key,path in scrolls.MESHES.items():
        mesh=unreal.load_asset(path)
        if not mesh or mesh.get_num_lods()!=3 or [mesh.get_num_triangles(i) for i in range(3)]!=payload['triangles']:
            raise RuntimeError('Saved scroll topology mismatch: '+key)
        if (any(mesh.get_num_sections(i)!=1 for i in range(3)) or mesh.get_material(0)!=material
                or any(abs(a-b)>.0001 for a,b in zip(editor.get_lod_screen_sizes(mesh),payload['screen_sizes'],strict=True))
                or mesh.get_editor_property('nanite_settings').enabled or mesh.get_editor_property('generate_mesh_distance_field')
                or editor.get_simple_collision_count(mesh)!=0
                or mesh.get_editor_property('lod_for_collision')!=unreal.AcAuthoredMeshCollisionLibrary.get_wanted_collision_lod(mesh)):
            raise RuntimeError('Saved scroll sections/LOD/camera policy mismatch: '+key)
        surface=next(surface for route_key,surface in scrolls.ROUTES.values() if route_key==key)
        if str(mesh.get_editor_property('static_materials')[0].material_slot_name)!='native_painting_0x%08X'%surface:
            raise RuntimeError('Saved native painting slot identity mismatch')
    for pin,path in scrolls.TEXTURES.items():
        texture=unreal.load_asset(path)
        if not texture or texture.get_editor_property('never_stream') or texture.get_editor_property('srgb')!=(pin!='Response'):
            raise RuntimeError('Scroll texture colour/streaming mismatch: '+pin)
        if pin=='Response' and texture.get_editor_property('compression_settings')!=unreal.TextureCompressionSettings.TC_BC7:
            raise RuntimeError('Scroll packed response lost alpha/linear BC7')
    packages,warnings=dependencies(list(scrolls.MESHES.values()))
    expected={'ue/Content/'+path.split('.')[0][len('/Game/'):]+'.uasset'
              for path in [*scrolls.MESHES.values(),scrolls.MATERIAL_PATH,*scrolls.TEXTURES.values()]}
    if warnings or set(packages)!=expected:
        raise RuntimeError('Unexpected scroll dependency closure: '+str((packages,warnings)))
    print('SHO_SCROLL_SAVED_PASS',len(scrolls.MESHES),'posed meshes',payload['triangles'],'packages',packages)
    print('SHO_SCROLL_SHADER_STATS',unreal.MaterialEditingLibrary.get_statistics(material))


def live():
    world=unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world()
    if not world:
        raise RuntimeError('Start normal PIE before verifying scrolls')
    counts={identity:0 for identity in scrolls.ROUTES}
    for actor in unreal.GameplayStatics.get_all_actors_of_class(world,unreal.Actor):
        if TAG in [str(tag) for tag in actor.tags]:
            raise RuntimeError('An art audition remains')
        for component in actor.get_components_by_class(unreal.StaticMeshComponent):
            tags=[str(tag) for tag in component.component_tags]
            identity=next((identity for identity in counts if source_tag(identity) in tags),None)
            if identity is None:
                continue
            key,_=scrolls.ROUTES[identity]
            mesh=component.static_mesh
            if not mesh or mesh.get_path_name().split('.')[0]!=scrolls.MESHES[key]:
                raise RuntimeError('Scroll still resolves native/wrong mesh: %08X'%identity)
            material=component.get_material(0)
            if not isinstance(material,unreal.MaterialInstanceDynamic) or material.get_base_material().get_path_name().split('.')[0]!=scrolls.MATERIAL_PATH:
                raise RuntimeError('Scroll native painting MID is missing')
            painting=material.get_texture_parameter_value('Painting')
            if not painting or not painting.get_path_name().startswith('/Engine/Transient.'):
                raise RuntimeError('Scroll painting is not native runtime content')
            if component.get_editor_property('forced_lod_model')!=0 or component.get_editor_property('hidden_in_game'):
                raise RuntimeError('Hidden preview or forced scroll LOD remains')
            counts[identity]+=component.get_instance_count() if isinstance(component,unreal.InstancedStaticMeshComponent) else 1
    if not counts[0x01000E9F] or not counts[0x01000EB9]:
        raise RuntimeError('Both primary artworks must be resident for the live check')
    print('SHO_SCROLL_LIVE_PASS',{('%08X'%identity):count for identity,count in counts.items()},'native artwork; automatic saved LODs; no audition')


if __name__=='__main__':
    live() if len(sys.argv)>1 and sys.argv[1]=='live' else saved()
