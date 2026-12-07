"""Saved earth-tunnel and standing-lantern material graphs. No audition state."""
from pathlib import Path
import unreal
from material_graph_edit import batch, clear_expressions, quiet, surface_node
from material_weather_intent import exempt, exterior
from import_cottage_props import save
import authored_roof_weather as roof

SOURCE = Path(__file__).resolve().parents[1] / 'SourceArt/Mattekar/Rendition/WorldArt/Dungeons'
EARTH_SOURCE = SOURCE / 'EarthTunnel'
LANTERN_SOURCE = SOURCE / 'StandingLantern'
EARTH_ROOT = '/Game/Mattekar/Rendition/WorldArt/Dungeons/EarthTunnel/'
LANTERN_ROOT = '/Game/Mattekar/Rendition/WorldArt/Dungeons/StandingLantern/'
# A placed lantern can stand outdoors, so its opaque iron composes the gated exterior stage
# (#4596); the unlit flame takes no weather anywhere. The translucent glass keeps its tag.
LANTERN_EXTERIOR = {'iron': roof.IRON}
LANTERN_DRY = {'flame': 'emissive'}


def asset_material(root, name):
    material = unreal.load_asset(root + name)
    if not material:
        material = unreal.AssetToolsHelpers.get_asset_tools().create_asset(
            name, root.rstrip('/'), unreal.Material, unreal.MaterialFactoryNew())
    if not material:
        raise RuntimeError('Cannot create ' + root + name)
    clear_expressions(material)
    return material


def finish(material, response=None, reason='interior'):
    if response:
        exterior(material, response)
    else:
        exempt(material, reason)
    errors = list(unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(material))
    if errors:
        raise RuntimeError(str(errors))
    save(material)
    return material


def hidden_material(root):
    material = asset_material(root, 'M_NativeHidden')
    with batch(material):
        quiet(material, 'blend_mode', unreal.BlendMode.BLEND_MASKED)
        quiet(material, 'used_with_instanced_static_meshes', True)
        zero = unreal.MaterialEditingLibrary.create_material_expression(material, unreal.MaterialExpressionConstant)
        quiet(zero, 'r', 0.)
        unreal.MaterialEditingLibrary.connect_material_property(zero, '', unreal.MaterialProperty.MP_OPACITY_MASK)
    return finish(material)


def output_filter():
    material = asset_material(LANTERN_ROOT, 'M_OutputFilter')
    with batch(material):
        quiet(material, 'material_domain', unreal.MaterialDomain.MD_LIGHT_FUNCTION)
        value = unreal.MaterialEditingLibrary.create_material_expression(material, unreal.MaterialExpressionConstant)
        quiet(value, 'r', .45)
        unreal.MaterialEditingLibrary.connect_material_property(value, '', unreal.MaterialProperty.MP_EMISSIVE_COLOR)
    return finish(material)


