"""Life Stone material and local-light audition in PIE, using explicit HLSL.

Run with a shader path, or `restore`. Nothing is saved or made a runtime input.
Source animation, mesh, selection and collision remain on the original component.
"""
from pathlib import Path
import sys
import runpy
import unreal
sys.path.insert(0, str(Path(__file__).resolve().parent))
from material_graph_edit import clear_expressions


def valid_object(obj):
    try:
        return unreal.SystemLibrary.is_valid(obj)
    except (TypeError,ReferenceError):
        # A teleport can destroy the UObject behind its Python wrapper.
        return False


def restore():
    state=getattr(unreal,'_holtburg_lifestone',None)
    if not state:
        return
    for component,index,material in state['bindings']:
        if valid_object(component):
            component.set_material(index,material)
    light=state.get('light')
    if light and valid_object(light):
        light.destroy_component(light.get_owner())
    supports=state.get('supports')
    if supports and valid_object(supports):
        supports.destroy_component(supports.get_owner())
    unreal._holtburg_lifestone=None
    print('LIFESTONE_STUDY restored')


def material(code, crystal, source, asset_path=None):
    # Transient materials keep this audition out of saved content and catalogs.
    mat=((unreal.load_asset(asset_path) or unreal.AssetToolsHelpers.get_asset_tools().create_asset(
        asset_path.rsplit('/',1)[1],asset_path.rsplit('/',1)[0],unreal.Material,unreal.MaterialFactoryNew())
        ) if asset_path else unreal.new_object(unreal.Material))
    if asset_path:
        clear_expressions(mat)
    mat.set_editor_property('used_with_skeletal_mesh',True)
    mat.set_editor_property('tangent_space_normal',False)
    if crystal:
        mat.set_editor_property('blend_mode',unreal.BlendMode.BLEND_TRANSLUCENT)
        mat.set_editor_property('translucency_lighting_mode',
            unreal.TranslucencyLightingMode.TLM_SURFACE_PER_PIXEL_LIGHTING)
    mel=unreal.MaterialEditingLibrary
    expr=mel.create_material_expression(mat,unreal.MaterialExpressionCustom)
    expr.set_editor_property('code',code)
    expr.set_editor_property('output_type',unreal.CustomMaterialOutputType.CMOT_FLOAT3)
    bindings={
        'Position':(unreal.MaterialExpressionPreSkinnedPosition,''),
        'Normal':(unreal.MaterialExpressionVertexNormalWS,''),
        'WorldPosition':(unreal.MaterialExpressionWorldPosition,''),
        'Anchor':(unreal.MaterialExpressionActorPositionWS,''),
        'View':(unreal.MaterialExpressionCameraVectorWS,''),
        'Time':(unreal.MaterialExpressionTime,''),
        'Role':(unreal.MaterialExpressionConstant,'')}
    inputs=[]
    for name in (*bindings,'Original'):
        item=unreal.CustomInput()
        item.set_editor_property('input_name',name)
        inputs.append(item)
    expr.set_editor_property('inputs',inputs)
    outputs=[]
    for name,size in (('Emission',3),('Roughness',1),('Metalness',1),('Opacity',1),('SurfaceNormal',3)):
        output=unreal.CustomOutput()
        output.set_editor_property('output_name',name)
        output.set_editor_property('output_type',unreal.CustomMaterialOutputType.CMOT_FLOAT3
                                   if size==3 else unreal.CustomMaterialOutputType.CMOT_FLOAT1)
        outputs.append(output)
    expr.set_editor_property('additional_outputs',outputs)
    for name,(kind,pin) in bindings.items():
        node=mel.create_material_expression(mat,kind)
        if name in ('Position','Normal'):
            interpolator=mel.create_material_expression(mat,unreal.MaterialExpressionVertexInterpolator)
            mel.connect_material_expressions(node,'',interpolator,'')
            node=interpolator
        if name=='Role':
            node.set_editor_property('r',1.0 if crystal else 0.0)
        mel.connect_material_expressions(node,pin,expr,name)
    if source:
        original=mel.create_material_expression(mat,unreal.MaterialExpressionTextureSampleParameter2D)
        original.set_editor_property('parameter_name','BaseColor')
        original.set_editor_property('texture',source.get_texture_parameter_value('BaseColor'))
        mel.connect_material_expressions(original,'RGB',expr,'Original')
    else:
        original=mel.create_material_expression(mat,unreal.MaterialExpressionConstant3Vector)
        mel.connect_material_expressions(original,'',expr,'Original')
    specular=mel.create_material_expression(mat,unreal.MaterialExpressionConstant)
    specular.set_editor_property('r',.025 if crystal else .45)
    mel.connect_material_property(specular,'',unreal.MaterialProperty.MP_SPECULAR)
    for output,prop in (('',unreal.MaterialProperty.MP_BASE_COLOR),
            ('Emission',unreal.MaterialProperty.MP_EMISSIVE_COLOR),
            ('Roughness',unreal.MaterialProperty.MP_ROUGHNESS),
            ('Metalness',unreal.MaterialProperty.MP_METALLIC),
            ('SurfaceNormal',unreal.MaterialProperty.MP_NORMAL),
            ('Opacity',unreal.MaterialProperty.MP_OPACITY)):
        mel.connect_material_property(expr,output,prop)
    mel.recompile_material(mat)
    return mat


