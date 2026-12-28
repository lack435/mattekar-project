"""Make the volcanic ground do only the work that shows (#9777).

The four authored surfaces each took seven triplanar reads, 21 texture samples, on every pixel of
every land block with volcanic ground nearby. One node per surface now reads all of them together,
and only the planes and the turned copy that have a share of the picture. Code that a zero weight
multiplies away leaves early. The picture stays the same up to float rounding.

apply() runs at the end of a fresh terrain build and on every saved master
(refresh_volcanic_read.py); running it again only refreshes the code.
"""
import unreal

from material_graph_edit import quiet
from volcanic_contact_blend import SNOW_EDGE_HLSL

EDIT = unreal.MaterialEditingLibrary
KIND = unreal.CustomMaterialOutputType
CHANNELS = "xyzw"
SURFACES = ("VolcanicObsidian", "VolcanicLava", "VolcanicAsh", "VolcanicCalderaSnow")
READ_SUFFIX = " combined read"
SAMPLE_SUFFIX = " fixed-plane sample blend"
CONTACTS = "Conserved volcanic substrate and snow weights"
WEIGHTS = "Wall rock exposure conserves snow and ash coverage"
SNOW_GATHER = "Shared volcanic snow contact coverage"
WALL_FIELD = "Bounded north-wall fracture field"
OBSIDIAN_SELECT = "Foreground obsidian shorter tile selection"
LAVA_WARP = "Volcanic lava macro anti-grid UV warp"
LAVA_RELIEF = "Volcanic cooling-lava 3D crust displacement WPO"
# Off compiles the four surfaces out and keeps the rest of the picture inside a volcanic area.
SURFACE_SWITCH, SURFACE_INPUT = "VolcanicSurfacesEnabled", "SurfacesEnabled"
CALDERA = "Shared exposed caldera obsidian"
OUTPUTS = (("MkNormal", KIND.CMOT_FLOAT3), ("MkSurface", KIND.CMOT_FLOAT3), ("MkHeat", KIND.CMOT_FLOAT1),
           ("MkMacro", KIND.CMOT_FLOAT1), ("MkExposure", KIND.CMOT_FLOAT1))
GATE_BEGIN, GATE_END = "// Early exit (#9777)\n", "// End of the early exit\n"

# Used only through one contact weight: x obsidian, y lava, z ash, w snow. None takes a derivative.
BY_WEIGHT = {
    "Stationary irregular lava crust plates": ("y", "0"),
    "Clustered cooling-lava hot patches (VolcanicLava)": ("y", "0"),
    "World-space caldera snow firn patches and drift relief": ("w", "float4(0, 0, 1, 0)"),
    "Corner obsidian readable body": ("x", "0"),
    "Corner obsidian fracture normal": ("x", "float3(0, 0, 1)"),
    "Corner obsidian broader highlights": ("x", "0"),
    OBSIDIAN_SELECT: ("x", "0"),
}
BY_WEIGHT.update({f"World-space volcanic anti-tile selector ({surface})": (CHANNELS[index], "0")
                  for index, surface in enumerate(SURFACES)})
HEAT_GATE = "[branch] if (HeatMask <= 0.0) return 0;"
# Zero, or the input itself, follows from the node's own inputs.
BY_INPUT = {
    WEIGHTS: f"if ({SURFACE_INPUT} < 0.5) return 0;\n[branch] if (Obsidian + Lava + Ash + Snow <= 0.0) return 0;",
    "Sparse three-stage cooling-lava temperature emission": HEAT_GATE,
    "Convective molten magma currents and breathing hot patches": HEAT_GATE,
}
# Exits inside a node's own code: (node, text before which the line goes, line).
INNER = (
    (OBSIDIAN_SELECT, "struct CornerTileNoise",
     "[branch] if (length((ProjectedXY-float2(8293.3,-9577.5))/float2(18000,14000)) >= 1.0) return Original;"),
    ("Corner obsidian broader highlights", "struct CornerPolishNoise",
     "[branch] if (Corner <= 0.0) return Surface;"),
    (WEIGHTS, "// Snow bridges the buried margins",
     "[branch] if (CoverageNormalZ < 0) return float4(Obsidian+AshCut+SnowCut, Lava, Ash-AshCut, Snow-SnowCut);"),
    # Past the pixel footprint: a derivative cannot sit behind an exit.
    (CALDERA, "float3 geometric=normalize(SubstrateNormal);",
     "[branch] if (Weight <= 0.0) { MkOutNormal = float3(0, 0, 1); MkOutFinish = 0; MkOutReflectance = 0; return 0; }"),
)


