"""Shallow optical fracture relief on the canonical caldera wall; no displacement."""

WALL_FIELD_HLSL = """
float3 P = WSDemote(WSSubtract(LWCAbsoluteWorld, WSPromote(float3(CenterCm, 0)))) * 0.01;
float Region = 1.0 - smoothstep(0.72, 1.0,
    length((P.xy - float2(-60, -560)) / float2(550, 290)));
// Shallow dressing may share the terrain's deposit slope while retaining its
// own facet normals for lighting. Negative leaves ordinary terrain unchanged.
float CoverageZ = CoverageNormalZ >= 0 ? saturate(CoverageNormalZ) : abs(WorldNormal.z);
float Gate = saturate(Active) * Region * (1.0 - smoothstep(0.68, 0.96, CoverageZ));
if (Gate <= 0.0001) return 0;
struct WallNoise
{
    float Hash(float2 P) { return frac(sin(dot(P, float2(127.1,311.7))) * 43758.5453); }
    float Value(float2 P)
    {
        float2 I = floor(P), F = frac(P); F = F*F*(3-2*F);
        return lerp(lerp(Hash(I), Hash(I+float2(1,0)), F.x),
                    lerp(Hash(I+float2(0,1)), Hash(I+1), F.x), F.y);
    }
};
WallNoise Noise;
// Fixed wall plane, not a blend of projection coordinates. The study selects the
// north wall, whose relief can be read in X/Z without moving the terrain silhouette.
float2 Frame = float2(P.x + P.y * 0.18, P.z + P.x * 0.12);
float2 Warp = float2(Noise.Value(Frame/float2(4,7)), Noise.Value(Frame/float2(7,4)+11.7))-0.5;
float2 Q = (Frame + Warp*2.4) / float2(13.0, 9.0);
float2 Cell = floor(Q);
float First = 100, Second = 100, Plate = 0;
[unroll] for (int Y=-1; Y<=1; ++Y)
{
    [unroll] for (int X=-1; X<=1; ++X)
    {
        float2 Id = Cell + float2(X,Y);
        float Rand = Noise.Hash(Id);
        float2 Site = Id + 0.2 + 0.6*float2(Rand, Noise.Hash(Id+23.7));
        float2 D = Q-Site;
        float Dist = dot(D,D);
        if (Dist < First) { Second=First; First=Dist; Plate=Rand; }
        else Second=min(Second,Dist);
    }
}
float Gap = max(0, sqrt(Second)-sqrt(First));
float Face = smoothstep(0.012, 0.09, Gap);
// Broad exposed-face groups break up the ash deposit; smaller noise roughens
// their margins. Fixed periods keep the field stable across blocks.
float Fine = Noise.Value(Frame/float2(1.4,3.8)+3.7);
float Cluster = Noise.Value((Frame+Warp*4.0)/float2(8,24)+17.3)*0.35
              + Noise.Value(Frame/float2(28,38)-8.1)*0.50
              + Fine*0.15;
float Exposed = smoothstep(0.30,0.60,Cluster);
// Preserve the earlier snow breakup independently of the broader ash groups.
float SnowCluster = Noise.Value((Frame+Warp*4.0)/float2(5,16)+17.3)*0.46
                  + Noise.Value(Frame/float2(19,31)-8.1)*0.32 + Fine*0.22;
float SnowExposed = smoothstep(0.25,0.78,SnowCluster);
// A fourteen-centimetre height field drives normals only. No WPO or collision change.
float Height = Face * (0.06 + 0.08*Plate);
return float4(Exposed*Gate, Height*Gate, SnowExposed*Gate, Gate);
"""


