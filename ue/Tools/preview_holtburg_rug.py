"""Local rug audition: source directory, image, seating/hearth slot, optional wear.

Use 'restore' to remove both rugs, or 'restore hearth' to remove only that slot.
"""
from pathlib import Path
import runpy
import sys
import unreal

sys.path.insert(0,str(Path(__file__).resolve().parent))
from wall_decor_material import material

PLACEMENTS={
    'seating':dict(room=(3254950.,-3459600.,9850.),position=(3254945.,-3459690.,9401.2),
                   yaw=95.,scale=(1.,1.,1.),state='_holtburg_rug_trial'),
    'hearth':dict(room=(3256200.,-3459600.,9850.),position=(3256250.,-3459540.,9401.2),
                  yaw=0.,scale=(1.25,1.125,1.),state='_holtburg_hearth_rug_trial'),
}


def valid(obj):
    try:return unreal.SystemLibrary.is_valid(obj)
    except (TypeError,ReferenceError):return False


def restore(placement='seating'):
    state_name=PLACEMENTS[placement]['state']
    state=getattr(unreal,state_name,None)
    if not state:return
    if state['tick'] is not None:unreal.unregister_slate_post_tick_callback(state['tick'])
    if valid(state['actor']):state['actor'].destroy_actor()
    setattr(unreal,state_name,None)
    print('RUG_PREVIEW_RESTORED',placement)


def rug_material(tex, wear_tex, placement):
    mat=material(tex)
    mel=unreal.MaterialEditingLibrary
    if wear_tex:
        base=mel.get_material_property_input_node(mat,unreal.MaterialProperty.MP_BASE_COLOR)
        base_pin=mel.get_material_property_input_node_output_name(mat,unreal.MaterialProperty.MP_BASE_COLOR)
        ambient=mel.get_material_property_input_node(mat,unreal.MaterialProperty.MP_EMISSIVE_COLOR)
        deposit=mel.create_material_expression(mat,unreal.MaterialExpressionTextureSample)
        deposit.set_editor_property('texture',wear_tex)
        strength=mel.create_material_expression(mat,unreal.MaterialExpressionScalarParameter)
        strength.set_editor_property('parameter_name','DoorDustStrength')
        strength.set_editor_property('default_value',.72)
        alpha=mel.create_material_expression(mat,unreal.MaterialExpressionMultiply)
        if placement=='hearth':
            # The east doorway reaches the long edge of this larger rug.
            # Rotate the original 4 x 5.6 m wear map a quarter turn, retaining
            # adult boot size; entry is at absolute XY (3256480, -3459640).
            coordinates=mel.create_material_expression(mat,unreal.MaterialExpressionTextureCoordinate)
            mapped=mel.create_material_expression(mat,unreal.MaterialExpressionCustom)
            uv_input=unreal.CustomInput();uv_input.set_editor_property('input_name','UV')
            mapped.set_editor_property('inputs',[uv_input])
            mapped.set_editor_property('output_type',unreal.CustomMaterialOutputType.CMOT_FLOAT2)
            mapped.set_editor_property('code','float2 p=(UV-.5)*float2(500,630)-float2(230,-100); return float2(.91-p.y/400,.94+p.x/560);')
            mel.connect_material_expressions(coordinates,'',mapped,'UV')
            mel.connect_material_expressions(mapped,'',deposit,'UVs')
            coverage=mel.create_material_expression(mat,unreal.MaterialExpressionCustom)
            alpha_input=unreal.CustomInput();alpha_input.set_editor_property('input_name','Coverage')
            coverage.set_editor_property('inputs',[uv_input,alpha_input])
            coverage.set_editor_property('output_type',unreal.CustomMaterialOutputType.CMOT_FLOAT1)
            coverage.set_editor_property('code','float2 edge=smoothstep(0,.012,UV)*(1-smoothstep(.988,1,UV)); return Coverage*edge.x*edge.y;')
            mel.connect_material_expressions(mapped,'',coverage,'UV')
            mel.connect_material_expressions(deposit,'A',coverage,'Coverage')
            mel.connect_material_expressions(coverage,'',alpha,'A')
        else:
            mel.connect_material_expressions(deposit,'A',alpha,'A')
        mel.connect_material_expressions(strength,'',alpha,'B')
        mix=mel.create_material_expression(mat,unreal.MaterialExpressionLinearInterpolate)
        # Use generated coverage only: flat rubbed-in dust must not inherit
        # photographic relief, pebbles or lighting from the overlay's RGB.
        dust=mel.create_material_expression(mat,unreal.MaterialExpressionConstant3Vector)
        dust.set_editor_property('constant',unreal.LinearColor(.18,.14,.10,1))
        mel.connect_material_expressions(base,base_pin,mix,'A')
        mel.connect_material_expressions(dust,'',mix,'B')
        mel.connect_material_expressions(alpha,'',mix,'Alpha')
        mel.connect_material_property(mix,'',unreal.MaterialProperty.MP_BASE_COLOR)
        # Ambient must use the same layered albedo as the room's direct lights.
        mel.connect_material_expressions(mix,'',ambient,'A')
    for value,prop in [(.94,unreal.MaterialProperty.MP_ROUGHNESS),(.12,unreal.MaterialProperty.MP_SPECULAR)]:
        node=mel.create_material_expression(mat,unreal.MaterialExpressionConstant)
        node.set_editor_property('r',value)
        mel.connect_material_property(node,'',prop)
    # Tiny thread relief, filtered away before it can shimmer at oblique angles.
    uv=mel.create_material_expression(mat,unreal.MaterialExpressionTextureCoordinate)
    bump=mel.create_material_expression(mat,unreal.MaterialExpressionCustom)
    inp=unreal.CustomInput();inp.set_editor_property('input_name','UV')
    bump.set_editor_property('inputs',[inp])
    bump.set_editor_property('output_type',unreal.CustomMaterialOutputType.CMOT_FLOAT3)
    bump.set_editor_property('code','float2 p=UV*float2(1600,2240); float2 fade=1-smoothstep(.2,.7,fwidth(p)); return normalize(float3(.055*sin(p*6.283185)*fade,1));')
    mel.connect_material_expressions(uv,'',bump,'UV')
    mel.connect_material_property(bump,'',unreal.MaterialProperty.MP_NORMAL)
    mel.recompile_material(mat)
    return mat


