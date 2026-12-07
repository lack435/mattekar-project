"""Shared ADR 0016 P3 material-graph helpers for non-terrain lit surfaces."""

import functools

import unreal

from material_graph_edit import batch, quiet
import precision_field


def _batched(build):
    """Run a public helper inside batch(mat): its edits keep their notifies, but the material
    compiles once when the outermost batch ends instead of after every edit (#2547). A caller
    that batches its whole build compiles once in total."""
    @functools.wraps(build)
    def run(mat, *args, **kwargs):
        with batch(mat):
            return build(mat, *args, **kwargs)
    return run


def _expr(mat, cls, x, y):
    return unreal.MaterialEditingLibrary.create_material_expression(mat, cls, x, y)


def _const(mat, value, x, y):
    node = _expr(mat, unreal.MaterialExpressionConstant, x, y)
    node.set_editor_property("r", value)
    return node


def pinned(mat, node, pin):
    """A node whose first output is node's output pin: node itself for its first output, else a
    reroute carrying exactly that pin. Composers connect their sources through '', which on a
    multi-output node (a Custom's named SurfaceRoughness, SurfaceNormal) is its first output (#3377)."""
    if node is None or not pin:
        return node
    reroute = _expr(mat, unreal.MaterialExpressionReroute,
                    node.get_editor_property("material_expression_editor_x") + 160,
                    node.get_editor_property("material_expression_editor_y"))
    if not unreal.MaterialEditingLibrary.connect_material_expressions(node, pin, reroute, ""):
        raise RuntimeError("Cannot carry material output pin " + pin)
    return reroute


def property_source(mat, prop):
    """The node and pin a material property reads, as one node to connect through '' (pinned)."""
    mel = unreal.MaterialEditingLibrary
    return pinned(mat, mel.get_material_property_input_node(mat, prop),
                  mel.get_material_property_input_node_output_name(mat, prop))


def _static_switch(mat, name, enabled, disabled, x, y, default=True):
    """Create one authored tier gate. Only curated MICs override these parameters."""
    node = _expr(mat, unreal.MaterialExpressionStaticSwitchParameter, x, y)
    node.set_editor_property("parameter_name", name)
    node.set_editor_property("default_value", default)
    unreal.MaterialEditingLibrary.connect_material_expressions(enabled, "", node, "True")
    unreal.MaterialEditingLibrary.connect_material_expressions(disabled, "", node, "False")
    return node


# Hard 0/1 golden-ratio temporal dither. The engine DitherTemporalAA function is banned
# (ADR 0041 "Traps"): it emits NaN at a constant-zero threshold and clip() keeps NaN, so a
# fully faded surface would leave leaked speckles instead of vanishing. This returns exactly 0 when
# Coverage is 0 (the pixel dies) and otherwise passes stochastically per pixel per frame -- the
# per-frame Weyl (golden-ratio) sequence has running mean = Coverage, so TSR converges to a true fade.
AC_DISSOLVE_DITHER_HLSL = (
    "float Base = InterleavedGradientNoise(Parameters.SvPosition.xy, 0.0);\n"
    "float R = frac(Base + 0.61803398875 * (float)(View.StateFrameIndex % 64u));\n"
    "return Coverage > R ? 1.0 : 0.0;"
)


# The flip decision reads the rasterized triangle's own plane (G, from screen-space derivatives of
# its camera-relative position, oriented toward the camera), never the normal being flipped.
# Deciding with sign(dot(N, CameraVector)) directly broke smoothed normals: AC shares a vertex
# between a floor and the walls it meets and averages its normal, so a flat floor's interpolated
# normal leans up to ~50 degrees toward the walls. Wherever that lean pointed away from the camera
# further than the view angle, the old rule flipped the normal INTO the floor, and the unlit patch
# was a hard-edged ellipse that moved with the camera (measured live: floor (-0.52, 0.44, 0.73)
# written as its exact negation inside the patch). Against the triangle's plane the smoothed
# normal flips only when it is on the other side of the surface the camera actually sees -- the
# #1425 shared-wall case -- and otherwise keeps its authored lean. Where derivatives do not exist
# (G degenerate), S falls back to the camera vector, i.e. the previous rule.
VISIBLE_SIDE_NORMAL_HLSL = (
    "float3 W = normalize(N);\n"
    "float3 G = cross(DX, DY);\n"
    "float3 S = dot(G, G) > 1e-12 ? G * (dot(G, C) < 0.0 ? -1.0 : 1.0) : C;\n"
    "return W * (dot(W, S) < 0.0 ? -1.0 : 1.0);"
)


@_batched
def visible_side_normal(mat, world_normal, x, y):
    """Custom node: the world-space `world_normal` flipped onto the side of the triangle the camera
    sees. Returns the node; the caller connects it to MP_NORMAL (tangent-space normals off).

    World-space, not a tangent-space (0, 0, sign): on GPU-skinned meshes with inverted winding the
    VertexNormalWS node and the tangent basis disagree by exactly the flip being corrected, and the
    tangent-space form left statues and golems 90-99% facing away (measured with
    ac.ActorNormalProbe). Explicit selects, not MaterialExpressionSign: sign(0) at an exactly
    grazing pixel would zero the normal. DDX/DDY nodes rather than raw ddx() in the HLSL, so a
    context without derivatives compiles to the camera-vector fallback instead of failing."""
    mel = unreal.MaterialEditingLibrary
    position = _expr(mat, unreal.MaterialExpressionWorldPosition, x - 560, y + 200)
    # Camera-relative keeps the per-pixel derivative precise at large-world coordinates. No
    # offsets: the side is deliberately tested against the pre-WPO triangle plane. That assumes
    # WPO never inverts a surface relative to the camera -- true of the one WPO user here (the
    # Holtburg building master's small relief displacement along the vertex normal).
    position.set_editor_property(
        "world_position_shader_offset",
        unreal.WorldPositionIncludedOffsets.WPT_CAMERA_RELATIVE_NO_OFFSETS)
    dx = _expr(mat, unreal.MaterialExpressionDDX, x - 320, y + 180)
    dy = _expr(mat, unreal.MaterialExpressionDDY, x - 320, y + 260)
    mel.connect_material_expressions(position, "", dx, "")
    mel.connect_material_expressions(position, "", dy, "")
    camera = _expr(mat, unreal.MaterialExpressionCameraVectorWS, x - 320, y + 100)
    facing = _expr(mat, unreal.MaterialExpressionCustom, x, y)
    facing.set_editor_property("description", "AcVisibleSideNormal")
    facing.set_editor_property("output_type", unreal.CustomMaterialOutputType.CMOT_FLOAT3)
    inputs = []
    for input_name in ("N", "C", "DX", "DY"):
        item = unreal.CustomInput()
        item.set_editor_property("input_name", input_name)
        inputs.append(item)
    facing.set_editor_property("inputs", inputs)
    facing.set_editor_property("code", VISIBLE_SIDE_NORMAL_HLSL)
    for source, input_name in ((world_normal, "N"), (camera, "C"), (dx, "DX"), (dy, "DY")):
        if not mel.connect_material_expressions(source, "", facing, input_name):
            raise RuntimeError(f"could not connect AcVisibleSideNormal input {input_name}")
    return facing


@_batched
def apply_two_sided_normal(mat, x=6000, y=980):
    """Make the shading normal face the viewer on a two-sided master, whichever way the triangle
    is wound: Normal (world space) = N flipped onto the visible side (visible_side_normal).

    AC never enforced a winding convention (retail draws CULLMODE_NONE), so the rasterizer's
    front/back verdict -- TwoSidedSign -- is not a reliable guide to where a face's authored
    normal points. UE already flips the tangent-basis normal on back faces of a two-sided
    material; the earlier version of this helper multiplied by TwoSidedSign on top of that,
    which cancelled the engine flip and froze every face to its authored normal: lit correctly
    only from the room it was authored for (issue #1425). VertexNormalWS carries the engine
    flip, so the visible-side test is exactly the remaining correction. Uses the already-
    composed MP_NORMAL (tangent space, transformed to world here) when present; otherwise the
    vertex normal itself is the world-space starting point."""
    mel = unreal.MaterialEditingLibrary
    normal = mel.get_material_property_input_node(mat, unreal.MaterialProperty.MP_NORMAL)
    if normal is None:
        # No composed normal: the vertex normal itself is the world-space starting point.
        world_normal = _expr(mat, unreal.MaterialExpressionVertexNormalWS, x - 560, y - 60)
    else:
        # A composed (tangent-space) normal: bring it to world space first. The output below
        # is world-space, so the material stops declaring tangent-space normals.
        world_normal = _expr(mat, unreal.MaterialExpressionTransform, x - 560, y - 60)
        world_normal.set_editor_property(
            "transform_source_type", unreal.MaterialVectorCoordTransformSource.TRANSFORMSOURCE_TANGENT)
        world_normal.set_editor_property(
            "transform_type", unreal.MaterialVectorCoordTransform.TRANSFORM_WORLD)
        mel.connect_material_expressions(normal, "", world_normal, "")
    facing = visible_side_normal(mat, world_normal, x, y)
    mel.connect_material_property(facing, "", unreal.MaterialProperty.MP_NORMAL)
    # A material-level edit compiles even inside a batch; the batch's compile picks it up.
    quiet(mat, "tangent_space_normal", False)


@_batched
def build_dissolve_dither(mat, coverage, x=760, y=-140):
    """Custom node mapping a Coverage float in [0,1] to a NaN-safe hard 0/1 temporal-dither mask,
    for MP_OPACITY_MASK on a masked dissolve material. `coverage` is the source expression."""
    node = _expr(mat, unreal.MaterialExpressionCustom, x, y)
    node.set_editor_property("description", "AcDissolve temporal dither (NaN-safe)")
    node.set_editor_property("output_type", unreal.CustomMaterialOutputType.CMOT_FLOAT1)
    coverage_input = unreal.CustomInput()
    coverage_input.set_editor_property("input_name", "Coverage")
    node.set_editor_property("inputs", [coverage_input])
    node.set_editor_property("code", AC_DISSOLVE_DITHER_HLSL)
    if not unreal.MaterialEditingLibrary.connect_material_expressions(coverage, "", node, "Coverage"):
        raise RuntimeError("failed to connect AcDissolve dither coverage")
    return node


