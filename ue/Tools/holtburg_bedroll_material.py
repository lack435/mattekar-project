"""Opaque cloth-only bedroll material; no texture samplers or metal branches."""
import unreal
from material_graph_edit import surface_node


def build(source,exterior_weather=None):
    mat=unreal.new_object(unreal.Material)
    mat.set_editor_property('two_sided',True)
    mat.set_editor_property('tangent_space_normal',False)
    mat.set_editor_property('used_with_instanced_static_meshes',True)
    mel=unreal.MaterialEditingLibrary
    bindings={name:mel.create_material_expression(mat,kind) for name,kind in (
        ('UV',unreal.MaterialExpressionTextureCoordinate),
        ('P',unreal.MaterialExpressionWorldPosition),
        ('Camera',unreal.MaterialExpressionCameraVectorWS))}
    code=(source/'bedroll.hlsl').read_text(encoding='ascii')
    surface=surface_node(mat,code,bindings,(('Colour',3),('Normal',3)))
    for output,prop in (('Colour',unreal.MaterialProperty.MP_BASE_COLOR),
                        ('Normal',unreal.MaterialProperty.MP_NORMAL)):
        if not mel.connect_material_property(surface[output],'',prop):
            raise RuntimeError('Bedroll output '+output)
    for value,prop in ((.96,unreal.MaterialProperty.MP_ROUGHNESS),
                       (.22,unreal.MaterialProperty.MP_SPECULAR)):
        scalar=mel.create_material_expression(mat,unreal.MaterialExpressionConstant)
        scalar.set_editor_property('r',value)
        mel.connect_material_property(scalar,'',prop)
    if exterior_weather is not None:
        from authored_roof_weather import compose_exterior
        compose_exterior(mat,exterior_weather)
    mel.recompile_material(mat)
    errors=unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(mat)
    if errors:raise RuntimeError('Bedroll shader: '+'; '.join(errors))
    return mat
