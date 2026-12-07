"""Reversible exact-actor lockpick forge audition; retains simulation and collision."""
import json
from pathlib import Path
import sys
import time
import unreal

sys.path.insert(0,str(Path(__file__).resolve().parent))
from preview_holtburg_pedestal import valid, remastered, rendition_subsystem

STATE='_lockpick_forge_audition'
ROOT='/Game/Mattekar/Rendition/Holtburg/Fixtures/Props/'


def restore():
    state=getattr(unreal,STATE,None)
    if not state:return
    if state['tick'] is not None:unreal.unregister_slate_post_tick_callback(state['tick'])
    if valid(state['source']):
        state['source'].set_visibility(state['visible'])
        state['source'].set_hidden_in_game(state['hidden'],False)
    for c in state['clones']:
        if valid(c):c.get_owner().destroy_actor()
    setattr(unreal,STATE,None)
    print('LOCKPICK_FORGE_RESTORED')


def preview(directory,actor_path):
    restore()
    world=unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world()
    actors=[a for a in unreal.GameplayStatics.get_all_actors_of_class(world,unreal.Actor)
            if a.get_path_name()==actor_path]
    if len(actors)!=1:raise RuntimeError('Resolve the live lockpick forge first')
    source=actors[0].get_component_by_class(unreal.SkeletalMeshComponent)
    if not source or source.get_num_bones()!=2 or source.get_num_materials()!=3:
        raise RuntimeError('Unexpected lockpick forge layout')
    data=json.loads((Path(directory)/'lockpick-forge.json').read_text(encoding='ascii'))
    if data['schema']!='mattekar.authored-prop.v1' or data['spdx_license']!='MIT':
        raise ValueError('Unsupported authored forge payload')
    state=dict(source=source,visible=source.is_visible(),hidden=source.hidden_in_game,
               collision=source.get_collision_enabled(),clones=[],meshes=[],tick=None,last=0)
    setattr(unreal,STATE,state)
    try:
        for role,g in data['parts'].items():
            mat=unreal.load_asset(ROOT+'M_forge_'+role)
            if not mat:raise RuntimeError('Missing shared forge material: '+role)
            mesh=unreal.AcHoltburgPreviewLibrary.create_grass_mesh(
                [unreal.Vector(*v) for v in g['vertices']],g['triangles'],
                [unreal.LinearColor(*v) for v in g['colors']],
                [unreal.Vector2D(*v) for v in g['uvs']],mat, vertex_color_encoding=unreal.AcPreviewVertexColorEncoding.LEGACY_SRGB)
            if not mesh:raise RuntimeError('Mesh build failed: '+role)
            clone=unreal.AcHoltburgPreviewLibrary.create_grass_preview(world,mesh,[source.get_world_transform()])
            if not clone:raise RuntimeError('Preview placement failed: '+role)
            state['meshes'].append(mesh);state['clones'].append(clone)
            clone.get_owner().tags=['LockpickForgeAudition']
            assert clone.get_collision_enabled()==unreal.CollisionEnabled.NO_COLLISION
        rendition=rendition_subsystem()
        def tick(_delta):
            if not valid(source) or unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world()!=world:
                restore();return
            if time.monotonic()-state['last']<.2:return
            state['last']=time.monotonic();enabled=remastered(rendition)
            source.set_visibility(False if enabled else state['visible'])
            source.set_hidden_in_game(True if enabled else state['hidden'],False)
            for clone in state['clones']:
                clone.set_visibility(enabled and state['visible'] and not source.get_owner().hidden)
                clone.update_instance_transform(0,source.get_world_transform(),True,True,True)
        state['tick']=unreal.register_slate_post_tick_callback(tick);tick(0)
        assert source.get_collision_enabled()==state['collision']
    except Exception:
        restore();raise
    print('LOCKPICK_FORGE_READY',len(state['clones']),'parts; retained source',source.get_path_name())


if __name__=='__main__':
    if sys.argv[1:]==['restore']:restore()
    else:preview(*sys.argv[1:])
