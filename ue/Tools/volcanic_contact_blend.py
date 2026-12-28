"""A single partition for volcanic snow, substrate and weather retention."""

SNOW_EDGE_HLSL = """
if (Active <= 0.0001) return float4(0, 0, 0, saturate(RawSnow));
uint W, H;
IdxTex.GetDimensions(W, H);
int2 Hi = int2((int)W - 1, (int)H - 1);
// All deposits use a fixed world lattice. Neighbour blocks read the same source
// positions; the compact kernel reaches zero before a tap enters or leaves.
float2 Local = AbsoluteXY - CenterCm;
float2 Q = Local / 3200.0 + float2(23.7, -15.1);
float2 I = floor(Q);
float2 F = frac(Q); F = F * F * (3.0 - 2.0 * F);
float4 Hash = frac(sin(float4(
    dot(I, float2(127.1,311.7)), dot(I + float2(1,0), float2(127.1,311.7)),
    dot(I + float2(0,1), float2(127.1,311.7)),
    dot(I + float2(1,1), float2(127.1,311.7)))) * 43758.5453);
float Noise = lerp(lerp(Hash.x, Hash.y, F.x), lerp(Hash.z, Hash.w, F.x), F.y);
float Detail = sin(Local.x / 730.0 + Noise * 3.0) * sin(Local.y / 910.0);
float2 Warp = float2(Noise - 0.5, Detail * 0.5) * 3000.0;
float2 Deposit = AbsoluteXY + Warp;
float2 Grid = floor(Deposit / 1200.0) * 1200.0;
float4 Nearby = 0;
float KernelSum = 0;
[unroll] for (int Y = -3; Y <= 3; ++Y)
{
    [unroll] for (int X = -3; X <= 3; ++X)
    {
        // These six taps lie outside the kernel wherever the deposit sits in its grid cell.
        if ((abs(X) == 3 && abs(Y) == 3) || (X == -3 && Y == -2) || (X == -2 && Y == -3)) continue;
        // Offset onto texel centres in the shipped 1.5 m source grid.
        float2 Sample = Grid + float2(X, Y) * 1200.0 + 375.0;
        float2 Delta = (Sample - Deposit) / 3600.0;
        float Kernel = saturate(1.0 - dot(Delta, Delta));
        Kernel *= Kernel;
        float2 SampleUV = UV + (Sample - AbsoluteXY) * ControlScale;
        int2 C = clamp(int2(floor(SampleUV * float2(W, H))), int2(0, 0), Hi);
        float2 Idx = floor(IdxTex.Load(int3(C, 0)).rg * 255.0 + 0.5);
        float Share = saturate(WtTex.Load(int3(C, 0)).r);
        float4 A = float4(Idx.x == 6 || Idx.x == 14, Idx.x == 25, Idx.x == 26, Idx.x == 2);
        float4 B = float4(Idx.y == 6 || Idx.y == 14, Idx.y == 25, Idx.y == 26, Idx.y == 2);
        Nearby += lerp(A, B, Share) * Kernel;
        KernelSum += Kernel;
    }
}
Nearby /= max(KernelSum, 0.0001);
float AshRock = Nearby.x + Nearby.z;
float AshShare = Nearby.z / max(AshRock, 0.0001);
float AshThreshold = 0.5 - (Noise - 0.5) * 0.55;
AshShare = smoothstep(AshThreshold - 0.24, AshThreshold + 0.24, AshShare);
Nearby.xz = float2(1.0 - AshShare, AshShare) * AshRock;
float2 FineQ = Local / 280.0;
float2 FineI = floor(FineQ);
float2 FineF = frac(FineQ); FineF = FineF * FineF * (3.0 - 2.0 * FineF);
float4 FineHash = frac(sin(float4(
    dot(FineI, float2(127.1,311.7)), dot(FineI + float2(1,0), float2(127.1,311.7)),
    dot(FineI + float2(0,1), float2(127.1,311.7)),
    dot(FineI + float2(1,1), float2(127.1,311.7)))) * 43758.5453);
float Fine = lerp(lerp(FineHash.x, FineHash.y, FineF.x), lerp(FineHash.z, FineHash.w, FineF.x), FineF.y);
// Keep the lower threshold above zero: noise must never invent snow far from a deposit.
float Threshold = max(0.16, 0.23 + (Noise - 0.5) * 0.28 + Detail * 0.12 + (Fine - 0.5) * 0.18);
float Snow = Nearby.w > 0.0001 ? smoothstep(max(0.025, Threshold - 0.20), Threshold + 0.30, Nearby.w) : 0.0;
return float4(Nearby.xyz, Snow);
"""

