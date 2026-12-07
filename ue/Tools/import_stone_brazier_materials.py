"""Saved stone brazier PBR and fuel/ember graphs; public inputs only. The fire is the fire kit's."""
from pathlib import Path
import unreal
from material_graph_edit import batch,quiet,surface_node,clear_expressions
from material_weather_intent import exempt,exterior
from import_cottage_props import save
import authored_roof_weather as roof

ROOT=Path(__file__).resolve().parents[1]/'SourceArt/Mattekar/Rendition/WorldArt/Dungeons/StoneBrazier'
ASSET_ROOT='/Game/Mattekar/Rendition/WorldArt/Dungeons/StoneBrazier/'

def asset_material(name):
    material=unreal.load_asset(ASSET_ROOT+name)
    if not material:
        material=unreal.AssetToolsHelpers.get_asset_tools().create_asset(name,ASSET_ROOT.rstrip('/'),unreal.Material,unreal.MaterialFactoryNew())
    if not material:raise RuntimeError('Cannot create '+name)
    clear_expressions(material)
    return material


def build(textures):
    mel=unreal.MaterialEditingLibrary
    result={}
    def node(mat,kind,**values):
        expression=mel.create_material_expression(mat,kind)
        for key,value in values.items():quiet(expression,key,value)
        return expression
    def connect(source,prop):
        if not mel.connect_material_property(source,'',prop):raise RuntimeError('Material pin '+str(prop))
    for part in ('stone','fuel','ember'):
        mat=asset_material('M_'+part)
        with batch(mat) as compiled:
            quiet(mat,'used_with_instanced_static_meshes',True)
            uv=node(mat,unreal.MaterialExpressionTextureCoordinate)
            vertex=node(mat,unreal.MaterialExpressionVertexColor)
            time=node(mat,unreal.MaterialExpressionTime)
            heat=node(mat,unreal.MaterialExpressionScalarParameter,parameter_name='FixtureLit',default_value=1.)
            bindings=dict(UV=uv,Role=(vertex,'A'),Seed=(vertex,'R'),Time=time,Heat=heat)
            if part=='stone':
                for role,prop in (('color',unreal.MaterialProperty.MP_BASE_COLOR),
                        ('normal',unreal.MaterialProperty.MP_NORMAL),
                        ('roughness',unreal.MaterialProperty.MP_ROUGHNESS),
                        ('metallic',unreal.MaterialProperty.MP_METALLIC)):
                    sample=mel.create_material_expression(mat,unreal.MaterialExpressionTextureSample)
                    sample.set_editor_property('texture',textures[role])
                    if not mel.connect_material_property(sample,'RGB' if role in ('color','normal') else 'R',prop):
                        raise RuntimeError('Cannot connect stone '+role)
            elif part in ('fuel','ember'):
                code=(ROOT/'fuel.hlsl').read_text(encoding='ascii')
                if part=='ember':code=code.replace('crack*hot*Heat','(.35+crack*.65)*(.3+hot*.7)*Heat')
                surface=surface_node(mat,code,bindings,(('Colour',3),('Roughness',1),('Glow',3)))
                connect(surface['Colour'],unreal.MaterialProperty.MP_BASE_COLOR)
                connect(surface['Roughness'],unreal.MaterialProperty.MP_ROUGHNESS)
                exposure=node(mat,unreal.MaterialExpressionEyeAdaptationInverse)
                multiply=node(mat,unreal.MaterialExpressionMultiply)
                mel.connect_material_expressions(surface['Glow'],'',multiply,'A')
                mel.connect_material_expressions(exposure,'',multiply,'B')
                connect(multiply,unreal.MaterialProperty.MP_EMISSIVE_COLOR)
        if compiled.errors:raise RuntimeError(part+': '+str(compiled.errors))
        errors=unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(mat)
        if errors:raise RuntimeError(part+': '+str(errors))
        # A placed brazier can stand outdoors (#4596): its stone composes the gated exterior
        # stage, and the burning fuel and embers take no weather anywhere.
        if part=='stone':exterior(mat,roof.STONE)
        else:exempt(mat,'emissive')
        save(mat)
        result[part]=mat
    return result


def hidden_material():
    material=asset_material('M_NativeHidden')
    with batch(material) as compiled:
        quiet(material,'blend_mode',unreal.BlendMode.BLEND_MASKED)
        quiet(material,'used_with_instanced_static_meshes',True)
        zero=unreal.MaterialEditingLibrary.create_material_expression(material,unreal.MaterialExpressionConstant)
        quiet(zero,'r',0.)
        unreal.MaterialEditingLibrary.connect_material_property(zero,'',unreal.MaterialProperty.MP_OPACITY_MASK)
    if compiled.errors:raise RuntimeError(str(compiled.errors))
    exempt(material,'hidden');save(material)
    return material