def build_wall_projection_normal(mat, world_normal):
    """Wall shelves sample the same texture planes as their fitted substrate."""
    import unreal
    mel = unreal.MaterialEditingLibrary
    def expr(kind):
        return mel.create_material_expression(mat, kind)
    up = expr(unreal.MaterialExpressionConstant3Vector)
    up.set_editor_property('constant', unreal.LinearColor(0, 0, 1, 1))
    transform = expr(unreal.MaterialExpressionTransform)
    transform.set_editor_property('transform_source_type', unreal.MaterialVectorCoordTransformSource.TRANSFORMSOURCE_LOCAL)
    transform.set_editor_property('transform_type', unreal.MaterialVectorCoordTransform.TRANSFORM_WORLD)
    mel.connect_material_expressions(up, '', transform, '')
    plane = expr(unreal.MaterialExpressionVertexInterpolator)
    mel.connect_material_expressions(transform, '', plane, '')
    marker = expr(unreal.MaterialExpressionPerInstanceCustomData)
    marker.set_editor_property('data_index', 3)
    marker.set_editor_property('const_default_value', -1.0)
    gate = expr(unreal.MaterialExpressionVertexInterpolator)
    mel.connect_material_expressions(marker, '', gate, '')
    node = expr(unreal.MaterialExpressionCustom)
    node.set_editor_property('description', 'Wall shelf substrate texture projection')
    node.set_editor_property('output_type', unreal.CustomMaterialOutputType.CMOT_FLOAT3)
    inputs = []
    for name in ('WorldNormal', 'Plane', 'Marker'):
        field = unreal.CustomInput()
        field.set_editor_property('input_name', name)
        inputs.append(field)
    node.set_editor_property('inputs', inputs)
    node.set_editor_property('code', 'return Marker >= 0 ? normalize(Plane) : WorldNormal;')
    for name, source in (('WorldNormal', world_normal), ('Plane', plane), ('Marker', gate)):
        if not mel.connect_material_expressions(source, '', node, name):
            raise RuntimeError('wall projection connection failed: ' + name)
    return node