def read_code(index):
    """One surface's whole texture read: colour, normal, packed surface and macro.

    Every branch around a read is taken by a pixel's whole 2x2 quad when any of its four pixels
    needs it, so the reads keep the implicit gradients, and the filtering, they have with no
    branch. Ray tracing has no quads, and reads mip zero.
    """
    i = index
    obs, lava, ash = i == 0, i == 1, i == 2
    c = """float4 Base = 0, Surf = 0, Macro = 0; float3 Normal = float3(0, 0, 1);
// Most ground shows only one or two of the four surfaces.
float Needed = SurfaceMasks.%s > 0.0 ? 1.0 : 0.0;
#if !USE_FORCE_TEXTURE_MIP
Needed = max(Needed, QuadReadAcrossX(Needed)); Needed = max(Needed, QuadReadAcrossY(Needed));
#endif
[branch] if (Needed > 0.0)
{
struct FRead
{
""" % CHANNELS[i]
    if obs:
        c += """    float Value(float2 P)
    {
        float2 I=floor(P), F=frac(P); F=F*F*(3.0-2.0*F);
        float4 H=frac(sin(float4(dot(I,float2(127.1,311.7)),dot(I+float2(1,0),float2(127.1,311.7)),
            dot(I+float2(0,1),float2(127.1,311.7)),dot(I+float2(1,1),float2(127.1,311.7))))*43758.5453);
        return lerp(lerp(H.x,H.y,F.x),lerp(H.z,H.w,F.x),F.y);
    }
"""
    c += """    void Plane(Texture2DArray C, Texture2DArray N, Texture2DArray S, SamplerState Smp, float2 UV, bool bAlt, float Corner,
        inout float4 Base, inout float4 Surf, out float3 T, float W)
    {
        if (bAlt) { UV *= 1.41; UV = float2(0.7880*UV.x - 0.6157*UV.y, 0.6157*UV.x + 0.7880*UV.y) + float2(0.271, 0.419); }
"""
    if obs:
        c += "        [branch] if (Corner > 0.0) UV += (float2(Value(UV*0.73+float2(3.7,8.1)), Value(UV*0.73+float2(-11.4,2.6)))-0.5)*(0.9*Corner);\n"
    c += f"""        Base += Texture2DArraySample(C, Smp, float3(UV, {i}.0)) * W;
        Surf += Texture2DArraySample(S, Smp, float3(UV, {i}.0)) * W;
        T = UnpackNormalMap(Texture2DArraySample(N, Smp, float3(UV, {i % 2}.0))).xyz;
"""
    if lava:
        c += f"        T = normalize(float3(T.xy + UnpackNormalMap(Texture2DArraySample(N, Smp, float3(UV * 4.0, {i % 2}.0))).xy * 0.45, T.z));\n"
    c += """        if (bAlt) { T.xy = float2(0.7880*T.x + 0.6157*T.y, -0.6157*T.x + 0.7880*T.y); }
    }
};
FRead Read; SamplerState Smp = View.MaterialTextureBilinearWrapedSampler;
float3 P = WSDemote(WSSubtract(LWCAbsoluteWorld, WSPromote(float3(CenterCm.xy, 0.0))));
float3 N = normalize(WorldNormal), W = pow(abs(normalize(ProjectionNormal)), 4.0);
W /= max(W.x + W.y + W.z, 0.0001);
float Strength = saturate(WallWeight), Corner = 0.0;
"""
    if obs:
        c += "Corner = 1.0-smoothstep(0.65,1.0,length((P.xy-float2(8293.3,-9577.5))/float2(18000,14000)));\nStrength = lerp(Strength, 1.0, Corner);\n"
    if ash:
        c += "Strength = max(Strength, 1.0 - smoothstep(0.76, 0.94, abs(N.z)));\n"
    c += f"""W.xy *= Strength; W.z = 1.0 - W.x - W.y;
// x: a side plane shows, y: the first read shows, z: the turned read shows, for any pixel of the quad.
float3 Want = float3(W.x + W.y > 0.0, TileSelect < 1.0, TileSelect > 0.0);
#if !USE_FORCE_TEXTURE_MIP
Want = max(Want, QuadReadAcrossX(Want)); Want = max(Want, QuadReadAcrossY(Want));
#endif
float2 Ground = {'WarpedXY' if lava else 'P.xy'};
float4 B0 = 0, B1 = 0, S0 = 0, S1 = 0; float3 T0 = float3(0,0,1), T1 = float3(0,0,1);
"""
    for a in (0, 1):
        alt = "true" if a else "false"
        def plane(uv, w):
            return f"Read.Plane(TexColor, TexNormal, TexSurface, Smp, {uv} * Scale, {alt}, Corner, B{a}, S{a}, D, {w});"
        c += f"""[branch] if (Want.{'yz'[a]} > 0.0)
{{
    float3 D; {plane('Ground', 'W.z')}
    float3 World = normalize(float3(D.xy + N.xy, D.z*N.z)) * W.z;
    [branch] if (Want.x > 0.0)
    {{
        {plane('P.yz', 'W.x')}
        World += normalize(float3(D.z*N.x, D.x + N.y, D.y + N.z)) * W.x;
        {plane('P.xz', 'W.y')}
        World += normalize(float3(D.x + N.x, D.z*N.y, D.y + N.z)) * W.y;
    }}
    T{a} = normalize(TransformWorldVectorToTangent(Parameters.TangentToWorld, normalize(World)));
}}
"""
    c += f"""Base = lerp(B0, B1, TileSelect); Surf = lerp(S0, S1, TileSelect); Normal = lerp(T0, T1, TileSelect);
Macro = Texture2DArraySample(TexSurface, Smp, float3(P.xy * MacroScale, {i + 4}.0)) * W.z;
[branch] if (Want.x > 0.0)
{{
    Macro += Texture2DArraySample(TexSurface, Smp, float3(P.yz * MacroScale, {i + 4}.0)) * W.x
        + Texture2DArraySample(TexSurface, Smp, float3(P.xz * MacroScale, {i + 4}.0)) * W.y;
}}
}}
MkNormal = Normal; MkSurface = Surf.rgb; MkHeat = Surf.a; MkMacro = Macro.g; MkExposure = Macro.b; return Base.rgb;"""
    return c


