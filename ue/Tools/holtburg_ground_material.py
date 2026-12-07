"""Holtburg ground expression: generated town wear and the soil bed beneath the paving.

The physical paving meshes carry the road stones and the terrain textures carry the
ground, so the promoted expression no longer includes the procedural cobble field
or the turf, hillside and contact studies.
"""
from holtburg_authored import authored_shader

import unreal


def wear_input(mat, expr, absolute_xy):
    """Linear ACBW four-tap footprint, identical to the offline planting sampler."""
    mel = unreal.MaterialEditingLibrary
    texture = expr(mat, unreal.MaterialExpressionTextureObjectParameter, 1600, 1780)
    texture.set_editor_property('parameter_name', 'TownWear')
    texture.set_editor_property('texture', unreal.load_asset('/Engine/EngineResources/Black'))
    texture.set_editor_property('sampler_type', unreal.MaterialSamplerType.SAMPLERTYPE_LINEAR_COLOR)
    scale = expr(mat, unreal.MaterialExpressionVectorParameter, 1600, 1900)
    scale.set_editor_property('parameter_name', 'TownWearScale')
    offset = expr(mat, unreal.MaterialExpressionVectorParameter, 1600, 2020)
    offset.set_editor_property('parameter_name', 'TownWearOffset')
    strength = expr(mat, unreal.MaterialExpressionScalarParameter, 1600, 2140)
    strength.set_editor_property('parameter_name', 'TownWearStrength')
    strength.set_editor_property('default_value', 0.0)
    sample = expr(mat, unreal.MaterialExpressionCustom, 1800, 1900)
    sample.set_editor_property('description', 'Generated town wear, linear 75 cm texels')
    sample.set_editor_property('output_type', unreal.CustomMaterialOutputType.CMOT_FLOAT1)
    bindings = {'TownWear': (texture, ''), 'Scale': (scale, ''),
                'Offset': (offset, ''), 'AbsXY': (absolute_xy, ''), 'Strength': (strength, '')}
    inputs = []
    for name in bindings:
        entry = unreal.CustomInput()
        entry.set_editor_property('input_name', name)
        inputs.append(entry)
    sample.set_editor_property('inputs', inputs)
    sample.set_editor_property('code', '''
float2 UV=AbsXY*Scale.xy+Offset.xy;
float H=.5/256.0;
return Strength*.25*(
    Texture2DSampleLevel(TownWear,TownWearSampler,UV+float2(-H,-H),0).r+
    Texture2DSampleLevel(TownWear,TownWearSampler,UV+float2(H,-H),0).r+
    Texture2DSampleLevel(TownWear,TownWearSampler,UV+float2(-H,H),0).r+
    Texture2DSampleLevel(TownWear,TownWearSampler,UV+float2(H,H),0).r);
''')
    for name, (node, pin) in bindings.items():
        if not mel.connect_material_expressions(node, pin, sample, name):
            raise RuntimeError(f'Town wear input failed: {name}')
    return sample


DESCRIPTION = "Holtburg town turf, wear and paving bed"
INPUTS = ("AbsXY", "RoadWeight", "Original", "RoadCoverage", "Strength", "PhysicalRoads", "GeneratedWear",
          "BaseType", "OverType", "OverWeight", "VolcanicActive", "TurfArray", "TurfScale",
          "TurfMacroScale", "TurfStrength", "TurfEarth", "TurfWarmth")
# Live dials (surfaces revision 18): the streamer sets these on every terrain instance from the
# ac.turf.* console variables; the neutral defaults reproduce revision 17 exactly.
TURF_DIALS = (("TurfStrength", "HoltburgTurfStrength", 1.0),
              ("TurfEarth", "HoltburgTurfEarth", 1.0),
              ("TurfWarmth", "HoltburgTurfWarmth", 0.0))
# The neutral one-slice array every runtime build carries; a stand-in until a turf set is promoted.
TURF_ARRAY_FALLBACK = '/Game/Mattekar/RuntimeContent/T_AcTerrainArrayDefault.T_AcTerrainArrayDefault'


