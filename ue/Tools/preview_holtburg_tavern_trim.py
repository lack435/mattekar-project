"""Reversible tavern moulding study; authored source stays in art-lab."""
from pathlib import Path
import math
import inspect
import runpy
import sys
import unreal


def valid(obj):
    try: return unreal.SystemLibrary.is_valid(obj)
    except (TypeError,ReferenceError): return False


def restore():
    state=getattr(unreal,'_holtburg_tavern_trim',None)
    if state:
        if state['tick'] is not None:
            unreal.unregister_slate_post_tick_callback(state['tick'])
        for actor in state['actors']:
            if valid(actor): actor.destroy_actor()
    unreal._holtburg_tavern_trim=None


def preview(path):
    restore()
    w=unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world()
    if not w: raise RuntimeError('Start PIE first')
    origin=unreal.GameplayStatics.get_world_origin_location(w)
    owner=None
    for actor in unreal.GameplayStatics.get_all_actors_of_class(w,unreal.Actor):
        for component in actor.get_components_by_class(unreal.StaticMeshComponent):
            center,extent,_=unreal.SystemLibrary.get_component_bounds(component)
            if abs(center.x+origin.x-3255345)<3 and abs(center.y+origin.y+3460387.5)<3 and abs(center.z-9555)<3:
                owner=component
    if owner is None: raise RuntimeError('Tavern panel owner is not loaded')
    mat=unreal.new_object(unreal.Material)
    mat.set_editor_property('two_sided',True)
    mat.set_editor_property('used_with_instanced_static_meshes',True)
    mel=unreal.MaterialEditingLibrary
    uv=mel.create_material_expression(mat,unreal.MaterialExpressionTextureCoordinate)
    node=mel.create_material_expression(mat,unreal.MaterialExpressionCustom)
    node.set_editor_property('output_type',unreal.CustomMaterialOutputType.CMOT_FLOAT3)
    inp=unreal.CustomInput(); inp.set_editor_property('input_name','UV')
    node.set_editor_property('inputs',[inp])
    shader=Path(path).with_name('tavern_trim.hlsl')
    patch=getattr(unreal,'_holtburg_tavern_patch',None)
    if not shader.exists() and not patch: raise RuntimeError('Apply tavern PBR patch before this joinery')
    node.set_editor_property('code',shader.read_text(encoding='ascii') if shader.exists() else 'return float3(.06,.03,.012);')
    mel.connect_material_expressions(uv,'',node,'UV')
    mel.connect_material_property(node,'',unreal.MaterialProperty.MP_BASE_COLOR)
    rough=mel.create_material_expression(mat,unreal.MaterialExpressionConstant)
    rough.set_editor_property('r',.82)
    mel.connect_material_property(rough,'',unreal.MaterialProperty.MP_ROUGHNESS)
    mel.recompile_material(mat)
    patch=getattr(unreal,'_holtburg_tavern_patch',None)
    if patch and 7 in patch['materials']:
        mat=patch['materials'][7]
    build=runpy.run_path(path)['build']
    # Placement dimensions measured from the room, not copied source triangles.
    points=[(1500,-3390),(1500,-3590),(1875,-3965),(2435,-3965),(2790,-3590),(2790,-3390)]
    state=dict(actors=[],meshes=[],material=mat,tick=None,restore=restore)
    unreal._holtburg_tavern_trim=state
    try:
        angles=[math.atan2(b[1]-a[1],b[0]-a[0]) for a,b in zip(points,points[1:])]
        for run,(a,b) in enumerate(zip(points,points[1:])):
            dx,dy=b[0]-a[0],b[1]-a[1]
            length=math.hypot(dx,dy); tx,ty=dx/length,dy/length
            if 'start_miter' in inspect.signature(build).parameters:
                start=math.tan((angles[run]-angles[run-1])/2) if run else 0
                end=math.tan((angles[run+1]-angles[run])/2) if run+1<len(angles) else 0
                data=build(length,start_miter=start,end_miter=end)
            else: data=build(length)
            verts=[unreal.Vector(a[0]+x*tx-y*ty,a[1]+x*ty+y*tx,z+9400) for x,y,z in data['vertices']]
            mesh=unreal.AcHoltburgPreviewLibrary.create_grass_mesh(verts,data['triangles'],
                [unreal.LinearColor(*c) for c in data['colors']],[unreal.Vector2D(*uv) for uv in data['uvs']],mat, vertex_color_encoding=unreal.AcPreviewVertexColorEncoding.LEGACY_SRGB)
            if not mesh: raise RuntimeError('Trim mesh failed')
            transform=unreal.Transform(location=unreal.Vector(3253200-origin.x,-3456710-origin.y,-origin.z))
            component=unreal.AcHoltburgPreviewLibrary.create_grass_preview(w,mesh,[transform])
            if not component: raise RuntimeError('Trim instance failed')
            component.get_owner().tags=['HoltburgTavernTrimAudition']
            state['meshes'].append(mesh); state['actors'].append(component.get_owner())
            if component.get_collision_enabled()!=unreal.CollisionEnabled.NO_COLLISION:
                raise RuntimeError('Trim must not add collision')
        def tick(_delta):
            if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world()!=w:
                restore(); return
            enabled=valid(owner) and owner.is_visible()
            audition=getattr(unreal,'_holtburg_interiors',None)
            enabled=enabled and audition is not None
            if enabled:
                active=list(audition['materials'])+list(audition.get('patch_overrides',{}).values())
                enabled=any(owner.get_material(i) in active for i in range(owner.get_num_materials()))
            for actor in state['actors']:
                if valid(actor): actor.set_actor_hidden_in_game(not enabled)
        state['tick']=unreal.register_slate_post_tick_callback(tick)
        print('HOLT_TAVERN_TRIM',len(state['actors']),'wall runs, NoCollision')
    except Exception:
        restore(); raise


if __name__=='__main__':
    if sys.argv[1]=='restore': restore()
    else: preview(sys.argv[1])