def _connect(source, pin, node, name):
    if not EDIT.connect_material_expressions(source, pin, node, name):
        raise RuntimeError(f"volcanic combined read: cannot connect {node.get_name()}.{name}")


def _pins(material, node):
    names = [str(name) for name in EDIT.get_material_expression_input_names(node)]
    return dict(zip(names, EDIT.get_inputs_for_material_expression(material, node)))


def _custom_pin(name):
    pin = unreal.CustomInput()
    quiet(pin, "input_name", name)
    return pin


def _bind(material, node, sources):
    """Connect each named pin, adding the ones a saved node does not have yet."""
    present = _pins(material, node)
    fresh = [_custom_pin(name) for name in sources if name not in present]
    if fresh:
        node.set_editor_property("inputs", [*node.get_editor_property("inputs"), *fresh])
    for name, source in sources.items():
        _connect(source, "", node, name)


def _gate(node, line, code=None):
    if code is None:
        code = str(node.get_editor_property("code"))
        if code.startswith(GATE_BEGIN):
            code = code.split(GATE_END, 1)[1]
    quiet(node, "code", GATE_BEGIN + line + "\n" + GATE_END + code)


def _surface_switch(material, expressions):
    """The static switch as a 1 or 0 that the layer's weights and its lava relief both read."""
    for node in expressions:
        if (isinstance(node, unreal.MaterialExpressionStaticSwitchParameter)
                and str(node.get_editor_property("parameter_name")) == SURFACE_SWITCH):
            return node
    switch = EDIT.create_material_expression(material, unreal.MaterialExpressionStaticSwitchParameter, 2400, 1960)
    quiet(switch, "parameter_name", SURFACE_SWITCH)
    quiet(switch, "default_value", True)
    for pin, value in (("True", 1.0), ("False", 0.0)):
        constant = EDIT.create_material_expression(material, unreal.MaterialExpressionConstant, 2280, 1960)
        quiet(constant, "r", value)
        _connect(constant, "", switch, pin)
    return switch


