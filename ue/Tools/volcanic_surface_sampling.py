"""Fixed-plane sampling for the bounded authored volcanic terrain material."""

import unreal


def build_volcanic_sample(mat, parameter, asset_path, sample_uv, y, sampler,
                          scale, absolute_world, world_normal, wall_weight,
                          center, alternate=False, projection_normal=None,
                          array_binding=None, lava_height_arr=None):
    """Blend samples, never world coordinates, and return normals in the terrain frame.

    When ``array_binding`` is ``(texture_object_node, slice_index)``, all three triplanar
    reads sample that shared Texture2DArray via the engine's shared wrap sampler instead of
    allocating a TextureSampleParameter2D SRV per surface/role/alt.
    """
    mel = unreal.MaterialEditingLibrary

    def expression(kind, x, row):
        return mel.create_material_expression(mat, kind, x, row)

    def custom(description, inputs, code, output_type, x, row):
        node = expression(unreal.MaterialExpressionCustom, x, row)
        node.set_editor_property("description", description)
        node.set_editor_property("output_type", output_type)
        fields = []
        for name, source, pin in inputs:
            field = unreal.CustomInput()
            field.set_editor_property("input_name", name)
            fields.append(field)
        node.set_editor_property("inputs", fields)
        node.set_editor_property("code", code)
        for name, source, pin in inputs:
            mel.connect_material_expressions(source, pin, node, name)
        return node

    # Keep texture orientation fixed in world space across opposite-facing walls.
    # These authored rock fields have no directional markings; normal-sign UV flips
    # would introduce another coordinate seam. The normal blend below handles N's sign.
    planes = [sample_uv]
    for axis, swizzle in enumerate(("yz", "xz")):
        code = "float3 P = WSDemote(WSSubtract(LWCAbsoluteWorld, WSPromote(float3(CenterCm.xy, 0.0))));\n"
        code += f"float2 UV = P.{swizzle} * Scale;\n"
        if alternate:
            code += "UV *= 1.41; UV = float2(0.7880*UV.x - 0.6157*UV.y, 0.6157*UV.x + 0.7880*UV.y) + float2(0.271, 0.419);\n"
        code += "return UV;"
        planes.append(custom(
            parameter + " fixed " + swizzle + " projection",
            [("AbsoluteWorld", absolute_world, ""), ("CenterCm", center, "RGB"),
             ("Scale", scale, "")], code,
            unreal.CustomMaterialOutputType.CMOT_FLOAT2, 1680, y + axis * 40))
    warped_planes = []
    samples = []
    is_lava_detail = parameter.startswith("VolcanicLava") and "Macro" not in parameter
    for index, uv in enumerate(planes):
        if parameter.startswith("VolcanicObsidian") and "Macro" not in parameter:
            uv = custom(parameter + " foreground fracture warp", [
                ("UV", uv, ""), ("AbsoluteWorld", absolute_world, ""),
                ("CenterCm", center, "RGB")], """
struct FractureWarpNoise
{
    float Value(float2 P)
    {
        float2 I=floor(P), F=frac(P); F=F*F*(3.0-2.0*F);
        float4 H=frac(sin(float4(
            dot(I,float2(127.1,311.7)),dot(I+float2(1,0),float2(127.1,311.7)),
            dot(I+float2(0,1),float2(127.1,311.7)),
            dot(I+float2(1,1),float2(127.1,311.7))))*43758.5453);
        return lerp(lerp(H.x,H.y,F.x),lerp(H.z,H.w,F.x),F.y);
    }
};
FractureWarpNoise Noise;
float2 P=WSDemote(WSSubtract(LWCAbsoluteWorld, WSPromote(float3(CenterCm.xy, 0.0)))).xy;
float Corner=1.0-smoothstep(0.65,1.0,
    length((P-float2(8293.3,-9577.5))/float2(18000,14000)));
// Continuous fixed-period offsets disrupt rows without cell-boundary UV jumps.
// Every detail channel uses the same warp on each fixed projection plane.
float2 Offset=float2(Noise.Value(UV*0.73+float2(3.7,8.1)),
    Noise.Value(UV*0.73+float2(-11.4,2.6)))-0.5;
return UV+Offset*(0.9*Corner);
""", unreal.CustomMaterialOutputType.CMOT_FLOAT2, 1800, y + index * 40)
        warped_planes.append(uv)
        if array_binding is None:
            node = expression(unreal.MaterialExpressionTextureSampleParameter2D, 1880, y + index * 40)
            node.set_editor_property("parameter_name", parameter)
            node.set_editor_property("texture", unreal.load_asset(asset_path))
            node.set_editor_property("sampler_type", sampler)
            node.set_editor_property("sampler_source", unreal.SamplerSourceMode.SSM_WRAP_WORLD_GROUP_SETTINGS)
            mel.connect_material_expressions(uv, "", node, "UVs")
            samples.append(node)
    normal = sampler == unreal.MaterialSamplerType.SAMPLERTYPE_NORMAL
    code = ""
    if array_binding is not None:
        _tex_obj, slice_index = array_binding
        code += f"""
SamplerState VolcSampler = View.MaterialTextureBilinearWrapedSampler;
float4 Planar = Texture2DArraySample(TexArr, VolcSampler, float3(PlanarUV, {float(slice_index):.1f}));
float4 SideX = Texture2DArraySample(TexArr, VolcSampler, float3(SideXUV, {float(slice_index):.1f}));
float4 SideY = Texture2DArraySample(TexArr, VolcSampler, float3(SideYUV, {float(slice_index):.1f}));
"""
        if normal:
            code += """
Planar = UnpackNormalMap(Planar);
SideX = UnpackNormalMap(SideX);
SideY = UnpackNormalMap(SideY);
"""
            if is_lava_detail:
                code += f"""
// Add 4x high-frequency basalt micro-normal detail so close-up crust stays razor-sharp.
float4 MicroP = UnpackNormalMap(Texture2DArraySample(TexArr, VolcSampler, float3(PlanarUV * 4.0, {float(slice_index):.1f})));
float4 MicroX = UnpackNormalMap(Texture2DArraySample(TexArr, VolcSampler, float3(SideXUV * 4.0, {float(slice_index):.1f})));
float4 MicroY = UnpackNormalMap(Texture2DArraySample(TexArr, VolcSampler, float3(SideYUV * 4.0, {float(slice_index):.1f})));
Planar = float4(normalize(float3(Planar.xy + MicroP.xy * 0.45, Planar.z)), 1.0);
SideX = float4(normalize(float3(SideX.xy + MicroX.xy * 0.45, SideX.z)), 1.0);
SideY = float4(normalize(float3(SideY.xy + MicroY.xy * 0.45, SideY.z)), 1.0);
"""
    code += """
float3 N = normalize(WorldNormal);
float3 W = pow(abs(normalize(ProjectionNormal)), 4.0);
W /= max(W.x + W.y + W.z, 0.0001);
float ProjectionStrength=saturate(WallWeight);
"""
    if parameter.startswith("VolcanicObsidian"):
        code += """
float2 CornerXY=WSDemote(WSSubtract(LWCAbsoluteWorld, WSPromote(float3(CenterCm.xy, 0.0)))).xy;
float Corner=1.0-smoothstep(0.65,1.0,
    length((CornerXY-float2(8293.3,-9577.5))/float2(18000,14000)));
// The foreground's sloping ground needs side samples before it becomes a wall.
ProjectionStrength=lerp(ProjectionStrength,1.0,Corner);
"""
    elif parameter.startswith("VolcanicAsh"):
        code += """
// Ash cone slopes (25-45 deg) stretch planar XY noticeably; let pow(abs(N), 4) govern
// triplanar blending directly once slope passes ~20 deg instead of waiting for cliff angles.
ProjectionStrength = max(ProjectionStrength, 1.0 - smoothstep(0.76, 0.94, abs(N.z)));
"""
    code += """
W.xy *= ProjectionStrength;
W.z = 1.0 - W.x - W.y;
"""
    if normal:
        if alternate:
            code += """
Planar.xy = float2(0.7880*Planar.x + 0.6157*Planar.y, -0.6157*Planar.x + 0.7880*Planar.y);
SideX.xy = float2(0.7880*SideX.x + 0.6157*SideX.y, -0.6157*SideX.x + 0.7880*SideX.y);
SideY.xy = float2(0.7880*SideY.x + 0.6157*SideY.y, -0.6157*SideY.x + 0.7880*SideY.y);
"""
        code += """
// Whiteout each plane against the geometric normal: a neutral normal map must
// reproduce the terrain normal on every plane, including negative-facing walls.
float3 NX = normalize(float3(SideX.z*N.x, SideX.x + N.y, SideX.y + N.z));
float3 NY = normalize(float3(SideY.x + N.x, SideY.z*N.y, SideY.y + N.z));
float3 NZ = normalize(float3(Planar.xy + N.xy, Planar.z*N.z));
float3 World = normalize(NX*W.x + NY*W.y + NZ*W.z);
float4 Result = float4(normalize(TransformWorldVectorToTangent(Parameters.TangentToWorld, World)), 1.0);
"""
    else:
        code += "float4 Result = SideX*W.x + SideY*W.y + Planar*W.z;\n"
    code += "RGB = Result.rgb; R = Result.r; G = Result.g; B = Result.b; A = Result.a; return Result;"
    blend_inputs = (
        [("TexArr", array_binding[0], ""), ("PlanarUV", warped_planes[0], ""),
         ("SideXUV", warped_planes[1], ""), ("SideYUV", warped_planes[2], "")]
        if array_binding is not None
        else [("Planar", samples[0], "RGBA"), ("SideX", samples[1], "RGBA"),
              ("SideY", samples[2], "RGBA")]
    )
    blend_inputs += [
        ("WorldNormal", world_normal, ""),
        ("ProjectionNormal", projection_normal if projection_normal is not None else world_normal, ""),
        ("WallWeight", wall_weight, ""), ("AbsoluteWorld", absolute_world, ""),
        ("CenterCm", center, "RGB"),
    ]
    blend = custom(
        parameter + " fixed-plane sample blend",
        blend_inputs, code,
        unreal.CustomMaterialOutputType.CMOT_FLOAT4, 2060, y)
    outputs = []
    for name in ("RGB", "R", "G", "B", "A"):
        field = unreal.CustomOutput()
        field.set_editor_property("output_name", name)
        field.set_editor_property("output_type", unreal.CustomMaterialOutputType.CMOT_FLOAT3
                                  if name == "RGB" else unreal.CustomMaterialOutputType.CMOT_FLOAT1)
        outputs.append(field)
    blend.set_editor_property("additional_outputs", outputs)
    return blend