def turf_inputs(mat, expr, turf):
    """The authored town-turf array and its world scales as node inputs.

    The four maps travel as one linear Texture2DArray (base color, normal, surface, macro):
    the terrain base pass is at the D3D12 limit of 64 shader resources, so the set costs one
    slot. Without a promoted set (turf None) the array is the neutral default and TurfScale is
    zero, which disables the turf branch: the terrain keeps its own textures.
    """
    bindings = {}
    texture = expr(mat, unreal.MaterialExpressionTextureObjectParameter, 1600, 2300)
    texture.set_editor_property('parameter_name', 'TurfArray')
    asset = unreal.load_asset(turf['array']) if turf else None
    texture.set_editor_property('texture', asset or unreal.load_asset(TURF_ARRAY_FALLBACK))
    texture.set_editor_property('sampler_type', unreal.MaterialSamplerType.SAMPLERTYPE_LINEAR_COLOR)
    bindings['TurfArray'] = (texture, '')
    scale = expr(mat, unreal.MaterialExpressionScalarParameter, 1600, 2800)
    scale.set_editor_property('parameter_name', 'HoltburgTurfScale')
    scale.set_editor_property('default_value',
                              1.0 / (float(turf['tile_scale_m']) * 100.0) if turf else 0.0)
    bindings['TurfScale'] = (scale, '')
    macro_scale = expr(mat, unreal.MaterialExpressionScalarParameter, 1600, 2900)
    macro_scale.set_editor_property('parameter_name', 'HoltburgTurfMacroScale')
    macro_scale.set_editor_property('default_value',
                                    1.0 / (float(turf['macro_scale_m']) * 100.0) if turf else 0.0)
    bindings['TurfMacroScale'] = (macro_scale, '')
    for index, (input_name, parameter_name, default) in enumerate(TURF_DIALS):
        dial = expr(mat, unreal.MaterialExpressionScalarParameter, 1600, 3000 + 100 * index)
        dial.set_editor_property('parameter_name', parameter_name)
        dial.set_editor_property('default_value', default)
        bindings[input_name] = (dial, '')
    return bindings


def ground_code():
    """The promoted expression body, shared by the importer and the focused refreshes."""
    part1 = authored_shader('ground_material-01')
    anchor = "float Grass=lerp(G.grass(BaseType),G.grass(OverType),saturate(OverWeight));"
    if anchor not in part1:
        raise RuntimeError("Holtburg ground_material-01 Grass anchor missing")
    # Inside an active volcanic ground envelope, SemiBarrenRock (14) is soot-darkened
    # volcanic transition rock owned by build_volcanic_ground, not temperate turf (#7327).
    suppress = (
        anchor + "\n"
        "float VolcanicRock14=lerp(round(BaseType)==14 ? 1.0 : 0.0,"
        "round(OverType)==14 ? 1.0 : 0.0,saturate(OverWeight));\n"
        "Grass=saturate(Grass-VolcanicRock14*saturate(VolcanicActive));"
    )
    return part1.replace(anchor, suppress, 1) + authored_shader('ground_material-02')


def find_node(material):
    """The one Holtburg ground expression in a saved terrain material."""
    nodes = [e for e in unreal.ObjectIterator(unreal.MaterialExpressionCustom)
             if e.get_outer() == material and e.get_editor_property('description').startswith('Holtburg')]
    if len(nodes) != 1:
        raise RuntimeError(f'Expected one Holtburg ground expression, found {len(nodes)}')
    return nodes[0]


def refresh_node(material, node):
    """Retarget a saved node to the promoted expression: description, code and exactly the
    inputs the code reads, keeping the sources already wired to those inputs."""
    mel = unreal.MaterialEditingLibrary
    names = [str(name) for name in mel.get_material_expression_input_names(node)]
    wired = mel.get_inputs_for_material_expression(material, node)
    sources = {}
    for name, source in zip(names, wired):
        if name in INPUTS and source:
            # Returns the connected output pin name, empty for the default output.
            output = mel.get_input_node_output_name_for_material_expression(node, source) or ''
            sources[name] = (source, str(output))
    if 'VolcanicActive' not in sources:
        zero = mel.create_material_expression(material, unreal.MaterialExpressionConstant, 1800, 1440)
        zero.set_editor_property('r', 0.0)
        sources['VolcanicActive'] = (zero, '')
    missing = [name for name in INPUTS if name not in sources]
    if missing:
        raise RuntimeError(f'Holtburg ground inputs not wired on the saved node: {missing}')
    node.set_editor_property('description', DESCRIPTION)
    inputs = []
    for name in INPUTS:
        entry = unreal.CustomInput()
        entry.set_editor_property('input_name', name)
        inputs.append(entry)
    node.set_editor_property('inputs', inputs)
    node.set_editor_property('code', ground_code())
    for name in INPUTS:
        source, output = sources[name]
        if not mel.connect_material_expressions(source, output, node, name):
            raise RuntimeError(f'Holtburg input reconnect failed: {name}')
    return node