def _build_read(material, index, one, consumers):
    """The combined node of one surface, in place of its seven sample nodes and their mixes."""
    surface = SURFACES[index]

    def sample(role):
        return one(surface + role + SAMPLE_SUFFIX)

    color = _pins(material, sample("BaseColor"))
    select = one(OBSIDIAN_SELECT if index == 0 else f"World-space volcanic anti-tile selector ({surface})")
    sources = {
        "TexColor": color["TexArr"],
        "TexNormal": _pins(material, sample("Normal"))["TexArr"],
        "TexSurface": _pins(material, sample("Surface"))["TexArr"],
        "Scale": _pins(material, one(surface + "BaseColor fixed yz projection"))["Scale"],
        "MacroScale": _pins(material, one(surface + "Macro fixed yz projection"))["Scale"],
        "SurfaceMasks": one(WEIGHTS), "TileSelect": select,
    }
    sources.update({name: color[name] for name in ("WorldNormal", "ProjectionNormal", "WallWeight", "AbsoluteWorld")})
    if index == 1:
        sources["WarpedXY"] = one(LAVA_WARP)
    node = EDIT.create_material_expression(material, unreal.MaterialExpressionCustom, 2060, -1320 + 700 * index)
    quiet(node, "description", surface + READ_SUFFIX)
    quiet(node, "output_type", KIND.CMOT_FLOAT3)
    quiet(node, "inputs", [_custom_pin(name) for name in (*sources, "CenterCm")])
    extra = []
    for name, kind in OUTPUTS:
        output = unreal.CustomOutput()
        output.set_editor_property("output_name", name)
        output.set_editor_property("output_type", kind)
        extra.append(output)
    node.set_editor_property("additional_outputs", extra)  # notified: the node builds its output pins on this
    for name, source in sources.items():
        _connect(source, "", node, name)
    _connect(color["CenterCm"], "RGB", node, "CenterCm")

    def move(old, output, wanted=lambda target: True):
        moved = 0
        for target, name in consumers(old):
            if wanted(target):
                _connect(node, output, target, name)
                moved += 1
        if not moved:
            raise RuntimeError(f"{material.get_name()}: nothing reads the old {surface} {output or 'colour'}")

    # Each detail role was a mix of a first and a turned read by the tile selector. The packed surface
    # has a second mix for the heat in its alpha, which a saved master keeps only where lava reads it.
    for role, output in (("BaseColor", ""), ("Normal", "MkNormal"), ("Surface", "MkSurface")):
        mixes = [target for target, name in consumers(sample(role)) if name == "A"]
        heat = [mix for mix in mixes if any(name == "Heat" for _, name in consumers(mix))]
        plain = [mix for mix in mixes if mix not in heat]
        if len(plain) != 1 or len(heat) > 1:
            raise RuntimeError(f"{material.get_name()}: unexpected mixes of {surface}{role}: {len(plain)}, {len(heat)}")
        move(plain[0], output)
        for mix in heat:
            move(mix, "MkHeat")
    macro = sample("Macro")
    scaled = [target for target, _ in consumers(macro) if isinstance(target, unreal.MaterialExpressionMultiply)]
    if len(scaled) != 1:
        raise RuntimeError(f"{material.get_name()}: expected one macro shade of {surface}, found {len(scaled)}")
    move(macro, "MkMacro", lambda target: target == scaled[0])
    if any(target != scaled[0] for target, _ in consumers(macro)):
        move(macro, "MkExposure", lambda target: target != scaled[0])
    return node


