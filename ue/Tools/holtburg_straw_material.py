"""Opaque, rough barn bedding with a tangled surface and tinted loose stalks."""
import unreal
from material_graph_edit import surface_node


def build(source, textures, exterior_weather=None):
    mat = unreal.new_object(unreal.Material)
    mat.set_editor_property('two_sided', True)
    mat.set_editor_property('tangent_space_normal', False)
    mat.set_editor_property('used_with_instanced_static_meshes', True)
    mel = unreal.MaterialEditingLibrary
    def node(cls):return mel.create_material_expression(mat, cls)
    bindings = {
        'UV': (node(unreal.MaterialExpressionTextureCoordinate), ''),
        'P': (node(unreal.MaterialExpressionWorldPosition), ''),
        'Camera': (node(unreal.MaterialExpressionCameraVectorWS), ''),
    }
    for channel in ('Base', 'Normal'):
        obj = node(unreal.MaterialExpressionTextureObject)
        obj.set_editor_property('texture', textures[channel.lower()])
        bindings['Straw'+channel] = (obj, '')
    code = (source/'straw.hlsl').read_text(encoding='ascii')
    channels = surface_node(mat, code, bindings, (('Colour', 3), ('Normal', 3)))
    for output, prop in (('Colour', unreal.MaterialProperty.MP_BASE_COLOR),
                         ('Normal', unreal.MaterialProperty.MP_NORMAL)):
        if not mel.connect_material_property(channels[output], '', prop):raise RuntimeError(output)
    for value, prop in ((.96, unreal.MaterialProperty.MP_ROUGHNESS),
                        (.18, unreal.MaterialProperty.MP_SPECULAR)):
        scalar = node(unreal.MaterialExpressionConstant)
        scalar.set_editor_property('r', value)
        mel.connect_material_property(scalar, '', prop)
    if exterior_weather is not None:
        from authored_roof_weather import compose_exterior
        compose_exterior(mat, exterior_weather)
    mel.recompile_material(mat)
    errors = unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(mat)
    if errors:raise RuntimeError('Straw shader: '+'; '.join(errors))
    return mat
