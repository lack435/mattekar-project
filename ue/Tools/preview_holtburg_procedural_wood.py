"""Four-board numeric-only material pilot beside the existing tavern floor."""
from pathlib import Path
import runpy
import sys
import unreal


def restore():
    s=getattr(unreal,'_procedural_wood_pilot',None)
    if not s: return
    if s['tick'] is not None: unreal.unregister_slate_post_tick_callback(s['tick'])
    for a in s['actors']:
        if unreal.SystemLibrary.is_valid(a): a.destroy_actor()
    unreal._procedural_wood_pilot=None


def preview(exports,source):
    restore()
    patch=unreal._holtburg_tavern_patch
    w=unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world()
    o=unreal.GameplayStatics.get_world_origin_location(w)
    textures={}
    stamp=str(Path(exports,'wood_base.png').stat().st_mtime_ns)
    destination='/Game/_LocalArtAuditions/ProceduralWood/V'+stamp
    for channel in ('base','normal','orm'):
        task=unreal.AssetImportTask()
        for key,value in dict(filename=str(Path(exports)/f'wood_{channel}.png'),destination_path=destination,destination_name=f'wood_{channel}',automated=True,replace_existing=True,save=False).items(): task.set_editor_property(key,value)
        task.set_editor_property('factory',unreal.TextureFactory())
        unreal.AssetToolsHelpers.get_asset_tools().import_asset_tasks([task])
        tex=unreal.load_asset(destination+'/wood_'+channel)
        tex.set_editor_property('srgb',channel=='base')
        tex.set_editor_property('compression_settings',unreal.TextureCompressionSettings.TC_DEFAULT if channel=='base' else unreal.TextureCompressionSettings.TC_VECTOR_DISPLACEMENTMAP)
        tex.set_editor_property('never_stream',True)
        textures[channel]=tex
    helper=runpy.run_path(str(Path(__file__).with_name('preview_holtburg_tavern_patch.py')))
    # All sampler bindings use the numeric atlas; kind 0 reads only Floor maps.
    shader=str(Path(source).with_name('surface.hlsl'))
    mat=helper['material']({name:textures for name in ('floor','wall','stone')},shader,0)
    s=dict(actors=[],meshes=[],material=mat,textures=textures,tick=None,restore=restore)
    unreal._procedural_wood_pilot=s
    for i in range(4):
        m=runpy.run_path(source)['build'](i)
        mesh=unreal.AcHoltburgPreviewLibrary.create_grass_mesh([unreal.Vector(*v) for v in m['vertices']],m['triangles'],[unreal.LinearColor(*c) for c in m['colors']],[unreal.Vector2D(*uv) for uv in m['uvs']],mat, vertex_color_encoding=unreal.AcPreviewVertexColorEncoding.LEGACY_SRGB)
        if not mesh: raise RuntimeError('Pilot board mesh failed')
        t=unreal.Transform(location=unreal.Vector(3254750-o.x,-3459940-i*24-o.y,9401.2-o.z),rotation=unreal.Rotator(yaw=-90))
        c=unreal.AcHoltburgPreviewLibrary.create_grass_preview(w,mesh,[t])
        a=c.get_owner(); a.tags=['ProceduralWoodPilot']
        s['actors'].append(a); s['meshes'].append(mesh)
        assert c.get_collision_enabled()==unreal.CollisionEnabled.NO_COLLISION
    def tick(_):
        if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world()!=w or getattr(unreal,'_holtburg_tavern_patch',None) is not patch: restore()
    s['tick']=unreal.register_slate_post_tick_callback(tick)
    print('PROCEDURAL_WOOD_PILOT_LIVE four boards, numeric-only maps, NoCollision')


if __name__=='__main__':
    if sys.argv[1]=='restore': restore()
    else: preview(*sys.argv[1:])