def apply(material):
    """Rewrite the volcanic layer of `material`, a fresh terrain build or a saved master."""
    nodes, links = {}, {}
    expressions = list(EDIT.get_material_expressions(material))
    for node in expressions:
        if isinstance(node, unreal.MaterialExpressionCustom):
            nodes.setdefault(str(node.get_editor_property("description") or ""), []).append(node)
        for name, source in _pins(material, node).items():
            if source:
                links.setdefault(source.get_path_name(), []).append((node, name))

    def one(description):
        found = nodes.get(description, [])
        if len(found) != 1:
            raise RuntimeError(f"{material.get_name()}: expected one '{description}', found {len(found)}")
        return found[0]

    def consumers(node):
        return links.get(node.get_path_name(), [])

    for index, surface in enumerate(SURFACES):
        if surface + READ_SUFFIX not in nodes:
            nodes[surface + READ_SUFFIX] = [_build_read(material, index, one, consumers)]
        quiet(one(surface + READ_SUFFIX), "code", read_code(index))

    weights, contacts = one(WEIGHTS), _pins(material, one(CONTACTS))
    # Zero source weights stay zero whatever the neighbours hold, so the 7x7 gather has nothing to add.
    gather = one(SNOW_GATHER)
    _bind(material, gather, {name: contacts[name] for name in ("Obsidian", "Transition", "Lava", "Ash")})
    _gate(gather, "[branch] if (Obsidian + Transition + Lava + Ash + RawSnow <= 0.0) return 0;", SNOW_EDGE_HLSL)
    for description, (channel, value) in BY_WEIGHT.items():
        node = one(description)
        _bind(material, node, {"SurfaceMasks": weights})
        _gate(node, f"[branch] if (SurfaceMasks.{channel} <= 0.0) return {value};")
    switch = _surface_switch(material, expressions)
    for description in (WEIGHTS, LAVA_RELIEF):
        _bind(material, one(description), {SURFACE_INPUT: switch})
    _gate(one(LAVA_RELIEF), f"if ({SURFACE_INPUT} < 0.5) return 0;")
    for description, line in BY_INPUT.items():
        _gate(one(description), line)
    for description, anchor, line in INNER:
        if description == CALDERA and CALDERA not in nodes:
            continue  # the obsidian plains art composes it after the volcanic layer
        node = one(description)
        code = str(node.get_editor_property("code"))
        if line in code:
            continue
        if code.count(anchor) != 1:
            raise RuntimeError(f"{material.get_name()}: cannot find '{anchor}' in '{description}'")
        after = description == CALDERA
        quiet(node, "code", code.replace(anchor, f"{anchor}\n{line}" if after else f"{line}\n{anchor}"))
    field = one(WALL_FIELD)
    quiet(field, "code", str(field.get_editor_property("code")).replace(
        "\nif (Gate <= 0.0001) return 0;", "\n[branch] if (Gate <= 0.0001) return 0;"))
    EDIT.delete_unused_expressions(material)
