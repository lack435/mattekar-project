"""Original ramp cuticle and the accepted membrane gel finish."""
from pathlib import Path
import re

import unreal

from material_graph_edit import batch,quiet,surface_node,require_no_play_session
from material_weather_intent import exempt

SOURCE = Path(unreal.Paths.project_dir())/"SourceArt/Mattekar/Rendition/WorldArt/Dungeons/OlthoiWideRoomSpines"


def chitin():
    require_no_play_session("Preparing the Olthoi ramp finish")
    material = unreal.new_object(unreal.Material)
    edit = unreal.MaterialEditingLibrary
    edit.set_base_material_usage(material,unreal.MaterialUsage.MATUSAGE_INSTANCED_STATIC_MESHES)
    with batch(material) as build:
        quiet(material,"tangent_space_normal",False)
        uv = edit.create_material_expression(material,unreal.MaterialExpressionTextureCoordinate)
        fields = edit.create_material_expression(material,unreal.MaterialExpressionVertexColor)
        world = edit.create_material_expression(material,unreal.MaterialExpressionWorldPosition)
        quiet(world,"world_position_shader_offset",unreal.WorldPositionIncludedOffsets.WPT_CAMERA_RELATIVE)
        normal = edit.create_material_expression(material,unreal.MaterialExpressionVertexNormalWS)
        bindings = dict(UV=uv,Fields=fields,WorldP=world,N=normal)
        for name,filename in (("ChitinColour","chitin_colour"),("ChitinPacked","chitin_packed")):
            texture = unreal.load_asset("/Game/Mattekar/Rendition/WorldArt/Dungeons/OlthoiTunnel/Textures/T_"+filename)
            if not texture:
                raise RuntimeError("Missing accepted cuticle map "+filename)
            expression = edit.create_material_expression(material,unreal.MaterialExpressionTextureObject)
            quiet(expression,"texture",texture)
            quiet(expression,"sampler_type",unreal.MaterialSamplerType.SAMPLERTYPE_MASKS if name=="ChitinPacked" else unreal.MaterialSamplerType.SAMPLERTYPE_COLOR)
            bindings[name] = expression
        outputs = (("Colour",3),("Roughness",1),("Specular",1),("AO",1),("Normal",3))
        channels = surface_node(material,(SOURCE/"chitin_finish.hlsl").read_text(encoding="ascii"),
                                bindings,outputs)
        for name,property_name in (("Colour","MP_BASE_COLOR"),("Roughness","MP_ROUGHNESS"),
                                   ("Specular","MP_SPECULAR"),("AO","MP_AMBIENT_OCCLUSION"),("Normal","MP_NORMAL")):
            if not edit.connect_material_property(channels[name],"",getattr(unreal.MaterialProperty,property_name)):
                raise RuntimeError("Cannot connect ramp "+name)
    if build.errors:
        raise RuntimeError("Ramp cuticle shader: "+str(build.errors))
    return exempt(material,"interior")


def ramp_mucus_surface():
    """Share the membrane optics while keeping the ramp's underlying tissue palette."""
    path = SOURCE.parent / "OlthoiMembraneDoor/membrane_surface.hlsl"
    code = path.read_text(encoding="ascii")
    # The gel field still transmits some of this pigment. Door legibility adjustments
    # must not recolour the ramp. Preserve the original unused glow output as well.
    for name, expression in (
        ("Tissue", "lerp(float3(.022,.075,.027),float3(.065,.19,.052),Cloud)"),
        ("Glow", "float3(.004,.036,.0045)*(.85+.3*Cloud)*(1.-Vein*.75)*(1.-Rim*.94)"),
    ):
        declaration = "float3 " + name + "="
        code, count = re.subn("^" + declaration + r"[^;\n]+;$", declaration + expression + ";",
                              code, flags=re.MULTILINE)
        if count != 1:
            raise ValueError("Expected one membrane declaration for " + name)
    return code