def lantern_materials(texture, parts=('iron', 'glass', 'flame')):
    mel=unreal.MaterialEditingLibrary
    result={}
    def node(mat,kind,**values):
        expression=mel.create_material_expression(mat,kind)
        for key,value in values.items():quiet(expression,key,value)
        return expression
    for part in parts:
        mat=asset_material(LANTERN_ROOT, 'M_'+part)
        with batch(mat):
            quiet(mat,'used_with_instanced_static_meshes',True)
            quiet(mat,'two_sided',part!='iron')
            quiet(mat,'tangent_space_normal',False)
            uv=node(mat,unreal.MaterialExpressionTextureCoordinate)
            vertex=node(mat,unreal.MaterialExpressionVertexColor)
            if part=='iron':
                n=node(mat,unreal.MaterialExpressionVertexNormalWS)
                p=node(mat,unreal.MaterialExpressionWorldPosition)
                tex=node(mat,unreal.MaterialExpressionTextureObject,texture=texture)
                outputs=(('Colour',3),('Roughness',1),('Metallic',1),('Normal',3),('AO',1))
                surface=surface_node(mat,(LANTERN_SOURCE/'iron.hlsl').read_text(encoding='ascii'),
                    dict(UV=uv,Iron=tex,N=n,P=p,Tint=vertex,Role=(vertex,'A')),outputs)
                for name,prop in (('Colour',unreal.MaterialProperty.MP_BASE_COLOR),
                        ('Roughness',unreal.MaterialProperty.MP_ROUGHNESS),
                        ('Metallic',unreal.MaterialProperty.MP_METALLIC),
                        ('Normal',unreal.MaterialProperty.MP_NORMAL),
                        ('AO',unreal.MaterialProperty.MP_AMBIENT_OCCLUSION)):
                    mel.connect_material_property(surface[name],'',prop)
            elif part=='glass':
                quiet(mat,'blend_mode',unreal.BlendMode.BLEND_TRANSLUCENT)
                quiet(mat,'translucency_lighting_mode',unreal.TranslucencyLightingMode.TLM_SURFACE_PER_PIXEL_LIGHTING)
                camera=node(mat,unreal.MaterialExpressionCameraVectorWS)
                n=node(mat,unreal.MaterialExpressionVertexNormalWS)
                code=(LANTERN_SOURCE/'glass.hlsl').read_text(encoding='ascii')
                surface=surface_node(mat,code,dict(UV=uv,N=n,Camera=camera),
                                     (('Colour',3),('Opacity',1),('Roughness',1),('Glow',3)))
                for name,prop in (('Colour',unreal.MaterialProperty.MP_BASE_COLOR),
                        ('Opacity',unreal.MaterialProperty.MP_OPACITY),
                        ('Roughness',unreal.MaterialProperty.MP_ROUGHNESS)):
                    mel.connect_material_property(surface[name],'',prop)
                spec=node(mat,unreal.MaterialExpressionConstant,r=.5)
                mel.connect_material_property(spec,'',unreal.MaterialProperty.MP_SPECULAR)
                exposure=node(mat,unreal.MaterialExpressionEyeAdaptationInverse)
                lit=node(mat,unreal.MaterialExpressionScalarParameter,parameter_name='FixtureLit',default_value=1.)
                gain=node(mat,unreal.MaterialExpressionMultiply)
                mel.connect_material_expressions(exposure,'',gain,'A')
                mel.connect_material_expressions(lit,'',gain,'B')
                glow=node(mat,unreal.MaterialExpressionMultiply)
                mel.connect_material_expressions(surface['Glow'],'',glow,'A')
                mel.connect_material_expressions(gain,'',glow,'B')
                mel.connect_material_property(glow,'',unreal.MaterialProperty.MP_EMISSIVE_COLOR)
            else:
                quiet(mat,'shading_model',unreal.MaterialShadingModel.MSM_UNLIT)
                time=node(mat,unreal.MaterialExpressionTime)
                code='''float flicker=1+.045*sin(Time*7.1)+.025*sin(Time*13.4);
float3 Glow=lerp(float3(5.0,1.9,.24),float3(13,10.7,5.7),Role)*flicker;
float3 Motion=float3(.19*sin(Time*3+UV.y*4),.13*cos(Time*4+UV.y*3),.0)*UV.y;'''
                surface=surface_node(mat,code,dict(UV=uv,Time=time,Role=(vertex,'A')),
                                     (('Glow',3),('Motion',3)))
                exposure=node(mat,unreal.MaterialExpressionEyeAdaptationInverse)
                compensated=node(mat,unreal.MaterialExpressionMultiply)
                if not mel.connect_material_expressions(surface['Glow'],'',compensated,'A'):
                    raise RuntimeError('Cannot connect flame emission')
                if not mel.connect_material_expressions(exposure,'',compensated,'B'):
                    raise RuntimeError('Cannot compensate flame exposure')
                mel.connect_material_property(compensated,'',unreal.MaterialProperty.MP_EMISSIVE_COLOR)
                mel.connect_material_property(surface['Motion'],'',unreal.MaterialProperty.MP_WORLD_POSITION_OFFSET)
        errors=unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(mat)
        if errors:raise RuntimeError(part+': '+'; '.join(errors))
        result[part]=finish(mat,LANTERN_EXTERIOR.get(part),LANTERN_DRY.get(part,'interior'))
    return result
