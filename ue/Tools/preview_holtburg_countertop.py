"""Reversible stone countertop audition, preserving the retail bar collision."""
from pathlib import Path
import runpy
import sys
import unreal

sys.path.insert(0,str(Path(__file__).resolve().parent))
from preview_holtburg_tavern_patch import material,valid


def restore():
    s=getattr(unreal,'_tavern_countertop',None)
    if not s:return
    if s['tick'] is not None:unreal.unregister_slate_post_tick_callback(s['tick'])
    for a in s['actors']:
        if valid(a):a.destroy_actor()
    unreal._tavern_countertop=None


def preview(source):
    restore();source=Path(source)
    patch=unreal._holtburg_tavern_patch
    w=unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world()
    o=unreal.GameplayStatics.get_world_origin_location(w)
    owners={}
    for a in unreal.GameplayStatics.get_all_actors_of_class(w,unreal.Actor):
        for c in a.get_components_by_class(unreal.StaticMeshComponent):
            if not c.static_mesh:continue
            p,_,_=unreal.SystemLibrary.get_component_bounds(c)
            for x in (3255325,3255775):
                if abs(p.x+o.x-x)<3 and abs(p.y+o.y+3459600)<3 and abs(p.z+o.z-9590)<3:owners[x]=c
    if len(owners)!=2:raise RuntimeError('Both counter owners must be loaded')
    mat=material(patch['textures'],source/'countertop.hlsl',0)
    # Dry stone: reduce dielectric reflection as well as broadening highlights.
    spec=unreal.MaterialEditingLibrary.create_material_expression(mat,unreal.MaterialExpressionConstant)
    spec.set_editor_property('r',.08)
    unreal.MaterialEditingLibrary.connect_material_property(spec,'',unreal.MaterialProperty.MP_SPECULAR)
    unreal.MaterialEditingLibrary.recompile_material(mat)
    d=runpy.run_path(str(source/'countertop.py'))['build']()
    mesh=unreal.AcHoltburgPreviewLibrary.create_grass_mesh([unreal.Vector(*v) for v in d['vertices']],d['triangles'],[unreal.LinearColor(*v) for v in d['colors']],[unreal.Vector2D(*v) for v in d['uvs']],mat, vertex_color_encoding=unreal.AcPreviewVertexColorEncoding.LEGACY_SRGB)
    if not mesh:raise RuntimeError('Counter mesh failed')
    s=dict(patch=patch,actors=[],owners=[],mesh=mesh,material=mat,tick=None,restore=restore)
    unreal._tavern_countertop=s
    try:
        for x in (3255325,3255775):
            # 4 cm overhang, top 2 mm above the existing serving surface.
            t=unreal.Transform(location=unreal.Vector(x+29-o.x,-3460000-o.y,9494.2-o.z),rotation=unreal.Rotator(yaw=90))
            c=unreal.AcHoltburgPreviewLibrary.create_grass_preview(w,mesh,[t])
            if not c:raise RuntimeError('Counter placement failed')
            a=c.get_owner();a.tags=['TavernCountertopAudition'];s['actors'].append(a);s['owners'].append(owners[x])
            if c.get_collision_enabled()!=unreal.CollisionEnabled.NO_COLLISION:raise RuntimeError('Counter collision')
        def tick(_):
            if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world()!=w or getattr(unreal,'_holtburg_tavern_patch',None) is not patch:
                restore();return
            for a,c in zip(s['actors'],s['owners']):a.set_actor_hidden_in_game(not valid(c) or not c.is_visible())
        s['tick']=unreal.register_slate_post_tick_callback(tick)
        print('TAVERN_COUNTERTOP two stone caps; NoCollision')
    except Exception:
        restore();raise


if __name__=='__main__':
    if sys.argv[1]=='restore':restore()
    else:preview(sys.argv[1])