def mucus():
    """Reuse the door's still gel response with the ramp's original pigment."""
    require_no_play_session("Preparing the ramp mucus")
    material = unreal.new_object(unreal.Material)
    edit = unreal.MaterialEditingLibrary
    edit.set_base_material_usage(material,unreal.MaterialUsage.MATUSAGE_INSTANCED_STATIC_MESHES)
    with batch(material) as build:
        quiet(material,"blend_mode",unreal.BlendMode.BLEND_TRANSLUCENT)
        quiet(material,"shading_model",unreal.MaterialShadingModel.MSM_THIN_TRANSLUCENT)
        quiet(material,"translucency_lighting_mode",unreal.TranslucencyLightingMode.TLM_SURFACE_PER_PIXEL_LIGHTING)
        quiet(material,"two_sided",True)
        quiet(material,"tangent_space_normal",False)
        quiet(material,"screen_space_reflections",True)
        quiet(material,"refraction_method",unreal.RefractionMode.RM_NONE)
        vertex = edit.create_material_expression(material,unreal.MaterialExpressionVertexColor)
        uv = edit.create_material_expression(material,unreal.MaterialExpressionTextureCoordinate)
        zero = edit.create_material_expression(material,unreal.MaterialExpressionConstant)
        quiet(zero,"r",0.)
        fields = surface_node(material,"float3 Fields=float3(.3,V.g,V.b);",dict(V=vertex),(("Fields",3),))["Fields"]
        scale = edit.create_material_expression(material,unreal.MaterialExpressionConstant2Vector)
        quiet(scale,"r",24./180.)
        quiet(scale,"g",165./180.)
        coordinate = edit.create_material_expression(material,unreal.MaterialExpressionMultiply)
        edit.connect_material_expressions(uv,"",coordinate,"A")
        edit.connect_material_expressions(scale,"",coordinate,"B")
        world = edit.create_material_expression(material,unreal.MaterialExpressionWorldPosition)
        quiet(world,"world_position_shader_offset",unreal.WorldPositionIncludedOffsets.WPT_CAMERA_RELATIVE)
        normal = edit.create_material_expression(material,unreal.MaterialExpressionVertexNormalWS)
        facing = edit.create_material_expression(material,unreal.MaterialExpressionTwoSidedSign)
        camera = edit.create_material_expression(material,unreal.MaterialExpressionCameraVectorWS)
        vascular = edit.create_material_expression(material,unreal.MaterialExpressionConstant3Vector)
        quiet(vascular,"constant",unreal.LinearColor(0.,0.,0.,0.))
        bindings = dict(Fields=fields,UV=coordinate,Vascular=vascular,Relief=zero,WorldP=world,N=normal,
                        Facing=facing,Weight=zero,Open=zero,ToCamera=camera)
        outputs = (("Colour",3),("Roughness",1),("Specular",1),("Opacity",1),("Transmission",3),("Normal",3),("Coverage",1))
        channels = surface_node(material,ramp_mucus_surface(),bindings,outputs)
        for name,property_name in (("Colour","MP_BASE_COLOR"),("Roughness","MP_ROUGHNESS"),("Specular","MP_SPECULAR"),
                                   ("Opacity","MP_OPACITY"),("Normal","MP_NORMAL")):
            if not edit.connect_material_property(channels[name],"",getattr(unreal.MaterialProperty,property_name)):
                raise RuntimeError("Cannot connect mucus "+name)
        film = edit.create_material_expression(material,unreal.MaterialExpressionThinTranslucentMaterialOutput)
        edit.connect_material_expressions(channels["Transmission"],"",film,"TransmittanceColor")
        edit.connect_material_expressions(channels["Coverage"],"",film,"SurfaceCoverage")
    if build.errors:
        raise RuntimeError("Ramp mucus shader: "+str(build.errors))
    return exempt(material,"interior")