@_batched
def build_sky_open(mat, world_mpc_obj, coverage_default_obj, x=-900, y=500,
                   world_xy_offset=None, sample_enable=None, surface_height_bias_m=0.0):
    """Return per-pixel sky exposure from the current landblock wrapper's ACCV v3 binding.

    R/G are the lower independent roof SDF/height and B/A are the upper pair. The custom expression
    selects the lowest covering roof above the shaded point. world_xy_offset optionally samples the
    same surface height at an offset XY position for the exterior-wall rain probe. Runtime validates
    the complete v3 world and fails response dry before this graph; a missing sparse record in that
    valid world is open sky.
    surface_height_bias_m accommodates authored relief below the native roof proxy;
    zero preserves the ordinary surface test.
    """
    mel = unreal.MaterialEditingLibrary
    # Large-world graph math throughout: the coverage UV and height stay exact until sampled.
    absolute = precision_field.add_world_position_cm(
        lambda cls, ex, ey: _expr(mat, cls, ex, ey), world_mpc_obj, x + 180, y)

    absolute_xy = _expr(mat, unreal.MaterialExpressionComponentMask, x + 320, y)
    absolute_xy.set_editor_property("r", True); absolute_xy.set_editor_property("g", True)
    absolute_xy.set_editor_property("b", False); absolute_xy.set_editor_property("a", False)
    mel.connect_material_expressions(absolute, "", absolute_xy, "")
    scale = _expr(mat, unreal.MaterialExpressionVectorParameter, x + 180, y + 100)
    scale.set_editor_property("parameter_name", "CoverageScale")
    scale.set_editor_property("default_value", unreal.LinearColor(0.0, 0.0, 0.0, 0.0))
    offset = _expr(mat, unreal.MaterialExpressionVectorParameter, x + 180, y + 190)
    offset.set_editor_property("parameter_name", "CoverageOffset")
    offset.set_editor_property("default_value", unreal.LinearColor(0.0, 0.0, 0.0, 0.0))
    scale_xy = _expr(mat, unreal.MaterialExpressionComponentMask, x + 320, y + 100)
    scale_xy.set_editor_property("r", True); scale_xy.set_editor_property("g", True)
    scale_xy.set_editor_property("b", False); scale_xy.set_editor_property("a", False)
    offset_xy = _expr(mat, unreal.MaterialExpressionComponentMask, x + 320, y + 190)
    offset_xy.set_editor_property("r", True); offset_xy.set_editor_property("g", True)
    offset_xy.set_editor_property("b", False); offset_xy.set_editor_property("a", False)
    mel.connect_material_expressions(scale, "", scale_xy, "")
    mel.connect_material_expressions(offset, "", offset_xy, "")
    coverage_xy = absolute_xy
    if world_xy_offset is not None:
        coverage_xy = _expr(mat, unreal.MaterialExpressionAdd, x + 440, y - 10)
        mel.connect_material_expressions(absolute_xy, "", coverage_xy, "A")
        mel.connect_material_expressions(world_xy_offset, "", coverage_xy, "B")
    uv_mul = _expr(mat, unreal.MaterialExpressionMultiply, x + 460, y + 70)
    mel.connect_material_expressions(coverage_xy, "", uv_mul, "A")
    mel.connect_material_expressions(scale_xy, "", uv_mul, "B")
    uv = _expr(mat, unreal.MaterialExpressionAdd, x + 600, y + 70)
    mel.connect_material_expressions(uv_mul, "", uv, "A")
    mel.connect_material_expressions(offset_xy, "", uv, "B")
    coverage_rgba = None
    coverage_texture = None
    if sample_enable is None:
        coverage = _expr(
            mat, unreal.MaterialExpressionTextureSampleParameter2D, x + 740, y + 70)
        coverage.set_editor_property("parameter_name", "Coverage")
        coverage.set_editor_property("texture", unreal.load_asset(coverage_default_obj))
        coverage.set_editor_property(
            "sampler_type", unreal.MaterialSamplerType.SAMPLERTYPE_LINEAR_COLOR)
        mel.connect_material_expressions(uv, "", coverage, "UVs")
        # A texture sample's unnamed output is RGB (float3). ACCV v3 stores the upper roof height in
        # alpha, so passing that default output to the custom node makes Layers.a an invalid swizzle.
        coverage_rgba = _expr(mat, unreal.MaterialExpressionAppendVector, x + 900, y + 70)
        mel.connect_material_expressions(coverage, "RGB", coverage_rgba, "A")
        mel.connect_material_expressions(coverage, "A", coverage_rgba, "B")
    else:
        # Keep the exterior-wall lookup inside a uniform custom-code branch. Moving wrappers set
        # Enable to zero, so their compiled path returns before issuing the second ACCV texture fetch.
        coverage_texture = _expr(
            mat, unreal.MaterialExpressionTextureObjectParameter, x + 740, y + 70)
        coverage_texture.set_editor_property("parameter_name", "Coverage")
        coverage_texture.set_editor_property("texture", unreal.load_asset(coverage_default_obj))

    roof_base = _expr(mat, unreal.MaterialExpressionScalarParameter, x + 740, y + 220)
    roof_base.set_editor_property("parameter_name", "CoverageRoofBaseM")
    roof_range = _expr(mat, unreal.MaterialExpressionScalarParameter, x + 740, y + 290)
    roof_range.set_editor_property("parameter_name", "CoverageRoofRangeM")
    roof_range.set_editor_property("default_value", 0.1)
    absolute_z = _expr(mat, unreal.MaterialExpressionComponentMask, x + 320, y - 80)
    absolute_z.set_editor_property("r", False); absolute_z.set_editor_property("g", False)
    absolute_z.set_editor_property("b", True); absolute_z.set_editor_property("a", False)
    mel.connect_material_expressions(absolute, "", absolute_z, "")
    surface_m = _expr(mat, unreal.MaterialExpressionDivide, x + 500, y - 80)
    mel.connect_material_expressions(absolute_z, "", surface_m, "A")
    mel.connect_material_expressions(_const(mat, 100.0, x + 360, y - 160), "", surface_m, "B")
    if surface_height_bias_m:
        biased = _expr(mat, unreal.MaterialExpressionAdd, x + 680, y - 80)
        mel.connect_material_expressions(surface_m, "", biased, "A")
        mel.connect_material_expressions(
            _const(mat, surface_height_bias_m, x + 500, y - 160), "", biased, "B")
        surface_m = biased
    has_height = _expr(mat, unreal.MaterialExpressionScalarParameter, x + 1340, y + 370)
    has_height.set_editor_property("parameter_name", "CoverageHasHeight")
    final = _expr(mat, unreal.MaterialExpressionCustom, x + 1120, y + 90)
    final.set_editor_property(
        "description", "ACCV v3 conditional outward wall probe"
        if sample_enable is not None else "ACCV v3 nearest covering roof")
    final.set_editor_property("output_type", unreal.CustomMaterialOutputType.CMOT_FLOAT1)
    custom_inputs = []
    input_names = ("CoverageTexture", "UV", "RoofBaseM", "RoofRangeM",
                   "SurfaceM", "HasHeight", "Enable") if sample_enable is not None else (
                       "Layers", "RoofBaseM", "RoofRangeM", "SurfaceM", "HasHeight")
    for input_name in input_names:
        custom_input = unreal.CustomInput()
        custom_input.set_editor_property("input_name", input_name)
        custom_inputs.append(custom_input)
    final.set_editor_property("inputs", custom_inputs)
    final.set_editor_property("code", """
if (Enable <= 0.001) return 0.0;
float4 Layers = Texture2DSample(CoverageTexture, CoverageTextureSampler, UV);
float LowerInside = smoothstep(0.35, 0.65, Layers.r);
float UpperInside = smoothstep(0.35, 0.65, Layers.b);
float LowerZ = RoofBaseM + Layers.g * RoofRangeM;
float UpperZ = RoofBaseM + Layers.a * RoofRangeM;
float LowerCovers = LowerInside * step(SurfaceM + 0.05, LowerZ);
float UpperCovers = UpperInside * step(SurfaceM + 0.05, UpperZ);
float Exposure = 1.0 - saturate(max(LowerCovers, UpperCovers));
return lerp(1.0, Exposure, saturate(HasHeight));
""" if sample_enable is not None else """
float LowerInside = smoothstep(0.35, 0.65, Layers.r);
float UpperInside = smoothstep(0.35, 0.65, Layers.b);
float LowerZ = RoofBaseM + Layers.g * RoofRangeM;
float UpperZ = RoofBaseM + Layers.a * RoofRangeM;
float LowerCovers = LowerInside * step(SurfaceM + 0.05, LowerZ);
float UpperCovers = UpperInside * step(SurfaceM + 0.05, UpperZ);
float Exposure = 1.0 - saturate(max(LowerCovers, UpperCovers));
return lerp(1.0, Exposure, saturate(HasHeight));
""")
    if sample_enable is not None:
        mel.connect_material_expressions(coverage_texture, "", final, "CoverageTexture")
        mel.connect_material_expressions(uv, "", final, "UV")
        mel.connect_material_expressions(sample_enable, "", final, "Enable")
    else:
        mel.connect_material_expressions(coverage_rgba, "", final, "Layers")
    mel.connect_material_expressions(roof_base, "", final, "RoofBaseM")
    mel.connect_material_expressions(roof_range, "", final, "RoofRangeM")
    mel.connect_material_expressions(surface_m, "", final, "SurfaceM")
    mel.connect_material_expressions(has_height, "", final, "HasHeight")
    return final