def build_wall_relief(mat, absolute_world, center, world_normal, active, contacts, obs_normal, obs_color, obs_surface):
    import unreal
    mel = unreal.MaterialEditingLibrary

    def custom(name, sources, code, kind, y):
        node = mel.create_material_expression(mat, unreal.MaterialExpressionCustom, 2580, y)
        node.set_editor_property("description", name)
        node.set_editor_property("output_type", kind)
        inputs = []
        for key in sources:
            field = unreal.CustomInput()
            field.set_editor_property("input_name", key)
            inputs.append(field)
        node.set_editor_property("inputs", inputs)
        node.set_editor_property("code", code)
        for key, source in sources.items():
            if not mel.connect_material_expressions(source, "", node, key):
                raise RuntimeError("wall relief connection failed: " + key)
        return node

    coverage_normal = mel.create_material_expression(mat, unreal.MaterialExpressionScalarParameter, 2400, 1860)
    coverage_normal.set_editor_property('parameter_name', 'VolcanicWallCoverageNormalZ')
    coverage_normal.set_editor_property('default_value', -1.0)
    # Wall HISM appends the underlying slope at slot 3; ordinary terrain defaults to -1.
    instance_normal = mel.create_material_expression(mat, unreal.MaterialExpressionPerInstanceCustomData, 2200, 1810)
    instance_normal.set_editor_property('data_index', 3)
    instance_normal.set_editor_property('const_default_value', -1.0)
    interpolated = mel.create_material_expression(mat, unreal.MaterialExpressionVertexInterpolator, 2280, 1810)
    mel.connect_material_expressions(instance_normal, '', interpolated, '')
    coverage_input = mel.create_material_expression(mat, unreal.MaterialExpressionMax, 2480, 1860)
    mel.connect_material_expressions(coverage_normal, '', coverage_input, 'A')
    mel.connect_material_expressions(interpolated, '', coverage_input, 'B')
    field = custom("Bounded north-wall fracture field", {
        "AbsoluteWorld": absolute_world, "CenterCm": center,
        "WorldNormal": world_normal, "Active": active,
        "CoverageNormalZ": coverage_input}, WALL_FIELD_HLSL,
        unreal.CustomMaterialOutputType.CMOT_FLOAT4, 1900)
    local_position = mel.create_material_expression(mat, unreal.MaterialExpressionPreSkinnedPosition, 2200, 2040)
    local_height = mel.create_material_expression(mat, unreal.MaterialExpressionVertexInterpolator, 2280, 2040)
    mel.connect_material_expressions(local_position, '', local_height, '')
    outcrop_marker = mel.create_material_expression(mat, unreal.MaterialExpressionPerInstanceCustomData)
    outcrop_marker.set_editor_property('data_index', 4)
    outcrop_marker.set_editor_property('const_default_value', 0.0)
    outcrop = mel.create_material_expression(mat, unreal.MaterialExpressionVertexInterpolator)
    mel.connect_material_expressions(outcrop_marker, '', outcrop, '')
    weights = custom("Wall rock exposure conserves snow and ash coverage", dict(
        zip(("Obsidian", "Lava", "Ash", "Snow"), contacts), Field=field,
        AbsoluteWorld=absolute_world, CenterCm=center, LocalPosition=local_height,
        CoverageNormalZ=coverage_input, Active=active, Outcrop=outcrop), """
// Group exposed rock into connected faces instead of tinting the entire ash belt.
// Field.r includes the existing region/slope gate; zero remains an exact no-op.
float AshCut = Ash * smoothstep(0.12,0.75,Field.r) * 0.98;
float SnowCut = Snow * smoothstep(0.25,0.88,Field.b) * 0.82;
// Snow bridges the buried margins; only irregular raised faces break through it.
// Fixed world noise avoids a repeated outline on each imported shelf.
float3 P = WSDemote(WSSubtract(LWCAbsoluteWorld, WSPromote(float3(CenterCm, 0)))) * 0.01;
struct DepositNoise
{
    float Hash(float2 Q) { return frac(sin(dot(Q,float2(127.1,311.7)))*43758.5453); }
    float Value(float2 Q)
    {
        float2 I=floor(Q), F=frac(Q); F=F*F*(3-2*F);
        return lerp(lerp(Hash(I),Hash(I+float2(1,0)),F.x),
                    lerp(Hash(I+float2(0,1)),Hash(I+1),F.x),F.y);
    }
};
DepositNoise Grain;
float2 Frame = float2(P.x+P.y*0.63,P.z-P.y*0.41);
float Noise = Grain.Value(Frame/3.8)*0.65 + Grain.Value(Frame/0.48+13.7)*0.35;
float Crest = smoothstep(12.0,28.0,LocalPosition.z);
float Breakup = smoothstep(0.24,0.78,Noise+(Crest-0.5)*0.2);
float Dressing = CoverageNormalZ >= 0 ? saturate(Active) : 0;
SnowCut = max(SnowCut, Snow * smoothstep(8.0,24.0,LocalPosition.z) * Breakup * Dressing * 0.82);
SnowCut = max(SnowCut, Snow * smoothstep(10.0,24.0,LocalPosition.z) * Dressing * saturate(Outcrop) * (0.28 + 0.40*Breakup));
return float4(Obsidian+AshCut+SnowCut, Lava, Ash-AshCut, Snow-SnowCut);
""", unreal.CustomMaterialOutputType.CMOT_FLOAT4, 1960)
    channels = []
    for i in range(4):
        channel = mel.create_material_expression(mat, unreal.MaterialExpressionComponentMask, 2700, 1960+i*60)
        for j, key in enumerate(("r", "g", "b", "a")):
            channel.set_editor_property(key, i == j)
        mel.connect_material_expressions(weights, "", channel, "")
        channels.append(channel)
    normal = custom("Fourteen-centimetre wall fracture optical normal", {
        "AbsoluteWorld": absolute_world, "WorldNormal": world_normal,
        "SampledNormal": obs_normal, "Field": field}, """
float3 N = normalize(WorldNormal);
float3 Dx = WSDdxDemote(LWCAbsoluteWorld)*0.01, Dy = WSDdyDemote(LWCAbsoluteWorld)*0.01;
float3 R1 = cross(Dy,N), R2 = cross(N,Dx);
float Det = dot(Dx,R1);
float3 Grad = (ddx(Field.g)*R1 + ddy(Field.g)*R2) * sign(Det) / max(abs(Det),0.000001);
float3 Relief = normalize(TransformWorldVectorToTangent(Parameters.TangentToWorld, normalize(N-Grad)));
return normalize(float3(SampledNormal.xy + Relief.xy, SampledNormal.z * Relief.z));
""", unreal.CustomMaterialOutputType.CMOT_FLOAT3, 2260)
    color = custom("Weathered wall obsidian body", {"Original": obs_color, "Field": field}, """
float3 Rock = Original * 2.0 + float3(0.001,0.0015,0.002);
return lerp(Original,Rock,saturate(Field.a));
""", unreal.CustomMaterialOutputType.CMOT_FLOAT3, 2320)
    surface = custom("Weathered wall rock roughness", {"Original": obs_surface, "Field": field}, """
return float3(lerp(Original.r,max(0.64,Original.r),saturate(Field.a)), Original.gb);
""", unreal.CustomMaterialOutputType.CMOT_FLOAT3, 2380)
    return channels, normal, color, surface, coverage_input