WEIGHTS_HLSL = """
float4 Raw = saturate(float4(Obsidian + Transition, Lava, Ash, RawSnow));
float Admitted = saturate(dot(Raw, 1.0));
float Rock = dot(Raw.xyz, 1.0);
float3 Substrate = Rock > 0.0001 ? Raw.xyz : NaturalSnow.xyz;
float AshRock = Raw.x + Raw.z;
float NearAshRock = NaturalSnow.x + NaturalSnow.z;
if (AshRock > 0.0001 && NearAshRock > 0.0001)
    Substrate.xz = lerp(Raw.xz, NaturalSnow.xz * (AshRock / NearAshRock), 0.85);
float SubstrateSum = dot(Substrate, 1.0);
// Where erosion exposes source snow, borrow the actual neighbouring substrate.
// Fully snowy interiors stay snow; there is no uncovered Classic layer.
float Snow = SubstrateSum > 0.0001 ? min(saturate(NaturalSnow.w), Admitted) : Admitted;
return float4(Substrate * ((Admitted - Snow) / max(SubstrateSum, 0.0001)), Snow);
"""


def build_contact_weights(mat, raw, natural_snow):
    import unreal

    mel = unreal.MaterialEditingLibrary
    node = mel.create_material_expression(mat, unreal.MaterialExpressionCustom, 2400, 1050)
    node.set_editor_property("description", "Conserved volcanic substrate and snow weights")
    node.set_editor_property("output_type", unreal.CustomMaterialOutputType.CMOT_FLOAT4)
    sources = dict(raw, NaturalSnow=natural_snow)
    inputs = []
    for name in sources:
        field = unreal.CustomInput()
        field.set_editor_property("input_name", name)
        inputs.append(field)
    node.set_editor_property("inputs", inputs)
    node.set_editor_property("code", WEIGHTS_HLSL)
    for name, source in sources.items():
        if not mel.connect_material_expressions(source, "", node, name):
            raise RuntimeError("failed to connect volcanic contact " + name)
    channels = []
    for index in range(4):
        channel = mel.create_material_expression(
            mat, unreal.MaterialExpressionComponentMask, 2540, 1050 + 60 * index)
        for ordinal, name in enumerate(("r", "g", "b", "a")):
            channel.set_editor_property(name, ordinal == index)
        mel.connect_material_expressions(node, "", channel, "")
        channels.append(channel)
    return channels


def blend_contact_surface(mat, original, surfaces, masks, description, y):
    """Use the same four weights for colour, normal and packed surface channels."""
    import unreal

    mel = unreal.MaterialEditingLibrary
    node = mel.create_material_expression(mat, unreal.MaterialExpressionCustom, 3600, y)
    node.set_editor_property("description", description)
    node.set_editor_property("output_type", unreal.CustomMaterialOutputType.CMOT_FLOAT3)
    sources = [("Original", original)]
    sources += [("Surface" + str(i), source) for i, source in enumerate(surfaces)]
    sources += [("Weight" + str(i), source) for i, source in enumerate(masks)]
    inputs = []
    for name, _ in sources:
        field = unreal.CustomInput()
        field.set_editor_property("input_name", name)
        inputs.append(field)
    node.set_editor_property("inputs", inputs)
    node.set_editor_property("code", """
float4 W = saturate(float4(Weight0, Weight1, Weight2, Weight3));
return Original * saturate(1.0 - dot(W, 1.0)) +
    Surface0 * W.x + Surface1 * W.y + Surface2 * W.z + Surface3 * W.w;
""")
    for name, source in sources:
        if not mel.connect_material_expressions(source, "", node, name):
            raise RuntimeError("failed to connect volcanic surface " + name)
    return node
