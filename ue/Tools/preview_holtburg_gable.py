"""Bounded, unsaved gable facing; source collision and door remain authoritative."""
from pathlib import Path
import runpy
import sys
import unreal

sys.path.insert(0,str(Path(__file__).resolve().parent))
from preview_holtburg_tavern_patch import material, valid


def restore():
    state=getattr(unreal,'_tavern_gable',None)
    if not state:return
    if state['tick'] is not None:unreal.unregister_slate_post_tick_callback(state['tick'])
    for actor in state['actors']:
        if valid(actor):actor.destroy_actor()
    unreal._tavern_gable=None


def preview(source,maps):
    restore()
    patch=getattr(unreal,'_holtburg_tavern_patch',None)
    if not patch:raise RuntimeError('Apply tavern materials first')
    w=unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world()
    if not w:raise RuntimeError('Start PIE first')
    origin=unreal.GameplayStatics.get_world_origin_location(w)
    owner=None
    for actor in unreal.GameplayStatics.get_all_actors_of_class(w,unreal.Actor):
        for component in actor.get_components_by_class(unreal.StaticMeshComponent):
            names={str(n) for n in component.get_material_slot_names()}
            if not {'surface_0x08000660','surface_0x080007E5','surface_0x080007E3'} <= names:continue
            center,extent,_=unreal.SystemLibrary.get_component_bounds(component)
            if abs(center.x+origin.x-3255600)<10 and abs(center.y+origin.y+3459562.5)<1000:
                # Remastered building detail intentionally hides the retail
                # component. Follow the visible replacement when present.
                owner=next((c for c in actor.get_components_by_class(unreal.StaticMeshComponent)
                            if 'detail_7' in {str(n) for n in c.get_material_slot_names()}),component)
                break
        if owner:break
    if not owner:raise RuntimeError('Tavern exterior is not loaded')
    source=Path(source);maps=Path(maps)
    textures=dict(patch['textures']);textures['stone']={}
    for channel in ('base','normal','orm'):
        task=unreal.AssetImportTask()
        for key,value in dict(filename=str(maps/f'plaster_{channel}.png'),destination_path='/Game/_LocalArtAuditions/Gable',destination_name=f'plaster_{channel}',automated=True,replace_existing=True,save=False).items():task.set_editor_property(key,value)
        task.set_editor_property('factory',unreal.TextureFactory())
        unreal.AssetToolsHelpers.get_asset_tools().import_asset_tasks([task])
        tex=unreal.load_asset(f'/Game/_LocalArtAuditions/Gable/plaster_{channel}')
        if not tex:raise RuntimeError('Missing plaster '+channel)
        tex.set_editor_property('srgb',channel=='base')
        tex.set_editor_property('compression_settings',unreal.TextureCompressionSettings.TC_DEFAULT if channel=='base' else unreal.TextureCompressionSettings.TC_VECTOR_DISPLACEMENTMAP)
        tex.set_editor_property('never_stream',True)
        textures['stone'][channel]=tex
    state=dict(actors=[],materials=[],meshes=[],tick=None,patch=patch,restore=restore)
    unreal._tavern_gable=state
    try:
        # Product-owned measured envelope. Generator receives dimensions only.
        parts=runpy.run_path(str(source/'gable.py'))['build'](1000,650,190,250)
        for role,(name,data) in enumerate(parts.items()):
            mat=material(textures,source/'gable.hlsl',role);state['materials'].append(mat)
            mesh=unreal.AcHoltburgPreviewLibrary.create_grass_mesh([unreal.Vector(*v) for v in data['vertices']],data['triangles'],[unreal.LinearColor(*v) for v in data['colors']],[unreal.Vector2D(*v) for v in data['uvs']],mat, vertex_color_encoding=unreal.AcPreviewVertexColorEncoding.LEGACY_SRGB)
            if not mesh:raise RuntimeError('Mesh creation failed: '+name)
            state['meshes'].append(mesh)
            origin=unreal.GameplayStatics.get_world_origin_location(w)
            # Existing authored trim projects 6.8 cm; clear it with the new facing.
            transform=unreal.Transform(location=unreal.Vector(3255050-origin.x,-3460108-origin.y,9750-origin.z))
            component=unreal.AcHoltburgPreviewLibrary.create_grass_preview(w,mesh,[transform])
            if not component:raise RuntimeError('Instance creation failed: '+name)
            actor=component.get_owner();state['actors'].append(actor);actor.tags=['HoltburgTavernGableAudition']
            if component.get_collision_enabled()!=unreal.CollisionEnabled.NO_COLLISION:raise RuntimeError('Gable must have no collision')
        def tick(_):
            if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world()!=w or getattr(unreal,'_holtburg_tavern_patch',None) is not patch or not valid(owner):
                restore();return
            for actor in state['actors']:actor.set_actor_hidden_in_game(not owner.is_visible())
        state['tick']=unreal.register_slate_post_tick_callback(tick)
        print('TAVERN_GABLE ready:',list(parts),'NoCollision')
    except Exception:
        restore();raise


if __name__=='__main__':
    if sys.argv[1:] == ['restore']:restore()
    else:preview(*sys.argv[1:])
