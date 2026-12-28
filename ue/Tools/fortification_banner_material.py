"""Cloth-only finish reusing the pavilion's linen, wind code and MPC bindings."""
import unreal
from canvas_pavilion_material import add_cloth_motion
from material_graph_edit import surface_node


def build(source,facing=None):
    """facing: the way the whole cloth faces on its mesh, which the wind reads in place of its normals."""
    material=unreal.new_object(unreal.Material)
    material.set_editor_property('two_sided',True)
    material.set_editor_property('tangent_space_normal',False)
    material.set_editor_property('used_with_instanced_static_meshes',True)
    material.set_editor_property('max_world_position_offset_displacement',40)
    mel=unreal.MaterialEditingLibrary
    def node(kind):return mel.create_material_expression(material,kind)
    color=node(unreal.MaterialExpressionVertexColor)
    tint=node(unreal.MaterialExpressionAppendVector)
    mel.connect_material_expressions(color,'',tint,'A');mel.connect_material_expressions(color,'A',tint,'B')
    surface={name:node(kind) for name,kind in (
        ('UV',unreal.MaterialExpressionTextureCoordinate),('P',unreal.MaterialExpressionWorldPosition),
        ('NormalWS',unreal.MaterialExpressionVertexNormalWS),('Camera',unreal.MaterialExpressionCameraVectorWS))}
    linen=unreal.load_asset('/Game/Mattekar/Rendition/Holtburg/Town/CanvasPavilion/T_LinenBase')
    if not linen:raise RuntimeError('Missing promoted pavilion linen')
    surface['LinenBase']=node(unreal.MaterialExpressionTextureObject)
    surface['LinenBase'].set_editor_property('texture',linen)
    code=(source/'banner-surface.hlsl').read_text(encoding='ascii')
    channels=surface_node(material,code,surface,(('Colour',3),('Normal',3)))
    for output,prop in (('Colour',unreal.MaterialProperty.MP_BASE_COLOR),('Normal',unreal.MaterialProperty.MP_NORMAL)):
        mel.connect_material_property(channels[output],'',prop)
    for value,prop in ((.92,unreal.MaterialProperty.MP_ROUGHNESS),(.24,unreal.MaterialProperty.MP_SPECULAR)):
        scalar=node(unreal.MaterialExpressionConstant);scalar.set_editor_property('r',value)
        mel.connect_material_property(scalar,'',prop)
    # Keep the accepted gust field, attachment-mask decoding and reduced-motion gate.
    motion=dict(surface)
    if facing:
        # A pleat's flat strips have a normal each, so the wind moved them apart and the cloth split (#10076).
        axis=node(unreal.MaterialExpressionConstant3Vector)
        axis.set_editor_property('constant',unreal.LinearColor(*facing))
        turned=node(unreal.MaterialExpressionTransform)
        turned.set_editor_property('transform_source_type',unreal.MaterialVectorCoordTransformSource.TRANSFORMSOURCE_INSTANCE)
        turned.set_editor_property('transform_type',unreal.MaterialVectorCoordTransform.TRANSFORM_WORLD)
        if not mel.connect_material_expressions(axis,'',turned,''):raise RuntimeError('Cannot turn the banner facing')
        motion['NormalWS']=turned
    add_cloth_motion(material,tint,motion,source/'pavilion-wind.hlsl')
    mel.recompile_material(material)
    errors=unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(material)
    if errors:raise RuntimeError('; '.join(errors))
    return material