def soften_wall_snow(mat, snow_normal, world_normal, coverage_normal, active):
    """Let snow blanket the small facet breaks without flattening exposed rock."""
    import unreal
    mel = unreal.MaterialEditingLibrary
    up = mel.create_material_expression(mat, unreal.MaterialExpressionConstant3Vector, 3300, 1800)
    up.set_editor_property('constant', unreal.LinearColor(0,0,1,1))
    transform = mel.create_material_expression(mat, unreal.MaterialExpressionTransform, 3420, 1800)
    transform.set_editor_property('transform_source_type', unreal.MaterialVectorCoordTransformSource.TRANSFORMSOURCE_LOCAL)
    transform.set_editor_property('transform_type', unreal.MaterialVectorCoordTransform.TRANSFORM_WORLD)
    mel.connect_material_expressions(up, '', transform, '')
    plane = mel.create_material_expression(mat, unreal.MaterialExpressionVertexInterpolator, 3540, 1800)
    mel.connect_material_expressions(transform, '', plane, '')
    node = mel.create_material_expression(mat, unreal.MaterialExpressionCustom, 3800, 1800)
    node.set_editor_property('description', 'Snow blankets shallow wall facet edges')
    node.set_editor_property('output_type', unreal.CustomMaterialOutputType.CMOT_FLOAT3)
    sources = dict(SnowNormal=snow_normal, WorldNormal=world_normal, PlaneNormal=plane,
                   CoverageNormalZ=coverage_normal, Active=active)
    inputs=[]
    for name in sources:
        field=unreal.CustomInput()
        field.set_editor_property('input_name',name)
        inputs.append(field)
    node.set_editor_property('inputs',inputs)
    node.set_editor_property('code', """
if (CoverageNormalZ < 0 || Active <= 0.0001) return SnowNormal;
float3 N = normalize(WorldNormal);
float3 Plane = normalize(PlaneNormal);
float3 SnowWorld = TransformTangentVectorToWorld(Parameters.TangentToWorld,SnowNormal);
float3 Blanket = normalize(SnowWorld + (Plane-N)*saturate(Active));
return normalize(TransformWorldVectorToTangent(Parameters.TangentToWorld,Blanket));
""")
    for name,source in sources.items():
        if not mel.connect_material_expressions(source,'',node,name):
            raise RuntimeError('wall snow connection failed: '+name)
    return node
