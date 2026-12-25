"""Saved original bamboo finish, reusing the saved authored Sho timber maps."""
from pathlib import Path
import unreal
from material_graph_edit import batch,quiet,surface_node
import authored_roof_weather as weather
from winter_cap_graph import compose_winter_cap

ROOT=Path(__file__).resolve().parents[1]/'SourceArt/Mattekar/Rendition/WorldArt/Sho/Fletcher/shaders'


def build():
    editing=unreal.MaterialEditingLibrary
    material=unreal.new_object(unreal.Material)
    with batch(material) as compiled:
        quiet(material,'used_with_instanced_static_meshes',True)
        quiet(material,'tangent_space_normal',True)
        bindings=dict(UV=editing.create_material_expression(material,unreal.MaterialExpressionTextureCoordinate),
            Vertex=editing.create_material_expression(material,unreal.MaterialExpressionVertexColor))
        bindings['Role']=(bindings['Vertex'],'A')
        for name,path in [('Plate','T_timber_grain_base'),('Relief','T_timber_grain_normal')]:
            texture=unreal.load_asset('/Game/Mattekar/Rendition/WorldArt/Gharundim/Bazaar/'+path)
            if not texture:raise RuntimeError('Missing shared authored timber texture: '+path)
            node=editing.create_material_expression(material,unreal.MaterialExpressionTextureObject)
            quiet(node,'texture',texture);bindings[name]=node
        outputs=surface_node(material,(ROOT/'bamboo.hlsl').read_text(encoding='ascii'),bindings,
            [('Base',3),('Roughness',1),('Normal',3),('Occlusion',1)])
        for key,channel in [('Base',unreal.MaterialProperty.MP_BASE_COLOR),('Roughness',unreal.MaterialProperty.MP_ROUGHNESS),
            ('Normal',unreal.MaterialProperty.MP_NORMAL),('Occlusion',unreal.MaterialProperty.MP_AMBIENT_OCCLUSION)]:
            editing.connect_material_property(outputs[key],'',channel)
        specular=editing.create_material_expression(material,unreal.MaterialExpressionConstant)
        quiet(specular,'r',.18)
        editing.connect_material_property(specular,'',unreal.MaterialProperty.MP_SPECULAR)
        weather.compose_exterior(material,{'response':dict(weather.OAK,SurfaceWetRoughnessTarget=.64)})
    if compiled.errors:raise RuntimeError(str(compiled.errors))
    compose_winter_cap(material,'thatch_and_walls')
    errors=unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(material)
    if errors:raise RuntimeError(str(errors))
    return material
