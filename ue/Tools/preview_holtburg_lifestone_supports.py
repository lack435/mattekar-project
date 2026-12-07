"""Build an explicit authored support candidate into transient PIE components."""
import runpy
import unreal
from material_graph_edit import clear_expressions


def support_material(code,asset_path=None):
    mat=((unreal.load_asset(asset_path) or unreal.AssetToolsHelpers.get_asset_tools().create_asset(
        asset_path.rsplit('/',1)[1],asset_path.rsplit('/',1)[0],unreal.Material,unreal.MaterialFactoryNew())
        ) if asset_path else unreal.new_object(unreal.Material))
    if asset_path:
        clear_expressions(mat)
    mat.set_editor_property('tangent_space_normal',False)
    mel=unreal.MaterialEditingLibrary
    expr=mel.create_material_expression(mat,unreal.MaterialExpressionCustom)
    expr.set_editor_property('code',code)
    expr.set_editor_property('output_type',unreal.CustomMaterialOutputType.CMOT_FLOAT3)
    bindings={'Position':unreal.MaterialExpressionWorldPosition,
              'Anchor':unreal.MaterialExpressionActorPositionWS,
              'WorldPosition':unreal.MaterialExpressionWorldPosition,
              'Normal':unreal.MaterialExpressionVertexNormalWS,
              'Color':unreal.MaterialExpressionVertexColor,
              'UV':unreal.MaterialExpressionTextureCoordinate}
    inputs=[]
    for name in bindings:
        item=unreal.CustomInput()
        item.set_editor_property('input_name',name)
        inputs.append(item)
    expr.set_editor_property('inputs',inputs)
    outputs=[]
    for name,size in [('Roughness',1),('Metalness',1),('Specular',1),('SurfaceNormal',3)]:
        output=unreal.CustomOutput()
        output.set_editor_property('output_name',name)
        output.set_editor_property('output_type',unreal.CustomMaterialOutputType.CMOT_FLOAT1
                                   if size==1 else unreal.CustomMaterialOutputType.CMOT_FLOAT3)
        outputs.append(output)
    expr.set_editor_property('additional_outputs',outputs)
    for name,kind in bindings.items():
        node=mel.create_material_expression(mat,kind)
        if name=='Normal':
            interp=mel.create_material_expression(mat,unreal.MaterialExpressionVertexInterpolator)
            mel.connect_material_expressions(node,'',interp,'')
            node=interp
        mel.connect_material_expressions(node,'',expr,name)
    for pin,prop in [('',unreal.MaterialProperty.MP_BASE_COLOR),
                     ('Metalness',unreal.MaterialProperty.MP_METALLIC),
                     ('Specular',unreal.MaterialProperty.MP_SPECULAR),
                     ('Roughness',unreal.MaterialProperty.MP_ROUGHNESS),
                     ('SurfaceNormal',unreal.MaterialProperty.MP_NORMAL)]:
        mel.connect_material_property(expr,pin,prop)
    mel.recompile_material(mat)
    return mat


def hidden_material(asset_path=None):
    mat=((unreal.load_asset(asset_path) or unreal.AssetToolsHelpers.get_asset_tools().create_asset(
        asset_path.rsplit('/',1)[1],asset_path.rsplit('/',1)[0],unreal.Material,unreal.MaterialFactoryNew())
        ) if asset_path else unreal.new_object(unreal.Material))
    if asset_path:
        clear_expressions(mat)
    mat.set_editor_property('used_with_skeletal_mesh',True)
    mat.set_editor_property('blend_mode',unreal.BlendMode.BLEND_MASKED)
    mel=unreal.MaterialEditingLibrary
    zero=mel.create_material_expression(mat,unreal.MaterialExpressionConstant)
    zero.set_editor_property('r',0)
    mel.connect_material_property(zero,'',unreal.MaterialProperty.MP_OPACITY_MASK)
    mel.recompile_material(mat)
    return mat


def preview_supports(actor,directory,state):
    from editor_toolset.toolsets.actor import ActorTools
    vertices,triangles,colors,uvs=runpy.run_path(str(directory/'supports.py'))['build']()
    material=support_material((directory/'supports.hlsl').read_text(encoding='ascii'))
    mesh=unreal.AcHoltburgPreviewLibrary.create_grass_mesh(
        [unreal.Vector(*v) for v in vertices],triangles,
        [unreal.LinearColor(*c) for c in colors],[unreal.Vector2D(*uv) for uv in uvs],material, vertex_color_encoding=unreal.AcPreviewVertexColorEncoding.LEGACY_SRGB)
    if not mesh:
        raise RuntimeError('Authored Life Stone support mesh failed to build')
    component=ActorTools.add_component(actor,unreal.StaticMeshComponent.static_class(),
                                      'LifeStoneSupportsPreview')
    state['supports']=component
    component.set_mobility(unreal.ComponentMobility.MOVABLE)
    component.set_collision_enabled(unreal.CollisionEnabled.NO_COLLISION)
    component.set_editor_property('generate_overlap_events',False)
    component.set_static_mesh(mesh)
    mask=hidden_material()
    state['materials'].extend([material,mask])
    actor.get_component_by_class(unreal.SkeletalMeshComponent).set_material(0,mask)
    print('LIFESTONE_SUPPORTS',len(vertices),'vertices',len(triangles)//3,'triangles')
