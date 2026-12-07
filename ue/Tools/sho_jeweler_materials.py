"""Saved jeweler interior finishes, using existing original Sho maps and surface tiers."""
import json
from pathlib import Path
import unreal
import authored_roof_weather as weather
from import_cottage_props import promote
from material_graph_edit import batch,quiet,surface_node
from sho_smith_materials import response

SOURCE=Path(__file__).resolve().parents[1]/'SourceArt/Mattekar/Rendition/WorldArt/Sho/Jeweler'
ROOT='/Game/Mattekar/Rendition/WorldArt/Sho/Jeweler/'


def finish(role,textures):
    material=unreal.new_object(unreal.Material)
    edit,prop=unreal.MaterialEditingLibrary,unreal.MaterialProperty
    with batch(material) as compiled:
        quiet(material,'used_with_instanced_static_meshes',True)
        quiet(material,'tangent_space_normal',True)
        vertex=edit.create_material_expression(material,unreal.MaterialExpressionVertexColor)
        bindings=dict(Vertex=vertex,UV=edit.create_material_expression(material,unreal.MaterialExpressionTextureCoordinate))
        if role=='panel_timber':bindings['Role']=(vertex,'A')
        if role=='floor_timber':bindings['Traffic']=(vertex,'A')
        plate='timber_grain' if 'timber' in role else 'worked_plaster'
        for name,suffix in (('Plate','base'),('Relief','normal')):
            node=edit.create_material_expression(material,unreal.MaterialExpressionTextureObject)
            quiet(node,'texture',textures[plate+'_'+suffix]);bindings[name]=node
        high=edit.create_material_expression(material,unreal.MaterialExpressionConstant);quiet(high,'r',1.)
        low=edit.create_material_expression(material,unreal.MaterialExpressionConstant);quiet(low,'r',0.)
        gate=edit.create_material_expression(material,unreal.MaterialExpressionStaticSwitchParameter)
        quiet(gate,'parameter_name','SurfaceTierHigh');quiet(gate,'default_value',True)
        edit.connect_material_expressions(high,'',gate,'True');edit.connect_material_expressions(low,'',gate,'False')
        bindings['DetailTier']=gate
        outputs=surface_node(material,(SOURCE/'shaders'/(role+'.hlsl')).read_text(encoding='ascii'),bindings,
            [('Base',3),('Roughness',1),('Normal',3),('Occlusion',1)])
        for name,channel in (('Base',prop.MP_BASE_COLOR),('Roughness',prop.MP_ROUGHNESS),
                            ('Normal',prop.MP_NORMAL),('Occlusion',prop.MP_AMBIENT_OCCLUSION)):
            edit.connect_material_property(outputs[name],'',channel)
        specular=dict(panel_timber=.24,panel_plaster=.15,screen_paper=.12,floor_timber=.18)[role]
        for channel,value in ((prop.MP_SPECULAR,specular),(prop.MP_METALLIC,0.)):
            node=edit.create_material_expression(material,unreal.MaterialExpressionConstant);quiet(node,'r',value)
            edit.connect_material_property(node,'',channel)
        wet_response=weather.OAK if role=='floor_timber' else response(role)
        weather.compose_exterior(material,{'response':wet_response})
    if compiled.errors:raise RuntimeError(role+': '+str(compiled.errors))
    return promote(material,ROOT+'M_'+role)


def build():
    paths=json.loads((SOURCE.parent/'Smith/textures.json').read_text(encoding='ascii'))
    textures={name:unreal.load_asset(path) for name,path in paths.items()}
    if not all(textures.values()):raise RuntimeError('Missing shared original Sho map')
    result={role:finish(role,textures) for role in ('panel_timber','panel_plaster','screen_paper','floor_timber')}
    return result