def preview(source, image_name=None, placement='seating', wear_name=None):
    layout=PLACEMENTS[placement]
    source=Path(source).resolve()
    kit=runpy.run_path(str(source/'kit.py'))
    stats=kit['validate']()
    world=unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world()
    if not world:raise RuntimeError('Start PIE in the tavern first')
    origin=unreal.GameplayStatics.get_world_origin_location(world)
    owner=None
    for actor in unreal.GameplayStatics.get_all_actors_of_class(world,unreal.Actor):
        for c in actor.get_components_by_class(unreal.StaticMeshComponent):
            center,_,_=unreal.SystemLibrary.get_component_bounds(c)
            if all(abs(a-b)<3 for a,b in zip((center.x+origin.x,center.y+origin.y,center.z+origin.z),layout['room'])):
                owner=c;break
        if owner:break
    if not owner:raise RuntimeError('Tavern '+placement+' room is not loaded')
    image_name=image_name or kit['IMAGE']
    tex=unreal.RenderingLibrary.import_file_as_texture2d(world,str(source/'artwork'/image_name))
    if not tex:raise RuntimeError('Rug texture could not be loaded')
    wear_tex=unreal.RenderingLibrary.import_file_as_texture2d(world,str(source/'artwork'/wear_name)) if wear_name else None
    mat=rug_material(tex,wear_tex,placement)
    d=kit['build']()
    mesh=unreal.AcHoltburgPreviewLibrary.create_grass_mesh(
        [unreal.Vector(*v) for v in d['vertices']],d['triangles'],
        [unreal.LinearColor(*v) for v in d['colors']],
        [unreal.Vector2D(*v) for v in d['uvs']],mat, vertex_color_encoding=unreal.AcPreviewVertexColorEncoding.LEGACY_SRGB)
    if not mesh:raise RuntimeError('Rug mesh could not be built')
    restore(placement)
    position=layout['position']
    transform=unreal.Transform(location=unreal.Vector(position[0]-origin.x,position[1]-origin.y,position[2]-origin.z),
                               rotation=unreal.Rotator(yaw=layout['yaw']),scale=unreal.Vector(*layout['scale']))
    component=unreal.AcHoltburgPreviewLibrary.create_grass_preview(world,mesh,[transform])
    if not component:raise RuntimeError('Rug placement failed')
    actor=component.get_owner()
    actor.tags=['HoltburgRugAudition',placement]
    state=dict(actor=actor,component=component,owner=owner,world=world,texture=tex,material=mat,mesh=mesh,tick=None,restore=lambda:restore(placement),image=image_name,wear=wear_name,wear_texture=wear_tex)
    setattr(unreal,layout['state'],state)
    try:
        actor.set_actor_label('Tavern rug - '+placement+' - '+image_name)
        actor.attach_to_actor(owner.get_owner(),unreal.Name('None'),unreal.AttachmentRule.KEEP_WORLD,unreal.AttachmentRule.KEEP_WORLD,unreal.AttachmentRule.KEEP_WORLD,False)
        if component.get_collision_enabled()!=unreal.CollisionEnabled.NO_COLLISION:
            raise RuntimeError('Rug must not add collision')
        rendition=next(r for r in unreal.ObjectIterator(unreal.MattekarRenditionSubsystem) if 'GameInstance_' in r.get_path_name())
        def tick(_):
            if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world()!=world or not valid(owner):
                restore(placement);return
            # The room shell carries the streamer's live interior ambient.
            unreal.AcHoltburgPreviewLibrary.copy_custom_primitive_data(owner,component)
            enabled=any(f.family==unreal.MattekarRenditionFamily.WORLD_ART and f.effective==unreal.MattekarRenditionChoiceV1.REMASTERED for f in rendition.get_status_snapshot().families)
            actor.set_actor_hidden_in_game(not(enabled and owner.is_visible() and not owner.get_owner().hidden))
        state['tick']=unreal.register_slate_post_tick_callback(tick)
        tick(0)
        size=(kit['WIDTH']*layout['scale'][0],kit['LENGTH']*layout['scale'][1])
        print('RUG_PREVIEW_APPLIED',placement,image_name,'wear',wear_name,stats,'size_cm',size,'position',position,'yaw',layout['yaw'],'NoCollision')
    except Exception:
        restore(placement);raise


if __name__=='__main__':
    if len(sys.argv) not in (2,3,4,5):raise RuntimeError('Pass source directory, optional image, seating/hearth slot and wear image; or restore [slot]')
    if sys.argv[1]=='restore':
        for slot in ([sys.argv[2]] if len(sys.argv)>2 else PLACEMENTS):restore(slot)
    else:preview(sys.argv[1],sys.argv[2] if len(sys.argv)>2 else None,sys.argv[3] if len(sys.argv)>3 else 'seating',sys.argv[4] if len(sys.argv)>4 else None)