@_batched
def compose_wet_only(mat, base_color, base_pin, mf_obj, world_mpc_obj, coverage_default_obj,
                     x=-200, y=0, allow_snow=True, dry_roughness_source=None,
                     dry_specular_source=None, world_normal_source=None,
                     coverage_height_bias_m=0.0):
    """Compose the coverage-aware non-terrain damp and settled-snow response.

    Terrain keeps the richer MF_AcSurfaceWeather path. Live verification showed that function-call
    instances generated into the imported object parents compiled but did not consume the MPC at
    runtime, so object masters express the small wet-only stage directly: the same Wetness driver and
    coverage gate, with restrained object-specific darkening/gloss and no puddles. P5 layers the
    local SnowCover driver onto exposed upward-facing surfaces. Ordinary translucent world
    materials may opt out, while character dissolve twins opt in so proximity and teleport fades
    do not erase an already visible wet or snow response.
    The response preserves the dry material's broad roughness instead of replacing it with a smooth
    shell: a low roughness target made live roofs read as glass, while macro breakup read as mold.
    """
    mel = unreal.MaterialEditingLibrary
    mp = unreal.MaterialProperty
    # Every use below connects base_color through '': the tier-off branch dropped base_pin.
    base_color = pinned(mat, base_color, base_pin)
    base_pin = ""
    normal = world_normal_source or _expr(
        mat, unreal.MaterialExpressionVertexNormalWS, x - 420, y + 210)
    normal_z = _expr(mat, unreal.MaterialExpressionComponentMask, x - 260, y + 210)
    normal_z.set_editor_property("r", False); normal_z.set_editor_property("g", False)
    normal_z.set_editor_property("b", True); normal_z.set_editor_property("a", False)
    mel.connect_material_expressions(normal, "", normal_z, "")
    normal_xy = _expr(mat, unreal.MaterialExpressionComponentMask, x - 420, y + 300)
    normal_xy.set_editor_property("r", True); normal_xy.set_editor_property("g", True)
    normal_xy.set_editor_property("b", False); normal_xy.set_editor_property("a", False)
    mel.connect_material_expressions(normal, "", normal_xy, "")
    wall_probe_cm = _expr(mat, unreal.MaterialExpressionScalarParameter, x - 260, y + 380)
    wall_probe_cm.set_editor_property("parameter_name", "SurfaceWallRainProbeCm")
    wall_probe_cm.set_editor_property("default_value", 100.0)
    wall_probe_xy = _expr(mat, unreal.MaterialExpressionMultiply, x - 100, y + 340)
    mel.connect_material_expressions(normal_xy, "", wall_probe_xy, "A")
    mel.connect_material_expressions(wall_probe_cm, "", wall_probe_xy, "B")
    exterior_wall_response = _expr(
        mat, unreal.MaterialExpressionScalarParameter, x - 260, y + 300)
    exterior_wall_response.set_editor_property(
        "parameter_name", "SurfaceExteriorWallResponse")
    exterior_wall_response.set_editor_property("default_value", 0.20)
    sky_open = build_sky_open(
        mat, world_mpc_obj, coverage_default_obj, x=x - 1500, y=y + 450,
        surface_height_bias_m=coverage_height_bias_m)
    wall_sky_open = build_sky_open(
        mat, world_mpc_obj, coverage_default_obj, x=x - 3000, y=y + 450,
        world_xy_offset=wall_probe_xy, sample_enable=exterior_wall_response,
        surface_height_bias_m=coverage_height_bias_m)
    wet = _expr(mat, unreal.MaterialExpressionCollectionParameter, x - 260, y + 40)
    wet.set_editor_property("collection", unreal.load_asset(
        "/Game/Mattekar/RuntimeContent/MPC_AcWeather.MPC_AcWeather"))
    wet.set_editor_property("parameter_name", "Wetness")
    strength = _expr(mat, unreal.MaterialExpressionScalarParameter, x - 260, y + 130)
    strength.set_editor_property("parameter_name", "SurfaceResponseStrength")
    strength.set_editor_property("default_value", 0.95)
    abs_normal_z = _expr(mat, unreal.MaterialExpressionAbs, x - 100, y + 210)
    mel.connect_material_expressions(normal_z, "", abs_normal_z, "")
    vertical = _expr(mat, unreal.MaterialExpressionOneMinus, x + 40, y + 210)
    mel.connect_material_expressions(abs_normal_z, "", vertical, "")
    open_vertical = _expr(mat, unreal.MaterialExpressionMultiply, x + 40, y + 280)
    mel.connect_material_expressions(vertical, "", open_vertical, "A")
    mel.connect_material_expressions(wall_sky_open, "", open_vertical, "B")
    vertical_exposure = _expr(mat, unreal.MaterialExpressionMultiply, x + 200, y + 280)
    mel.connect_material_expressions(open_vertical, "", vertical_exposure, "A")
    mel.connect_material_expressions(
        exterior_wall_response, "", vertical_exposure, "B")
    surface_exposure = _expr(mat, unreal.MaterialExpressionMax, x + 360, y + 240)
    mel.connect_material_expressions(sky_open, "", surface_exposure, "A")
    mel.connect_material_expressions(vertical_exposure, "", surface_exposure, "B")
    covered_wet = _expr(mat, unreal.MaterialExpressionMultiply, x - 80, y + 40)
    mel.connect_material_expressions(wet, "", covered_wet, "A")
    mel.connect_material_expressions(surface_exposure, "", covered_wet, "B")
    response = _expr(mat, unreal.MaterialExpressionMultiply, x + 80, y + 40)
    mel.connect_material_expressions(covered_wet, "", response, "A")
    mel.connect_material_expressions(strength, "", response, "B")

    # Water remains most legible on upward/sloped faces. Keep a restrained wall response for runoff,
    # but do not coat an entire building with one equally smooth shell.
    upward = _expr(mat, unreal.MaterialExpressionSmoothStep, x + 220, y + 210)
    mel.connect_material_expressions(_const(mat, 0.15, x + 60, y + 260), "", upward, "Min")
    mel.connect_material_expressions(_const(mat, 0.75, x + 60, y + 310), "", upward, "Max")
    mel.connect_material_expressions(normal_z, "", upward, "Value")
    vertical_response = _expr(mat, unreal.MaterialExpressionScalarParameter, x + 240, y + 340)
    vertical_response.set_editor_property("parameter_name", "SurfaceVerticalResponse")
    vertical_response.set_editor_property("default_value", 0.35)
    orientation = _expr(mat, unreal.MaterialExpressionLinearInterpolate, x + 400, y + 210)
    mel.connect_material_expressions(vertical_response, "", orientation, "A")
    mel.connect_material_expressions(_const(mat, 1.0, x + 240, y + 390), "", orientation, "B")
    mel.connect_material_expressions(upward, "", orientation, "Alpha")
    oriented_response = _expr(mat, unreal.MaterialExpressionMultiply, x + 580, y + 120)
    mel.connect_material_expressions(response, "", oriented_response, "A")
    mel.connect_material_expressions(orientation, "", oriented_response, "B")
    presentation_scale = _expr(mat, unreal.MaterialExpressionCollectionParameter, x + 580, y + 300)
    presentation_scale.set_editor_property("collection", unreal.load_asset(
        "/Game/Mattekar/RuntimeContent/MPC_AcWeather.MPC_AcWeather"))
    presentation_scale.set_editor_property("parameter_name", "WetPresentationScale")
    # Static buildings need stronger response to read at street distance. Moving surfaces
    # disable runoff, so their established cloth/armor calibration stays intact.
    runoff_strength = _expr(mat, unreal.MaterialExpressionScalarParameter, x + 660, y + 1040)
    runoff_strength.set_editor_property("parameter_name", "SurfaceRunoffStrength")
    runoff_strength.set_editor_property("default_value", 1.0)
    building_gain = _expr(mat, unreal.MaterialExpressionLinearInterpolate, x + 580, y + 500)
    building_gain.set_editor_property("const_a", 1.0)
    building_gain.set_editor_property("const_b", 1.95)
    mel.connect_material_expressions(runoff_strength, "", building_gain, "Alpha")
    building_presentation = _expr(mat, unreal.MaterialExpressionMultiply, x + 740, y + 500)
    mel.connect_material_expressions(presentation_scale, "", building_presentation, "A")
    mel.connect_material_expressions(building_gain, "", building_presentation, "B")
    presentation_scale = building_presentation
    presented_response = _expr(mat, unreal.MaterialExpressionMultiply, x + 740, y + 300)
    mel.connect_material_expressions(oriented_response, "", presented_response, "A")
    mel.connect_material_expressions(presentation_scale, "", presented_response, "B")
    # Porous materials primarily absorb water; impermeable materials carry a surface film. Split
    # those responses so cloth can darken without becoming plastic while metal still gains a
    # distinct tight wet lobe. SurfacePorosity is authored physical metadata, not an inferred
    # render class.
    porosity = _expr(mat, unreal.MaterialExpressionScalarParameter, x + 580, y + 390)
    porosity.set_editor_property("parameter_name", "SurfacePorosity")
    porosity.set_editor_property("default_value", 0.45)
    absorption_boost = _expr(mat, unreal.MaterialExpressionLinearInterpolate, x + 740, y + 460)
    mel.connect_material_expressions(_const(mat, 1.0, x + 580, y + 470), "",
                                     absorption_boost, "A")
    mel.connect_material_expressions(_const(mat, 1.45, x + 580, y + 520), "",
                                     absorption_boost, "B")
    mel.connect_material_expressions(porosity, "", absorption_boost, "Alpha")
    raw_absorption_response = _expr(mat, unreal.MaterialExpressionMultiply, x + 920, y + 460)
    mel.connect_material_expressions(presented_response, "", raw_absorption_response, "A")
    mel.connect_material_expressions(absorption_boost, "", raw_absorption_response, "B")
    absorption_response = _expr(mat, unreal.MaterialExpressionMin, x + 1080, y + 460)
    mel.connect_material_expressions(raw_absorption_response, "", absorption_response, "A")
    mel.connect_material_expressions(_const(mat, 1.0, x + 920, y + 540), "",
                                     absorption_response, "B")
    film_boost = _expr(mat, unreal.MaterialExpressionLinearInterpolate, x + 740, y + 600)
    mel.connect_material_expressions(_const(mat, 1.35, x + 580, y + 610), "",
                                     film_boost, "A")
    mel.connect_material_expressions(_const(mat, 0.55, x + 580, y + 660), "",
                                     film_boost, "B")
    mel.connect_material_expressions(porosity, "", film_boost, "Alpha")
    raw_film_response = _expr(mat, unreal.MaterialExpressionMultiply, x + 920, y + 600)
    mel.connect_material_expressions(presented_response, "", raw_film_response, "A")
    mel.connect_material_expressions(film_boost, "", raw_film_response, "B")
    film_response = _expr(mat, unreal.MaterialExpressionMin, x + 1080, y + 600)
    mel.connect_material_expressions(raw_film_response, "", film_response, "A")
    mel.connect_material_expressions(_const(mat, 1.0, x + 920, y + 680), "",
                                     film_response, "B")
    presentation_gate = _expr(mat, unreal.MaterialExpressionMultiply, x + 740, y + 380)
    mel.connect_material_expressions(response, "", presentation_gate, "A")
    mel.connect_material_expressions(presentation_scale, "", presentation_gate, "B")

    # Uniform darkening still reads like a palette change on cloth. Add stable UV-space damp
    # patches only for very porous surfaces, while leaving skin/hair and film-forming materials
    # on their existing response. The same high-porosity gate lets saturated fibers carry a broad,
    # subdued wet lobe without turning the material into polished plastic.
    # A material parameter, uniform per draw: the stages it gates may take a real [branch]
    # around their derivatives without splitting quads (#2542).
    porous_damp_gate = _expr(mat, unreal.MaterialExpressionSmoothStep, x + 740, y - 260)
    mel.connect_material_expressions(_const(mat, 0.78, x + 580, y - 360), "",
                                     porous_damp_gate, "Min")
    mel.connect_material_expressions(_const(mat, 0.94, x + 580, y - 310), "",
                                     porous_damp_gate, "Max")
    mel.connect_material_expressions(porosity, "", porous_damp_gate, "Value")
    damp_texture_uv = _expr(mat, unreal.MaterialExpressionTextureCoordinate, x + 420, y - 220)
    damp_breakup = _expr(mat, unreal.MaterialExpressionCustom, x + 580, y - 260)
    damp_breakup.set_editor_property("description", "Stable porous damp-cloth breakup")
    damp_breakup.set_editor_property("output_type", unreal.CustomMaterialOutputType.CMOT_FLOAT1)
    damp_inputs = []
    for input_name in ("UV", "Gate"):
        custom_input = unreal.CustomInput()
        custom_input.set_editor_property("input_name", input_name)
        damp_inputs.append(custom_input)
    damp_breakup.set_editor_property("inputs", damp_inputs)
    damp_breakup.set_editor_property("code", """
[branch] if (Gate <= 0.001) return 1.0;
float2 P = UV * 9.0;
float2 I = floor(P);
float2 F = frac(P);
F = F * F * (3.0 - 2.0 * F);
float N00 = frac(sin(dot(I, float2(127.1, 311.7))) * 43758.5453);
float N10 = frac(sin(dot(I + float2(1.0, 0.0), float2(127.1, 311.7))) * 43758.5453);
float N01 = frac(sin(dot(I + float2(0.0, 1.0), float2(127.1, 311.7))) * 43758.5453);
float N11 = frac(sin(dot(I + float2(1.0, 1.0), float2(127.1, 311.7))) * 43758.5453);
float Coarse = lerp(lerp(N00, N10, F.x), lerp(N01, N11, F.x), F.y);
float2 FineCell = floor(UV * 41.0);
float Fine = frac(sin(dot(FineCell, float2(269.5, 183.3))) * 43758.5453);
float CoarseFootprint = max(length(ddx(P)), length(ddy(P)));
float FineFootprint = max(length(ddx(UV * 41.0)), length(ddy(UV * 41.0)));
float CoarseFade = 1.0 - smoothstep(0.35, 1.0, CoarseFootprint);
float FineFade = 1.0 - smoothstep(0.20, 0.85, FineFootprint);
float Patches = lerp(1.0, smoothstep(0.18, 0.82, Coarse), CoarseFade);
float Grain = lerp(1.0, lerp(0.94, 1.02, Fine), FineFade);
return saturate(lerp(0.68, 1.0, Patches) * Grain);
""")
    mel.connect_material_expressions(damp_texture_uv, "", damp_breakup, "UV")
    mel.connect_material_expressions(porous_damp_gate, "", damp_breakup, "Gate")
    damp_beads = _expr(mat, unreal.MaterialExpressionCustom, x + 580, y - 430)
    damp_beads.set_editor_property("description", "Sparse stable damp-cloth water beads")
    damp_beads.set_editor_property("output_type", unreal.CustomMaterialOutputType.CMOT_FLOAT1)
    bead_inputs = []
    for input_name in ("UV", "Gate"):
        custom_input = unreal.CustomInput()
        custom_input.set_editor_property("input_name", input_name)
        bead_inputs.append(custom_input)
    damp_beads.set_editor_property("inputs", bead_inputs)
    damp_beads.set_editor_property("code", """
[branch] if (Gate <= 0.001) return 0.0;
float2 P = UV * 34.0;
float2 Cell = floor(P);
float2 Local = frac(P) - 0.5;
float H0 = frac(sin(dot(Cell, float2(127.1, 311.7))) * 43758.5453);
float H1 = frac(sin(dot(Cell, float2(269.5, 183.3))) * 43758.5453);
float H2 = frac(sin(dot(Cell, float2(419.2, 371.9))) * 43758.5453);
float2 Center = (float2(H1, H2) - 0.5) * 0.34;
float Radius = lerp(0.09, 0.16, H0);
float Distance = length(Local - Center);
float Edge = max(fwidth(Distance) * 1.5, 0.012);
float Active = step(0.62, H0);
float Footprint = max(length(ddx(P)), length(ddy(P)));
float LodFade = 1.0 - smoothstep(0.20, 0.75, Footprint);
return (1.0 - smoothstep(Radius, Radius + Edge, Distance)) * Active * LodFade;
""")
    mel.connect_material_expressions(damp_texture_uv, "", damp_beads, "UV")
    mel.connect_material_expressions(porous_damp_gate, "", damp_beads, "Gate")
    damp_pattern = _expr(mat, unreal.MaterialExpressionLinearInterpolate, x + 900, y - 260)
    mel.connect_material_expressions(_const(mat, 1.0, x + 740, y - 360), "", damp_pattern, "A")
    mel.connect_material_expressions(damp_breakup, "", damp_pattern, "B")
    mel.connect_material_expressions(porous_damp_gate, "", damp_pattern, "Alpha")
    soft_absorption_lobe = _expr(mat, unreal.MaterialExpressionMultiply, x + 900, y + 120)
    mel.connect_material_expressions(absorption_response, "", soft_absorption_lobe, "A")
    mel.connect_material_expressions(_const(mat, 0.65, x + 740, y + 20), "",
                                     soft_absorption_lobe, "B")
    wet_lobe_response = _expr(mat, unreal.MaterialExpressionLinearInterpolate, x + 1060, y + 120)
    mel.connect_material_expressions(film_response, "", wet_lobe_response, "A")
    mel.connect_material_expressions(soft_absorption_lobe, "", wet_lobe_response, "B")
    mel.connect_material_expressions(porous_damp_gate, "", wet_lobe_response, "Alpha")
    porous_bead_lobe = _expr(mat, unreal.MaterialExpressionMultiply, x + 1220, y + 120)
    mel.connect_material_expressions(wet_lobe_response, "", porous_bead_lobe, "A")
    mel.connect_material_expressions(damp_beads, "", porous_bead_lobe, "B")
    damp_lobe_response = _expr(mat, unreal.MaterialExpressionLinearInterpolate, x + 1380, y + 120)
    mel.connect_material_expressions(wet_lobe_response, "", damp_lobe_response, "A")
    mel.connect_material_expressions(porous_bead_lobe, "", damp_lobe_response, "B")
    mel.connect_material_expressions(porous_damp_gate, "", damp_lobe_response, "Alpha")

    raw_color_factor = _expr(mat, unreal.MaterialExpressionLinearInterpolate, x + 740, y - 80)
    mel.connect_material_expressions(_const(mat, 1.0, x + 60, y - 130), "", raw_color_factor, "A")
    wet_darkening_target = _expr(mat, unreal.MaterialExpressionScalarParameter, x + 60, y - 80)
    wet_darkening_target.set_editor_property("parameter_name", "SurfaceWetDarkeningTarget")
    wet_darkening_target.set_editor_property("default_value", 0.76)
    mel.connect_material_expressions(wet_darkening_target, "", raw_color_factor, "B")
    mel.connect_material_expressions(absorption_response, "", raw_color_factor, "Alpha")
    damp_color_factor = _expr(mat, unreal.MaterialExpressionLinearInterpolate, x + 1220, y - 80)
    mel.connect_material_expressions(_const(mat, 1.0, x + 1060, y - 180), "",
                                     damp_color_factor, "A")
    mel.connect_material_expressions(damp_pattern, "", damp_color_factor, "B")
    mel.connect_material_expressions(absorption_response, "", damp_color_factor, "Alpha")
    combined_color_factor = _expr(mat, unreal.MaterialExpressionMultiply, x + 1080, y - 80)
    mel.connect_material_expressions(raw_color_factor, "", combined_color_factor, "A")
    mel.connect_material_expressions(damp_color_factor, "", combined_color_factor, "B")
    color_factor = _expr(mat, unreal.MaterialExpressionMax, x + 1220, y - 10)
    mel.connect_material_expressions(combined_color_factor, "", color_factor, "A")
    mel.connect_material_expressions(_const(mat, 0.25, x + 1060, y - 10), "", color_factor, "B")
    textured_wet_color = _expr(mat, unreal.MaterialExpressionMultiply, x + 1380, y - 80)
    mel.connect_material_expressions(base_color, base_pin, textured_wet_color, "A")
    mel.connect_material_expressions(color_factor, "", textured_wet_color, "B")
    raw_roughness = _expr(mat, unreal.MaterialExpressionLinearInterpolate, x + 740, y + 120)
    # Dry response is parameterized so a bounded authored instance (the volcanic obsidian pillars)
    # can present glass while every existing instance keeps the Gouraud-era defaults: roughness 1,
    # specular 0. AC's renderer had no specular, so nothing else may change these.
    dry_roughness_param = _expr(mat, unreal.MaterialExpressionScalarParameter, x + 60, y + 160)
    dry_roughness_param.set_editor_property("parameter_name", "SurfaceDryRoughness")
    dry_roughness_param.set_editor_property("default_value", 1.0)
    dry_roughness_param = dry_roughness_source or dry_roughness_param
    mel.connect_material_expressions(dry_roughness_param, "", raw_roughness, "A")
    wet_roughness_target = _expr(mat, unreal.MaterialExpressionScalarParameter, x + 60, y + 250)
    wet_roughness_target.set_editor_property("parameter_name", "SurfaceWetRoughnessTarget")
    wet_roughness_target.set_editor_property("default_value", 0.52)
    mel.connect_material_expressions(wet_roughness_target, "", raw_roughness, "B")
    mel.connect_material_expressions(damp_lobe_response, "", raw_roughness, "Alpha")
    roughness = _expr(mat, unreal.MaterialExpressionMax, x + 920, y + 120)
    mel.connect_material_expressions(raw_roughness, "", roughness, "A")
    mel.connect_material_expressions(_const(mat, 0.08, x + 760, y + 200), "", roughness, "B")

    # Build runoff in an exact gravity-projected tangent frame around the stable object bounds
    # center. WorldPosition and ObjectPositionWS share the same rebased frame, so subtracting them
    # is both rebase-invariant and float-precise. Keep the absolute form only for effects whose phase
    # must be globally anchored. Runtime moving-object wrappers gate runoff off.
    world_pos = _expr(mat, unreal.MaterialExpressionWorldPosition, x + 500, y + 500)
    # The 5 cm impact rings take exact offsets from its LWC form; the metre-scale snow breakup
    # reads the float form.
    absolute_pos = precision_field.add_world_position_cm(
        lambda cls, ex, ey: _expr(mat, cls, ex, ey), world_mpc_obj, x + 820, y + 500)
    object_pos = _expr(mat, unreal.MaterialExpressionObjectPositionWS, x + 500, y + 660)
    time = _expr(mat, unreal.MaterialExpressionTime, x + 500, y + 1040)
    rain = _expr(mat, unreal.MaterialExpressionCollectionParameter, x + 820, y + 1040)
    rain.set_editor_property("collection", unreal.load_asset(
        "/Game/Mattekar/RuntimeContent/MPC_AcWeather.MPC_AcWeather"))
    rain.set_editor_property("parameter_name", "RainIntensity")
    stream_gate_a = _expr(mat, unreal.MaterialExpressionMultiply, x + 980, y + 1040)
    mel.connect_material_expressions(presentation_gate, "", stream_gate_a, "A")
    mel.connect_material_expressions(rain, "", stream_gate_a, "B")
    stream_gate = _expr(mat, unreal.MaterialExpressionMultiply, x + 1140, y + 1040)
    mel.connect_material_expressions(stream_gate_a, "", stream_gate, "A")
    mel.connect_material_expressions(runoff_strength, "", stream_gate, "B")
    # The stream gate without its per-pixel exposure, so never below it. Runoff takes a real
    # branch only on this draw-uniform value: a branch on the per-pixel gate would split quads
    # and leave derivatives inside the stream code undefined (#2542).
    uniform_gate = wet
    for index, factor in enumerate((strength, presentation_scale, rain, runoff_strength)):
        product = _expr(mat, unreal.MaterialExpressionMultiply, x + 1140 + index * 160, y + 1120)
        mel.connect_material_expressions(uniform_gate, "", product, "A")
        mel.connect_material_expressions(factor, "", product, "B")
        uniform_gate = product

    rivulets = _expr(mat, unreal.MaterialExpressionCustom, x + 1780, y + 900)
    rivulets.set_editor_property("description", "Object-anchored gravity-steered roof runoff")
    rivulets.set_editor_property("output_type", unreal.CustomMaterialOutputType.CMOT_FLOAT4)
    rivulet_inputs = []
    for input_name in ("WorldPos", "AnchorPos", "WorldNormal", "Time", "Gate", "UniformGate"):
        custom_input = unreal.CustomInput()
        custom_input.set_editor_property("input_name", input_name)
        rivulet_inputs.append(custom_input)
    rivulets.set_editor_property("inputs", rivulet_inputs)
    rivulets.set_editor_property("code", """
[branch] if (UniformGate <= 0.001) return float4(0.0, 0.0, 0.0, 0.0);
if (Gate <= 0.001) return float4(0.0, 0.0, 0.0, 0.0);
float3 N = normalize(WorldNormal);
float SlopeSin = saturate(length(N.xy));
float RoofGate = smoothstep(0.12, 0.50, N.z);
float SlopeGate = smoothstep(0.04, 0.15, SlopeSin);
float3 Gravity = float3(0.0, 0.0, -1.0);
float3 DownRaw = Gravity - N * dot(Gravity, N);
float DownLength = length(DownRaw);
float3 DownWorld = DownLength > 1.0e-4 ? DownRaw / DownLength : float3(1.0, 0.0, 0.0);
float3 AcrossWorld = normalize(cross(N, DownWorld));
float3 LocalPos = WorldPos - AnchorPos;
float U = dot(LocalPos, DownWorld);
float V = dot(LocalPos, AcrossWorld);
float LaneCell = floor(V * 0.0180 / 6.2831853 + 0.25);
float ShapeRandom = frac(sin((LaneCell + 17.13) * 12.9898) * 43758.5453);
float CurveRandom = frac(sin((LaneCell + 53.71) * 78.233) * 43758.5453);
float WidthRandom = frac(sin((LaneCell + 91.37) * 39.425) * 43758.5453);
float CurveFrequency = lerp(0.0034, 0.0062, CurveRandom);
float CurveAmount = lerp(0.35, 0.88, ShapeRandom);
float Meander = sin(U * CurveFrequency + CurveRandom * 6.2831853) * CurveAmount
    + sin(U * lerp(0.0075, 0.0115, ShapeRandom) + WidthRandom * 6.2831853) * 0.18;
float LaneWave = saturate(0.5 + 0.5 * sin(V * 0.0180 + Meander));
float LaneExponent = lerp(12.0, 22.0, WidthRandom);
float LaneStrength = lerp(0.62, 1.0, CurveRandom);
float Lane = pow(LaneWave, LaneExponent) * LaneStrength;
float TimingRandom = frac(sin(LaneCell * 12.9898) * 43758.5453);
float PhaseOffset = TimingRandom + sin(V * 0.0031) * 0.08;
float Phase = frac(U * 0.0011 - Time * 0.28 + PhaseOffset);
float Head = smoothstep(0.02, 0.10, Phase);
float Tail = 1.0 - smoothstep(0.45, 0.98, Phase);
float Travel = Head * Tail;
float AheadPhase = frac(Phase + 0.0275);
float AheadHead = smoothstep(0.02, 0.10, AheadPhase);
float AheadTail = 1.0 - smoothstep(0.45, 0.98, AheadPhase);
float AheadTravel = AheadHead * AheadTail;
float TaperedLane = pow(
    LaneWave, lerp(LaneExponent * 1.8, LaneExponent * 0.85, Travel)) * LaneStrength;
float Active = Gate * RoofGate * SlopeGate;
float Persistent = Active * Lane;
float FlowSlope = Active * TaperedLane * (AheadTravel - Travel);
float Trail = Active * TaperedLane * Travel;
return float4(Persistent, FlowSlope, RoofGate, Trail);
""")
    mel.connect_material_expressions(world_pos, "", rivulets, "WorldPos")
    mel.connect_material_expressions(object_pos, "", rivulets, "AnchorPos")
    mel.connect_material_expressions(normal, "", rivulets, "WorldNormal")
    mel.connect_material_expressions(time, "", rivulets, "Time")
    mel.connect_material_expressions(stream_gate, "", rivulets, "Gate")
    mel.connect_material_expressions(uniform_gate, "", rivulets, "UniformGate")
    stream_mask = _expr(mat, unreal.MaterialExpressionComponentMask, x + 2100, y + 860)
    stream_mask.set_editor_property("r", True); stream_mask.set_editor_property("g", False)
    stream_mask.set_editor_property("b", False); stream_mask.set_editor_property("a", False)
    mel.connect_material_expressions(rivulets, "", stream_mask, "")
    runoff_flow_slope = _expr(mat, unreal.MaterialExpressionComponentMask, x + 2100, y + 900)
    runoff_flow_slope.set_editor_property("r", False); runoff_flow_slope.set_editor_property("g", True)
    runoff_flow_slope.set_editor_property("b", False); runoff_flow_slope.set_editor_property("a", False)
    mel.connect_material_expressions(rivulets, "", runoff_flow_slope, "")
    runoff_trail = _expr(mat, unreal.MaterialExpressionComponentMask, x + 2100, y + 980)
    runoff_trail.set_editor_property("r", False); runoff_trail.set_editor_property("g", False)
    runoff_trail.set_editor_property("b", False); runoff_trail.set_editor_property("a", True)
    mel.connect_material_expressions(rivulets, "", runoff_trail, "")
    runoff_persistent_amount = _expr(mat, unreal.MaterialExpressionMultiply, x + 2260, y + 940)
    mel.connect_material_expressions(stream_mask, "", runoff_persistent_amount, "A")
    mel.connect_material_expressions(_const(mat, 0.38, x + 2100, y + 1060), "",
                                     runoff_persistent_amount, "B")
    runoff_surge_amount = _expr(mat, unreal.MaterialExpressionMultiply, x + 2260, y + 1020)
    mel.connect_material_expressions(runoff_trail, "", runoff_surge_amount, "A")
    mel.connect_material_expressions(_const(mat, 0.62, x + 2100, y + 1100), "",
                                     runoff_surge_amount, "B")
    runoff_visual_raw = _expr(mat, unreal.MaterialExpressionAdd, x + 2420, y + 980)
    mel.connect_material_expressions(runoff_persistent_amount, "", runoff_visual_raw, "A")
    mel.connect_material_expressions(runoff_surge_amount, "", runoff_visual_raw, "B")
    runoff_visual = _expr(mat, unreal.MaterialExpressionSaturate, x + 2580, y + 980)
    mel.connect_material_expressions(runoff_visual_raw, "", runoff_visual, "")
    runoff_roof_gate = _expr(mat, unreal.MaterialExpressionComponentMask, x + 2100, y + 940)
    runoff_roof_gate.set_editor_property("r", False); runoff_roof_gate.set_editor_property("g", False)
    runoff_roof_gate.set_editor_property("b", True); runoff_roof_gate.set_editor_property("a", False)
    mel.connect_material_expressions(rivulets, "", runoff_roof_gate, "")
    # Static world surfaces need a darker, moderately rough film. Applying the authored
    # low roughness values directly made stone and ceramic roofs read as broad white
    # reflections, while moving character surfaces already have separately accepted tuning.
    static_roughness_floor = _expr(mat, unreal.MaterialExpressionMax, x + 2100, y + 780)
    mel.connect_material_expressions(roughness, "", static_roughness_floor, "A")
    mel.connect_material_expressions(
        _const(mat, 0.08 if dry_roughness_source is not None else 0.48, x + 1940, y + 780),
        "", static_roughness_floor, "B")
    world_roughness = _expr(mat, unreal.MaterialExpressionLinearInterpolate, x + 2260, y + 780)
    mel.connect_material_expressions(roughness, "", world_roughness, "A")
    mel.connect_material_expressions(static_roughness_floor, "", world_roughness, "B")
    mel.connect_material_expressions(runoff_strength, "", world_roughness, "Alpha")
    runoff_delta = _expr(mat, unreal.MaterialExpressionMultiply, x + 2260, y + 860)
    mel.connect_material_expressions(runoff_visual, "", runoff_delta, "A")
    # Separate flowing water from the damp surface while retaining the roughness floor
    # that keeps roof reflections from turning into broad white patches.
    mel.connect_material_expressions(_const(mat, 0.16, x + 2100, y + 1120), "", runoff_delta, "B")
    runoff_roughness = _expr(mat, unreal.MaterialExpressionSubtract, x + 2420, y + 860)
    mel.connect_material_expressions(world_roughness, "", runoff_roughness, "A")
    mel.connect_material_expressions(runoff_delta, "", runoff_roughness, "B")
    final_roughness = _expr(mat, unreal.MaterialExpressionMax, x + 2580, y + 860)
    mel.connect_material_expressions(runoff_roughness, "", final_roughness, "A")
    # Authored glass retains its sampled polish; the ordinary roof film keeps its matte floor.
    mel.connect_material_expressions(
        _const(mat, 0.08 if dry_roughness_source is not None else 0.38, x + 2420, y + 1040),
        "", final_roughness, "B")
    # Multiplicative darkening vanishes on already dark roof textures. Blend toward a
    # dark cool film instead: bright materials still darken, while dark materials gain
    # enough sky-colored separation for the downhill travel to remain view independent.
    runoff_coverage_amount = _expr(mat, unreal.MaterialExpressionMultiply, x + 2100, y + 1140)
    mel.connect_material_expressions(stream_mask, "", runoff_coverage_amount, "A")
    mel.connect_material_expressions(_const(mat, 0.08, x + 1940, y + 1180), "",
                                     runoff_coverage_amount, "B")
    runoff_coverage_factor = _expr(mat, unreal.MaterialExpressionOneMinus, x + 2260, y + 1100)
    mel.connect_material_expressions(runoff_coverage_amount, "", runoff_coverage_factor, "")
    covered_wet_color = _expr(mat, unreal.MaterialExpressionMultiply, x + 2420, y + 1100)
    mel.connect_material_expressions(textured_wet_color, "", covered_wet_color, "A")
    mel.connect_material_expressions(runoff_coverage_factor, "", covered_wet_color, "B")
    runoff_dark_base = _expr(mat, unreal.MaterialExpressionMultiply, x + 2260, y + 1180)
    mel.connect_material_expressions(covered_wet_color, "", runoff_dark_base, "A")
    mel.connect_material_expressions(_const(mat, 0.48, x + 2100, y + 1220), "",
                                     runoff_dark_base, "B")
    runoff_cool_tint = _expr(mat, unreal.MaterialExpressionConstant3Vector, x + 2260, y + 1260)
    runoff_cool_tint.set_editor_property(
        "constant", unreal.LinearColor(0.018, 0.032, 0.040, 1.0))
    runoff_target = _expr(mat, unreal.MaterialExpressionAdd, x + 2420, y + 1180)
    mel.connect_material_expressions(runoff_dark_base, "", runoff_target, "A")
    mel.connect_material_expressions(runoff_cool_tint, "", runoff_target, "B")
    runoff_color_alpha = _expr(mat, unreal.MaterialExpressionMultiply, x + 2420, y + 1260)
    mel.connect_material_expressions(runoff_visual, "", runoff_color_alpha, "A")
    mel.connect_material_expressions(_const(mat, 0.865, x + 2260, y + 1340), "",
                                     runoff_color_alpha, "B")
    runoff_color = _expr(mat, unreal.MaterialExpressionLinearInterpolate, x + 2580, y + 1160)
    mel.connect_material_expressions(covered_wet_color, "", runoff_color, "A")
    mel.connect_material_expressions(runoff_target, "", runoff_color, "B")
    mel.connect_material_expressions(runoff_color_alpha, "", runoff_color, "Alpha")
    # Reuse the weather domain's bounded Niagara landing slots for exposed roof impacts. This is a
    # normal-only response -- no object puddle mask -- and moving-object wrappers gate it off with
    # SurfaceRunoffStrength. Consume all 24 slots so every collision-valid visible impact has the
    # same chance to appear here as it does in the terrain material.
    absolute_xy = _expr(mat, unreal.MaterialExpressionComponentMask, x + 1460, y + 1080)
    absolute_xy.set_editor_property("r", True); absolute_xy.set_editor_property("g", True)
    absolute_xy.set_editor_property("b", False); absolute_xy.set_editor_property("a", False)
    mel.connect_material_expressions(absolute_pos, "", absolute_xy, "")
    impact_gate_a = _expr(mat, unreal.MaterialExpressionMultiply, x + 1620, y + 1080)
    mel.connect_material_expressions(presentation_gate, "", impact_gate_a, "A")
    mel.connect_material_expressions(rain, "", impact_gate_a, "B")
    impact_gate_b = _expr(mat, unreal.MaterialExpressionMultiply, x + 1780, y + 1080)
    mel.connect_material_expressions(impact_gate_a, "", impact_gate_b, "A")
    mel.connect_material_expressions(runoff_roof_gate, "", impact_gate_b, "B")
    impact_gate = _expr(mat, unreal.MaterialExpressionMultiply, x + 1940, y + 1080)
    mel.connect_material_expressions(impact_gate_b, "", impact_gate, "A")
    mel.connect_material_expressions(runoff_strength, "", impact_gate, "B")
    ripple_impacts = _expr(mat, unreal.MaterialExpressionCustom, x + 2260, y + 1080)
    ripple_impacts.set_editor_property("description", "Shared exposed roof rain-impact rings")
    ripple_impacts.set_editor_property("output_type", unreal.CustomMaterialOutputType.CMOT_FLOAT2)
    impact_count = 24
    custom_inputs = []
    for input_name in ("AbsXY", "Gate", *(f"Impact{i}" for i in range(impact_count))):
        custom_input = unreal.CustomInput()
        custom_input.set_editor_property("input_name", input_name)
        custom_inputs.append(custom_input)
    ripple_impacts.set_editor_property("inputs", custom_inputs)
    impact_values = ", ".join(f"Impact{i}" for i in range(impact_count))
    # No derivatives in the ring loop, so a per-pixel [branch] is safe here (#2542).
    ripple_impacts.set_editor_property("code", f"""
[branch] if (Gate <= 0.001) return float2(0.0, 0.0);
float4 Impacts[{impact_count}] = {{ {impact_values} }};
float2 Slope = float2(0.0, 0.0);
[unroll]
for (int I = 0; I < {impact_count}; ++I)
{{
    float Age = Impacts[I].z;
    float Active = Impacts[I].w * step(0.0, Age) * step(Age, 0.55);
    // Rings are centimetres wide: take the offset at large-world precision (#3975).
    float2 Delta = WSDemote(WSSubtract(LWCAbsXY, WSPromote(Impacts[I].xy)));
    float Distance = max(length(Delta), 0.001);
    float Radius = 4.0 + Age * 82.0;
    float Width = 5.0 + Age * 3.0;
    float RingDistance = (Distance - Radius) / Width;
    float Life = (1.0 - smoothstep(0.32, 0.55, Age)) * smoothstep(0.0, 0.035, Age);
    float RingSlope = -2.0 * RingDistance * exp(-RingDistance * RingDistance);
    Slope += (Delta / Distance) * RingSlope * Life * Active;
}}
return Slope * Gate * 0.38;
""")
    mel.connect_material_expressions(absolute_xy, "", ripple_impacts, "AbsXY")
    mel.connect_material_expressions(impact_gate, "", ripple_impacts, "Gate")
    for i in range(impact_count):
        impact = _expr(mat, unreal.MaterialExpressionCollectionParameter,
                       x + 1940, y + 1220 + i * 55)
        impact.set_editor_property("collection", unreal.load_asset(
            "/Game/Mattekar/RuntimeContent/MPC_AcWeather.MPC_AcWeather"))
        impact.set_editor_property("parameter_name", f"RainImpact{i}")
        mel.connect_material_expressions(impact, "", ripple_impacts, f"Impact{i}")
    # Turn the signed leading-edge gradient into a tangent-space normal perturbation.
    # This moves reflected detail downhill, while the broad static film remains restrained.
    downhill_world = _expr(mat, unreal.MaterialExpressionCustom, x + 2580, y + 980)
    downhill_world.set_editor_property("description", "Projected world-gravity runoff direction")
    downhill_world.set_editor_property("output_type", unreal.CustomMaterialOutputType.CMOT_FLOAT3)
    downhill_inputs = []
    for input_name in ("WorldNormal",):
        downhill_input = unreal.CustomInput()
        downhill_input.set_editor_property("input_name", input_name)
        downhill_inputs.append(downhill_input)
    downhill_world.set_editor_property("inputs", downhill_inputs)
    downhill_world.set_editor_property("code", """
float3 N = normalize(WorldNormal);
float3 Gravity = float3(0.0, 0.0, -1.0);
float3 Down = Gravity - N * dot(Gravity, N);
float DownLength = length(Down);
return DownLength > 1.0e-4 ? Down / DownLength : float3(1.0, 0.0, 0.0);
""")
    mel.connect_material_expressions(normal, "", downhill_world, "WorldNormal")
    downhill_tangent = _expr(mat, unreal.MaterialExpressionTransform, x + 2740, y + 980)
    downhill_tangent.set_editor_property(
        "transform_source_type",
        unreal.MaterialVectorCoordTransformSource.TRANSFORMSOURCE_WORLD)
    downhill_tangent.set_editor_property(
        "transform_type", unreal.MaterialVectorCoordTransform.TRANSFORM_TANGENT)
    mel.connect_material_expressions(downhill_world, "", downhill_tangent, "")
    flow_normal_amount = _expr(mat, unreal.MaterialExpressionMultiply, x + 2900, y + 980)
    mel.connect_material_expressions(runoff_flow_slope, "", flow_normal_amount, "A")
    mel.connect_material_expressions(_const(mat, 0.75, x + 2740, y + 1060), "",
                                     flow_normal_amount, "B")
    flow_normal_delta = _expr(mat, unreal.MaterialExpressionMultiply, x + 3060, y + 980)
    mel.connect_material_expressions(downhill_tangent, "", flow_normal_delta, "A")
    mel.connect_material_expressions(flow_normal_amount, "", flow_normal_delta, "B")
    water_normal_raw = _expr(mat, unreal.MaterialExpressionAppendVector, x + 2900, y + 1200)
    mel.connect_material_expressions(ripple_impacts, "", water_normal_raw, "A")
    mel.connect_material_expressions(_const(mat, 1.0, x + 2740, y + 1360), "", water_normal_raw, "B")
    combined_water_normal = _expr(mat, unreal.MaterialExpressionAdd, x + 3220, y + 1120)
    mel.connect_material_expressions(water_normal_raw, "", combined_water_normal, "A")
    mel.connect_material_expressions(flow_normal_delta, "", combined_water_normal, "B")
    water_normal = _expr(mat, unreal.MaterialExpressionNormalize, x + 3060, y + 1200)
    mel.connect_material_expressions(combined_water_normal, "", water_normal, "")
    raw_specular = _expr(mat, unreal.MaterialExpressionMultiply, x + 920, y + 300)
    mel.connect_material_expressions(damp_lobe_response, "", raw_specular, "A")
    wet_specular_target = _expr(mat, unreal.MaterialExpressionScalarParameter, x + 60, y + 340)
    wet_specular_target.set_editor_property("parameter_name", "SurfaceWetSpecularTarget")
    wet_specular_target.set_editor_property("default_value", 0.50)
    mel.connect_material_expressions(wet_specular_target, "", raw_specular, "B")
    clamped_specular = _expr(mat, unreal.MaterialExpressionMin, x + 1080, y + 300)
    mel.connect_material_expressions(raw_specular, "", clamped_specular, "A")
    mel.connect_material_expressions(_const(mat, 1.0, x + 920, y + 380), "", clamped_specular, "B")
    static_specular_scale = _expr(mat, unreal.MaterialExpressionLinearInterpolate,
                                  x + 1240, y + 300)
    mel.connect_material_expressions(_const(mat, 1.0, x + 1080, y + 380), "",
                                     static_specular_scale, "A")
    mel.connect_material_expressions(_const(mat, 0.55, x + 1080, y + 430), "",
                                     static_specular_scale, "B")
    mel.connect_material_expressions(runoff_strength, "", static_specular_scale, "Alpha")
    specular = _expr(mat, unreal.MaterialExpressionMultiply, x + 1400, y + 300)
    mel.connect_material_expressions(clamped_specular, "", specular, "A")
    mel.connect_material_expressions(static_specular_scale, "", specular, "B")

    # P6A resolves the shared fallback through the placement/object history mode contract. HISM
    # scenery reads custom floats 0/1; ordinary components read named scalar parameters. Mode 0 is
    # force dry, 1 is conservative SnowCover fallback, and 2 consumes established history.
    snow_cover = _expr(mat, unreal.MaterialExpressionCollectionParameter, x + 2740, y + 620)
    snow_cover.set_editor_property("collection", unreal.load_asset(
        "/Game/Mattekar/RuntimeContent/MPC_AcWeather.MPC_AcWeather"))
    snow_cover.set_editor_property("parameter_name", "SnowCover")
    snow_history = _expr(mat, unreal.MaterialExpressionScalarParameter, x + 2740, y + 860)
    snow_history.set_editor_property("parameter_name", "SurfaceSnowHistory")
    snow_mode = _expr(mat, unreal.MaterialExpressionScalarParameter, x + 2740, y + 930)
    snow_mode.set_editor_property("parameter_name", "SurfaceSnowHistoryMode")
    snow_mode.set_editor_property("default_value", 1.0)
    instance_history = _expr(mat, unreal.MaterialExpressionPerInstanceCustomData, x + 2900, y + 860)
    instance_history.set_editor_property("data_index", 0)
    instance_history.set_editor_property("const_default_value", 0.0)
    instance_mode = _expr(mat, unreal.MaterialExpressionPerInstanceCustomData, x + 2900, y + 930)
    instance_mode.set_editor_property("data_index", 1)
    instance_mode.set_editor_property("const_default_value", 0.0)
    use_instance = _expr(mat, unreal.MaterialExpressionScalarParameter, x + 3060, y + 900)
    use_instance.set_editor_property("parameter_name", "SurfaceSnowUseInstanceData")
    snow_resolve = _expr(mat, unreal.MaterialExpressionCustom, x + 3220, y + 900)
    snow_resolve.set_editor_property("description", "P6A bounded snow history mode")
    snow_resolve.set_editor_property("output_type", unreal.CustomMaterialOutputType.CMOT_FLOAT1)
    snow_inputs = []
    for input_name in ("Fallback", "ParamHistory", "ParamMode", "InstHistory", "InstMode", "UseInst"):
        custom_input = unreal.CustomInput()
        custom_input.set_editor_property("input_name", input_name)
        snow_inputs.append(custom_input)
    snow_resolve.set_editor_property("inputs", snow_inputs)
    snow_resolve.set_editor_property("code", """
float History = lerp(ParamHistory, InstHistory, saturate(UseInst));
float Mode = lerp(ParamMode, InstMode, saturate(UseInst));
float UseHistory = step(1.5, Mode);
float Enabled = step(0.5, Mode);
return saturate(lerp(Fallback, History, UseHistory) * Enabled);
""")
    mel.connect_material_expressions(snow_cover, "", snow_resolve, "Fallback")
    mel.connect_material_expressions(snow_history, "", snow_resolve, "ParamHistory")
    mel.connect_material_expressions(snow_mode, "", snow_resolve, "ParamMode")
    mel.connect_material_expressions(instance_history, "", snow_resolve, "InstHistory")
    mel.connect_material_expressions(instance_mode, "", snow_resolve, "InstMode")
    mel.connect_material_expressions(use_instance, "", snow_resolve, "UseInst")
    snow_upward = _expr(mat, unreal.MaterialExpressionSmoothStep, x + 2900, y + 620)
    mel.connect_material_expressions(_const(mat, 0.35, x + 2740, y + 700), "", snow_upward, "Min")
    mel.connect_material_expressions(_const(mat, 0.82, x + 2740, y + 750), "", snow_upward, "Max")
    mel.connect_material_expressions(normal_z, "", snow_upward, "Value")
    snow_vertical_response = _expr(mat, unreal.MaterialExpressionScalarParameter, x + 2900, y + 780)
    snow_vertical_response.set_editor_property("parameter_name", "SurfaceSnowVerticalResponse")
    snow_vertical_response.set_editor_property("default_value", 0.0)
    snow_orientation = _expr(mat, unreal.MaterialExpressionLinearInterpolate, x + 3060, y + 760)
    mel.connect_material_expressions(snow_vertical_response, "", snow_orientation, "A")
    mel.connect_material_expressions(_const(mat, 1.0, x + 2900, y + 840), "",
                                     snow_orientation, "B")
    mel.connect_material_expressions(snow_upward, "", snow_orientation, "Alpha")
    snow_gate_a = _expr(mat, unreal.MaterialExpressionMultiply, x + 3060, y + 620)
    mel.connect_material_expressions(snow_resolve, "", snow_gate_a, "A")
    mel.connect_material_expressions(sky_open, "", snow_gate_a, "B")
    snow_gate_b = _expr(mat, unreal.MaterialExpressionMultiply, x + 3220, y + 620)
    mel.connect_material_expressions(snow_gate_a, "", snow_gate_b, "A")
    mel.connect_material_expressions(snow_orientation, "", snow_gate_b, "B")
    snow_retention = _expr(mat, unreal.MaterialExpressionScalarParameter, x + 3380, y + 760)
    snow_retention.set_editor_property("parameter_name", "SurfaceSnowRetention")
    snow_retention.set_editor_property("default_value", 0.68)
    retained_snow_gate = _expr(mat, unreal.MaterialExpressionMultiply, x + 3380, y + 620)
    mel.connect_material_expressions(snow_gate_b, "", retained_snow_gate, "A")
    mel.connect_material_expressions(snow_retention, "", retained_snow_gate, "B")
    snow_presentation_scale = _expr(mat, unreal.MaterialExpressionScalarParameter, x + 3380, y + 900)
    snow_presentation_scale.set_editor_property("parameter_name", "SurfaceSnowPresentationScale")
    snow_presentation_scale.set_editor_property("default_value", 1.0)
    raw_presented_snow_gate = _expr(mat, unreal.MaterialExpressionMultiply, x + 3540, y + 700)
    mel.connect_material_expressions(retained_snow_gate, "", raw_presented_snow_gate, "A")
    mel.connect_material_expressions(snow_presentation_scale, "", raw_presented_snow_gate, "B")
    presented_snow_gate = _expr(mat, unreal.MaterialExpressionMin, x + 3700, y + 700)
    mel.connect_material_expressions(raw_presented_snow_gate, "", presented_snow_gate, "A")
    mel.connect_material_expressions(_const(mat, 1.0, x + 3540, y + 820), "",
                                     presented_snow_gate, "B")
    snow_alpha = _expr(mat, unreal.MaterialExpressionMultiply, x + 3860, y + 620)
    mel.connect_material_expressions(presented_snow_gate, "", snow_alpha, "A")
    mel.connect_material_expressions(_const(mat, 1.0 if allow_snow else 0.0,
                                             x + 3700, y + 860), "", snow_alpha, "B")
    # A flat tint made accumulated snow read as a white gradient painted over the material.
    # Animated objects keep UV0 so the breakup follows their deformation. Static wrappers select
    # a dominant-axis absolute-world projection, avoiding stretched building UV islands up close.
    snow_texture_uv = _expr(mat, unreal.MaterialExpressionTextureCoordinate, x + 3860, y + 820)
    snow_world_projection = _expr(mat, unreal.MaterialExpressionScalarParameter, x + 3860, y + 900)
    snow_world_projection.set_editor_property("parameter_name", "SurfaceSnowWorldProjection")
    snow_world_projection.set_editor_property("default_value", 0.0)
    snow_breakup = _expr(mat, unreal.MaterialExpressionCustom, x + 4020, y + 760)
    snow_breakup.set_editor_property("description", "Stable granular snow breakup")
    snow_breakup.set_editor_property("output_type", unreal.CustomMaterialOutputType.CMOT_FLOAT1)
    breakup_inputs = []
    for input_name in ("UV", "WorldPos", "WorldNormal", "UseWorld", "Gate"):
        custom_input = unreal.CustomInput()
        custom_input.set_editor_property("input_name", input_name)
        breakup_inputs.append(custom_input)
    snow_breakup.set_editor_property("inputs", breakup_inputs)
    snow_breakup.set_editor_property("code", """
float3 W = abs(WorldNormal);
float2 Projected = W.z >= max(W.x, W.y) ? WorldPos.xy :
    (W.x >= W.y ? WorldPos.yz : WorldPos.xz);
float WorldBlend = saturate(UseWorld);
float2 StableUV = lerp(UV, Projected * 0.00065, WorldBlend);
if (Gate <= 0.001) return 1.0;

// Static surfaces use world projection; deforming surfaces remain stable in UV space. Both paths
// use shallow continuous islands so settled snow cannot expose grid cells, stripes, or hard holes.
if (WorldBlend > 0.5)
{
    float2 Q = Projected;
    float2 Warp = float2(
        sin(dot(Q, float2(0.0067, -0.0049)) +
            sin(dot(Q, float2(-0.0031, 0.0058))) * 0.55),
        sin(dot(Q, float2(-0.0043, 0.0071)) + 2.4 +
            sin(dot(Q, float2(0.0053, 0.0027))) * 0.48)) * 14.0;
    float2 R = Q + Warp;
    float A = sin(dot(R, float2(0.014, 0.009)) + 0.7);
    float B = sin(dot(R, float2(-0.019, 0.006)) + 2.1);
    float C = sin(dot(R, float2(0.027, -0.016)) + 3.4);
    float D = sin(dot(R, float2(-0.033, 0.025)) + 4.8);
    // Products of differently oriented waves form soft islands instead of exposing any one
    // wave as a rivulet or grid line. Keep the modulation shallow: settled snow is nearly solid.
    float Blob = saturate(0.5 + A * B * 0.20 + C * D * 0.12 +
                          sin(A * 1.7 + C * 2.3) * 0.06);
    float BlobShape = smoothstep(0.30, 0.70, Blob);
    float Footprint = max(length(ddx(R)), length(ddy(R)));
    float MidFade = 1.0 - smoothstep(35.0, 110.0, Footprint);
    return saturate(lerp(0.80, 1.0, lerp(0.5, BlobShape, MidFade)));
}

// The former cell-hashed UV breakup exposed squares on large skinned props (notably the
// Holtburg oven). This continuous low-contrast field stays deformation-stable without that grid.
float2 P = UV * 13.0;
float2 AnimatedWarp = float2(
    sin(dot(P, float2(0.73, -0.41)) + sin(P.y * 0.37) * 0.52),
    sin(dot(P, float2(-0.36, 0.69)) + 2.6 + sin(P.x * 0.43) * 0.47)) * 0.42;
float2 AnimatedR = P + AnimatedWarp;
float U0 = sin(dot(AnimatedR, float2(0.91, 0.37)) + 0.5);
float U1 = sin(dot(AnimatedR, float2(-0.58, 1.07)) + 1.9);
float U2 = sin(dot(AnimatedR, float2(1.31, -0.83)) + 3.2);
float U3 = sin(dot(AnimatedR, float2(-1.47, -0.62)) + 4.5);
float AnimatedBlob = saturate(0.5 + U0 * U1 * 0.19 + U2 * U3 * 0.11 +
                              sin(U0 * 1.8 + U2 * 2.1) * 0.05);
float AnimatedShape = smoothstep(0.28, 0.72, AnimatedBlob);
float AnimatedFootprint = max(length(ddx(AnimatedR)), length(ddy(AnimatedR)));
float AnimatedFade = 1.0 - smoothstep(0.45, 1.35, AnimatedFootprint);
return saturate(lerp(0.72, 1.0, lerp(0.5, AnimatedShape, AnimatedFade)));
""")
    mel.connect_material_expressions(snow_texture_uv, "", snow_breakup, "UV")
    mel.connect_material_expressions(absolute_pos, "", snow_breakup, "WorldPos")
    mel.connect_material_expressions(normal, "", snow_breakup, "WorldNormal")
    mel.connect_material_expressions(snow_world_projection, "", snow_breakup, "UseWorld")
    mel.connect_material_expressions(snow_alpha, "", snow_breakup, "Gate")
    textured_snow_alpha = _expr(mat, unreal.MaterialExpressionMultiply, x + 4180, y + 620)
    mel.connect_material_expressions(snow_alpha, "", textured_snow_alpha, "A")
    mel.connect_material_expressions(snow_breakup, "", textured_snow_alpha, "B")
    snow_tint_low = _expr(mat, unreal.MaterialExpressionConstant3Vector, x + 3060, y + 360)
    snow_tint_low.set_editor_property("constant", unreal.LinearColor(0.70, 0.76, 0.84, 1.0))
    snow_tint_high = _expr(mat, unreal.MaterialExpressionConstant3Vector, x + 3060, y + 440)
    snow_tint_high.set_editor_property("constant", unreal.LinearColor(0.88, 0.92, 0.98, 1.0))
    snow_tint = _expr(mat, unreal.MaterialExpressionLinearInterpolate, x + 3220, y + 360)
    mel.connect_material_expressions(snow_tint_low, "", snow_tint, "A")
    mel.connect_material_expressions(snow_tint_high, "", snow_tint, "B")
    mel.connect_material_expressions(snow_breakup, "", snow_tint, "Alpha")
    retained_snow = _expr(mat, unreal.MaterialExpressionLinearInterpolate, x + 3380, y + 420)
    mel.connect_material_expressions(runoff_color, "", retained_snow, "A")
    mel.connect_material_expressions(snow_tint, "", retained_snow, "B")
    mel.connect_material_expressions(_const(mat, 0.90, x + 3220, y + 520), "",
                                     retained_snow, "Alpha")
    snowed_color = _expr(mat, unreal.MaterialExpressionLinearInterpolate, x + 4340, y + 420)
    mel.connect_material_expressions(runoff_color, "", snowed_color, "A")
    mel.connect_material_expressions(retained_snow, "", snowed_color, "B")
    mel.connect_material_expressions(textured_snow_alpha, "", snowed_color, "Alpha")
    snowed_roughness = _expr(mat, unreal.MaterialExpressionLinearInterpolate, x + 4340, y + 700)
    mel.connect_material_expressions(final_roughness, "", snowed_roughness, "A")
    mel.connect_material_expressions(_const(mat, 0.88, x + 4180, y + 820), "",
                                     snowed_roughness, "B")
    mel.connect_material_expressions(textured_snow_alpha, "", snowed_roughness, "Alpha")

    # Developer-only final-output diagnostics. Mode 1 proves that the resolved physical family
    # reached the compiled material. Modes 2/3 expose the exact wet/snow gates as black-to-magenta,
    # avoiding any ambiguity from scene lighting or plausible-looking response values.
    debug_mode = _expr(mat, unreal.MaterialExpressionCollectionParameter, x + 3700, y + 420)
    debug_mode.set_editor_property("collection", unreal.load_asset(
        "/Game/Mattekar/RuntimeContent/MPC_AcWeather.MPC_AcWeather"))
    debug_mode.set_editor_property("parameter_name", "SurfaceDebugMode")
    debug_identity = _expr(mat, unreal.MaterialExpressionVectorParameter, x + 3700, y + 500)
    debug_identity.set_editor_property("parameter_name", "SurfaceDebugColor")
    debug_identity.set_editor_property("default_value", unreal.LinearColor(1.0, 1.0, 0.0, 1.0))
    debug_output = _expr(mat, unreal.MaterialExpressionCustom, x + 3900, y + 420)
    debug_output.set_editor_property("description", "Surface identity and response diagnostic")
    debug_output.set_editor_property("output_type", unreal.CustomMaterialOutputType.CMOT_FLOAT3)
    debug_inputs = []
    for input_name in ("BaseColor", "IdentityColor", "WetGate", "SnowGate", "RunoffGate", "Mode"):
        custom_input = unreal.CustomInput()
        custom_input.set_editor_property("input_name", input_name)
        debug_inputs.append(custom_input)
    debug_output.set_editor_property("inputs", debug_inputs)
    debug_output.set_editor_property("code", """
float M = floor(clamp(Mode, 0.0, 8.0) + 0.5);
if (M < 0.5) return BaseColor;
if (M < 1.5) return IdentityColor.rgb;
if (M > 7.5) return float3(saturate(RunoffGate), 0.0, saturate(RunoffGate));
if (M > 3.5) return BaseColor;
float Gate = M < 2.5 ? WetGate : SnowGate;
Gate = saturate(Gate);
return float3(Gate, 0.0, Gate);
""")
    mel.connect_material_expressions(snowed_color, "", debug_output, "BaseColor")
    mel.connect_material_expressions(debug_identity, "", debug_output, "IdentityColor")
    mel.connect_material_expressions(oriented_response, "", debug_output, "WetGate")
    mel.connect_material_expressions(textured_snow_alpha, "", debug_output, "SnowGate")
    mel.connect_material_expressions(runoff_visual, "", debug_output, "RunoffGate")
    mel.connect_material_expressions(debug_mode, "", debug_output, "Mode")

    # Low retains the material-aware wet response and a flat history-derived snow layer, while
    # High/Ultra select the full runoff/rain-ring/textured-snow path. Ultra's separately allocated
    # shell/displacement work remains owned by the runtime policy; the surface parent deliberately
    # shares High's compiled response branch.
    low_snow_color = _expr(mat, unreal.MaterialExpressionLinearInterpolate, x + 4500, y + 300)
    mel.connect_material_expressions(textured_wet_color, "", low_snow_color, "A")
    mel.connect_material_expressions(snow_tint, "", low_snow_color, "B")
    mel.connect_material_expressions(presented_snow_gate, "", low_snow_color, "Alpha")
    low_snow_roughness = _expr(mat, unreal.MaterialExpressionLinearInterpolate, x + 4500, y + 620)
    mel.connect_material_expressions(roughness, "", low_snow_roughness, "A")
    mel.connect_material_expressions(_const(mat, 0.88, x + 4340, y + 820), "",
                                     low_snow_roughness, "B")
    mel.connect_material_expressions(presented_snow_gate, "", low_snow_roughness, "Alpha")
    tier_color = _static_switch(mat, "SurfaceTierHigh", debug_output, low_snow_color,
                                x + 4680, y + 360)
    tier_roughness = _static_switch(mat, "SurfaceTierHigh", snowed_roughness,
                                    low_snow_roughness, x + 4680, y + 660)
    neutral_normal = _expr(mat, unreal.MaterialExpressionConstant3Vector, x + 4500, y + 980)
    neutral_normal.set_editor_property("constant", unreal.LinearColor(0.0, 0.0, 1.0, 1.0))
    tier_normal = _static_switch(mat, "SurfaceTierHigh", water_normal, neutral_normal,
                                 x + 4680, y + 980)

    dry_roughness = dry_roughness_param
    dry_specular = _expr(mat, unreal.MaterialExpressionScalarParameter, x + 4680, y + 1180)
    dry_specular.set_editor_property("parameter_name", "SurfaceDrySpecular")
    dry_specular.set_editor_property("default_value", 0.0)
    dry_specular = dry_specular_source or dry_specular
    # The weather response only adds specular when damp or pooled; an authored dry specular floors it.
    specular_with_dry = _expr(mat, unreal.MaterialExpressionMax, x + 4680, y + 860)
    mel.connect_material_expressions(specular, "", specular_with_dry, "A")
    mel.connect_material_expressions(dry_specular, "", specular_with_dry, "B")
    out_color = _static_switch(mat, "SurfaceTierEnabled", tier_color, base_color,
                               x + 4860, y + 360)
    out_roughness = _static_switch(mat, "SurfaceTierEnabled", tier_roughness, dry_roughness,
                                   x + 4860, y + 660)
    out_specular = _static_switch(mat, "SurfaceTierEnabled", specular_with_dry, dry_specular,
                                  x + 4860, y + 820)
    out_normal = _static_switch(mat, "SurfaceTierEnabled", tier_normal, neutral_normal,
                                x + 4860, y + 980)
    mel.connect_material_property(out_color, "", mp.MP_BASE_COLOR)
    mel.connect_material_property(out_roughness, "", mp.MP_ROUGHNESS)
    mel.connect_material_property(out_specular, "", mp.MP_SPECULAR)
    mel.connect_material_property(out_normal, "", mp.MP_NORMAL)
    return response
