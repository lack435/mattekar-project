"""Rebuild the accepted low table finish from its product payload and shared maps."""
import json
import unreal
from material_graph_edit import batch, quiet, surface_node
from material_weather_intent import exterior
import authored_roof_weather as weather


def build(source):
    material=unreal.new_object(unreal.Material)
    edit,prop=unreal.MaterialEditingLibrary,unreal.MaterialProperty
    with batch(material) as compiled:
        quiet(material,'used_with_instanced_static_meshes',True)
        quiet(material,'dithered_lod_transition',True)
        quiet(material,'tangent_space_normal',True)
        bindings=dict(UV=edit.create_material_expression(material,unreal.MaterialExpressionTextureCoordinate),
                      Vertex=edit.create_material_expression(material,unreal.MaterialExpressionVertexColor))
        for pin,path in json.loads((source/'reuse.json').read_bytes()).items():
            texture=unreal.load_asset(path)
            if not texture:
                raise RuntimeError('Missing shared golden wood texture: '+path)
            node=edit.create_material_expression(material,unreal.MaterialExpressionTextureObject)
            node.set_editor_property('texture',texture)
            bindings[pin]=node
        outputs=surface_node(material,(source/'wood.hlsl').read_text(encoding='ascii'),bindings,
            [('Base',3),('Roughness',1),('Normal',3),('Occlusion',1)])
        for name,channel in [('Base',prop.MP_BASE_COLOR),('Roughness',prop.MP_ROUGHNESS),
                             ('Normal',prop.MP_NORMAL),('Occlusion',prop.MP_AMBIENT_OCCLUSION)]:
            edit.connect_material_property(outputs[name],'',channel)
        spec=edit.create_material_expression(material,unreal.MaterialExpressionConstant)
        quiet(spec,'r',.24)
        edit.connect_material_property(spec,'',prop.MP_SPECULAR)
    if compiled.errors:
        raise RuntimeError(str(compiled.errors))
    # A placed table can stand outdoors: the gated stage keeps it dry under a roof (#4596).
    exterior(material,weather.OAK)
    errors=unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(material)
    if errors:
        raise RuntimeError(str(errors))
    return material