def build(mat, expr, absolute_xy, road_weight, road_coverage, original_color,
          base_type, over_type, over_weight, turf=None, volcanic_active=None):
    mel = unreal.MaterialEditingLibrary
    strength = expr(mat, unreal.MaterialExpressionScalarParameter, 1800, 1600)
    strength.set_editor_property("parameter_name", "HoltburgGroundStrength")
    strength.set_editor_property("default_value", 0.0)
    physical = expr(mat, unreal.MaterialExpressionScalarParameter, 1800, 1520)
    physical.set_editor_property("parameter_name", "HoltburgPhysicalRoads")
    physical.set_editor_property("default_value", 0.0)
    if volcanic_active is None:
        volcanic_active = expr(mat, unreal.MaterialExpressionConstant, 1800, 1440)
        volcanic_active.set_editor_property("r", 0.0)
    node = expr(mat, unreal.MaterialExpressionCustom, 2000, 1600)
    node.set_editor_property("description", DESCRIPTION)
    node.set_editor_property("output_type", unreal.CustomMaterialOutputType.CMOT_FLOAT3)
    bindings = {
        "AbsXY": (absolute_xy, ""),
        "RoadWeight": (road_weight, ""), "Original": (original_color, ""),
        "RoadCoverage": (road_coverage, ""),
        "Strength": (strength, ""),
        "PhysicalRoads": (physical, ""),
        "GeneratedWear": (wear_input(mat, expr, absolute_xy), ""),
        "BaseType": (base_type, ""),
        "OverType": (over_type, ""),
        "OverWeight": (over_weight, ""),
        "VolcanicActive": (volcanic_active, ""),
    }
    bindings.update(turf_inputs(mat, expr, turf))
    assert tuple(bindings) == INPUTS
    inputs = []
    for name in INPUTS:
        entry = unreal.CustomInput()
        entry.set_editor_property("input_name", name)
        inputs.append(entry)
    node.set_editor_property("inputs", inputs)
    outputs = []
    for name, kind in (("TownNormal", unreal.CustomMaterialOutputType.CMOT_FLOAT3),
                       ("TownRoughness", unreal.CustomMaterialOutputType.CMOT_FLOAT1),
                       ("TownMask", unreal.CustomMaterialOutputType.CMOT_FLOAT1),
                       ("CommonNormalMask", unreal.CustomMaterialOutputType.CMOT_FLOAT1)):
        entry = unreal.CustomOutput()
        entry.set_editor_property("output_name", name)
        entry.set_editor_property("output_type", kind)
        outputs.append(entry)
    node.set_editor_property("additional_outputs", outputs)
    node.set_editor_property("code", ground_code())
    for name, (source, pin) in bindings.items():
        if not mel.connect_material_expressions(source, pin, node, name):
            raise RuntimeError(f"Holtburg input failed: {name}")
    return node


def roughness(mat, expr, original, town):
    node = expr(mat, unreal.MaterialExpressionLinearInterpolate, 1220, 1660)
    mel = unreal.MaterialEditingLibrary
    mel.connect_material_expressions(original, "", node, "A")
    mel.connect_material_expressions(town, "TownRoughness", node, "B")
    mel.connect_material_expressions(town, "TownMask", node, "Alpha")
    return node


def normal(mat, expr, original, town, snow=None):
    mel = unreal.MaterialEditingLibrary
    node = expr(mat, unreal.MaterialExpressionCustom, 1840, 1720)
    node.set_editor_property("output_type", unreal.CustomMaterialOutputType.CMOT_FLOAT3)
    bindings = {"Original": (original, ""), "Town": (town, "TownNormal"),
                "Common": (town, "CommonNormalMask")}
    if snow is None:
        snow = expr(mat, unreal.MaterialExpressionConstant, 1700, 1820)
    bindings["Snow"] = (snow, "")
    inputs = []
    for name in bindings:
        entry = unreal.CustomInput()
        entry.set_editor_property("input_name", name)
        inputs.append(entry)
    node.set_editor_property("inputs", inputs)
    node.set_editor_property("code", "float Dry=1-saturate(Snow*4.55); float3 Base=lerp(Original,float3(0,0,1),saturate(Common)*Dry); return normalize(Base + (Town-float3(0,0,1))*Dry);")
    for name, (source, pin) in bindings.items():
        mel.connect_material_expressions(source, pin, node, name)
    return node