def glow_light(actor):
    from editor_toolset.toolsets.actor import ActorTools
    light=ActorTools.add_component(actor,unreal.PointLightComponent.static_class(),
                                   'LifeStoneGlowPreview')
    light.set_mobility(unreal.ComponentMobility.MOVABLE)
    light.set_relative_location(unreal.Vector(0,0,150),False,False)
    light.set_light_color(unreal.LinearColor(.025,.22,1,1))
    light.set_intensity_units(unreal.LightUnits.LUMENS)
    light.set_intensity(6000)
    light.set_attenuation_radius(550)
    light.set_source_radius(55)
    light.set_cast_shadows(False)
    light.set_editor_property('affect_translucent_lighting',False)
    return light


def preview(path):
    world=unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world()
    if not world:
        raise RuntimeError('Start PIE in Holtburg before the Life Stone audition')
    origin=unreal.GameplayStatics.get_world_origin_location(world)
    target=unreal.Vector(3244800+8133.04-origin.x,-3456000-1179.74-origin.y,9400-origin.z)
    actors=[a for a in unreal.GameplayStatics.get_all_actors_of_class(world,unreal.SkeletalMeshActor)
            if (a.get_actor_location()-target).length()<30]
    if len(actors)!=1:
        raise RuntimeError('Expected the one source Life Stone at the Holtburg anchor')
    component=actors[0].get_component_by_class(unreal.SkeletalMeshComponent)
    if component.get_num_materials()!=2:
        raise RuntimeError('Life Stone material layout changed; inspect before applying')
    code=Path(path).read_text(encoding='ascii')
    restore()
    materials=[material(code,False,component.get_material(0)),
               material(code,True,component.get_material(1))]
    state={'bindings':[],'materials':materials}
    unreal._holtburg_lifestone=state
    for index,replacement in enumerate(materials):
        state['bindings'].append((component,index,component.get_material(index)))
        component.set_material(index,replacement)
    state['light']=glow_light(actors[0])
    directory=Path(path).parent
    if (directory/'supports.py').exists():
        helper=Path(__file__).with_name('preview_holtburg_lifestone_supports.py')
        runpy.run_path(str(helper))['preview_supports'](actors[0],directory,state)
    print('LIFESTONE_STUDY',actors[0].get_name(),
          'two transient materials and local blue light; source animation and collision retained')


if __name__=='__main__':
    if len(sys.argv)>1 and sys.argv[1]=='restore':
        restore()
    elif len(sys.argv)>1:
        preview(sys.argv[1])
    else:
        raise RuntimeError('Pass the explicit shader study path, or restore')
