"""Build project-authored master materials used by editorless runtime content."""

import importlib
import os
import sys

import unreal

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from material_graph_edit import batch, quiet, clear_expressions


MATERIAL_DIR = "/Game/Mattekar/RuntimeContent"
MATERIALS = (
    ("M_RuntimeContentSurface", unreal.BlendMode.BLEND_MASKED),
    ("M_RuntimeContentOpaque", unreal.BlendMode.BLEND_OPAQUE),
    ("M_RuntimeContentTranslucent", unreal.BlendMode.BLEND_TRANSLUCENT),
    ("M_RuntimeContentAdditive", unreal.BlendMode.BLEND_ADDITIVE),
    ("M_RuntimeParticleOpaque", unreal.BlendMode.BLEND_OPAQUE),
    ("M_RuntimeParticleMasked", unreal.BlendMode.BLEND_MASKED),
    ("M_RuntimeParticleTranslucent", unreal.BlendMode.BLEND_TRANSLUCENT),
    ("M_RuntimeParticleAdditive", unreal.BlendMode.BLEND_ADDITIVE),
    ("M_RuntimeParticleClip", unreal.BlendMode.BLEND_ALPHA_COMPOSITE),
    ("M_RuntimeParticleClipAlpha", unreal.BlendMode.BLEND_TRANSLUCENT),
    ("M_RuntimeParticleClipAdditive", unreal.BlendMode.BLEND_ADDITIVE),
    ("M_RuntimeParticleClipFading", unreal.BlendMode.BLEND_TRANSLUCENT),
)


def expression(material, expression_class, x, y):
    return unreal.MaterialEditingLibrary.create_material_expression(
        material, expression_class, x, y
    )


def scalar(material, name, value, x, y):
    node = expression(material, unreal.MaterialExpressionScalarParameter, x, y)
    node.set_editor_property("parameter_name", name)
    node.set_editor_property("default_value", value)
    return node


def connect(editing, source, source_output, target, target_input):
    if not editing.connect_material_expressions(
        source, source_output, target, target_input
    ):
        raise RuntimeError(
            f"could not connect {source.get_class().get_name()}:{source_output or '<default>'} "
            f"to {target.get_class().get_name()}:{target_input or '<default>'}"
        )


def connect_property(editing, source, source_output, material_property):
    if not editing.connect_material_property(
        source, source_output, material_property
    ):
        raise RuntimeError(
            f"could not connect {source.get_class().get_name()}:{source_output or '<default>'} "
            f"to {material_property}"
        )


def camera_facing_world_normal(material, world_normal, x, y):
    """The same world-space vector, flipped onto the side of the triangle the camera sees
    (surface_weather_graph.visible_side_normal). Self-correcting, so it does not matter whether
    the input already carries the engine's two-sided flip; also normalises, so the wet-normal
    Transform output need not be unit length. See the MP_NORMAL block in build_material for why
    AC geometry needs this instead of any winding-based rule."""
    import surface_weather_graph

    return surface_weather_graph.visible_side_normal(material, world_normal, x, y)


def compose_surface_weather(material, diffuse):
    """Runtime world masters must consume the streamer's existing weather bindings."""
    import surface_weather_graph

    root = MATERIAL_DIR
    for dependency in ("MPC_AcWeather", "MPC_AcWorld", "T_AcCoverageDefault"):
        if unreal.load_asset(f"{root}/{dependency}") is None:
            raise RuntimeError(f"runtime surface weather requires {dependency}")
    editing = unreal.MaterialEditingLibrary
    surface_weather_graph.compose_wet_only(
        material, diffuse, "", f"{root}/MF_AcSurfaceWeather",
        f"{root}/MPC_AcWorld", f"{root}/T_AcCoverageDefault", x=600, y=0)
    # The weather graph replaces MP_NORMAL with its wet normal, authored in TANGENT space.
    # Bring it to world space and re-apply the camera-facing rule (see build_material) so
    # the perturbed normal still faces the viewer; the material itself outputs world-space
    # normals (bTangentSpaceNormal = False).
    wet_normal = editing.get_material_property_input_node(material, unreal.MaterialProperty.MP_NORMAL)
    to_world = expression(material, unreal.MaterialExpressionTransform, 5600, 980)
    to_world.set_editor_property("transform_source_type", unreal.MaterialVectorCoordTransformSource.TRANSFORMSOURCE_TANGENT)
    to_world.set_editor_property("transform_type", unreal.MaterialVectorCoordTransform.TRANSFORM_WORLD)
    connect(editing, wet_normal, "", to_world, "")
    facing_normal = camera_facing_world_normal(material, to_world, 5800, 980)
    connect_property(editing, facing_normal, "", unreal.MaterialProperty.MP_NORMAL)


def gamma_space_add(material, editing, source, stack, x, y):
    """Retail's additive blend, as a contribution in display-linear units (#4097, #4881).

    Retail adds SRCALPHA * texel into an sRGB-encoded (gamma-space) framebuffer, so a surface's
    visible contribution depends on the pixel behind it. This approximates that add against the
    opaque scene behind: with D the exposed (display-linear, pre-tonemap) scene colour and s the
    encoded, coverage-weighted source, the contribution is (D^(1/2.2) + s)^2.2 - D; the caller
    returns it to scene units with an EyeAdaptationInverse. A dim warm glow therefore stays as dim
    and as warm as retail over a dark wall instead of being lifted into a grey veil, and a dark
    texel meant to glow over a lit floor stays visible instead of vanishing. Retail also clamps its
    framebuffer at 1; here the film tone curve runs AFTER this add, so nothing is clamped and the
    tonemapper's shoulder saturates bright cores instead (a clamp on pre-tonemap D would zero the
    contribution over bright HDR pixels the curve still shows below white).

    Every surface only sees the OPAQUE scene, so K equal surfaces stacked over a pixel (a flame's
    quads, a portal swirl) would sum per-surface increments far smaller than retail's add of the
    summed sources. stack is K (at least 1): each contributes ((D^(1/2.2) + K*s)^2.2 - D) / K, the
    same add for a lone surface (K = 1) and for K equal overlapping ones."""
    behind = expression(material, unreal.MaterialExpressionSceneColor, x, y)
    exposure = expression(material, unreal.MaterialExpressionEyeAdaptation, x, y + 100)
    behind_rgb = expression(material, unreal.MaterialExpressionComponentMask, x + 150, y)
    for channel, keep in (("r", True), ("g", True), ("b", True), ("a", False)):
        behind_rgb.set_editor_property(channel, keep)
    connect(editing, behind, "", behind_rgb, "")
    behind_exposed = expression(material, unreal.MaterialExpressionMultiply, x + 300, y)
    connect(editing, behind_rgb, "", behind_exposed, "A")
    connect(editing, exposure, "", behind_exposed, "B")
    behind_display = expression(material, unreal.MaterialExpressionMax, x + 450, y)
    behind_display.set_editor_property("const_b", 0.0)
    connect(editing, behind_exposed, "", behind_display, "A")
    behind_encoded = expression(material, unreal.MaterialExpressionPower, x + 600, y)
    behind_encoded.set_editor_property("const_exponent", 1.0 / 2.2)
    connect(editing, behind_display, "", behind_encoded, "Base")
    stacked_source = expression(material, unreal.MaterialExpressionMultiply, x + 450, y - 100)
    connect(editing, source, "", stacked_source, "A")
    connect(editing, stack, "", stacked_source, "B")
    composed = expression(material, unreal.MaterialExpressionAdd, x + 750, y - 200)
    connect(editing, behind_encoded, "", composed, "A")
    connect(editing, stacked_source, "", composed, "B")
    composed_linear = expression(material, unreal.MaterialExpressionPower, x + 900, y - 200)
    composed_linear.set_editor_property("const_exponent", 2.2)
    connect(editing, composed, "", composed_linear, "Base")
    stack_added = expression(material, unreal.MaterialExpressionSubtract, x + 1050, y - 200)
    connect(editing, composed_linear, "", stack_added, "A")
    connect(editing, behind_display, "", stack_added, "B")
    gamma_added = expression(material, unreal.MaterialExpressionDivide, x + 1200, y - 200)
    connect(editing, stack_added, "", gamma_added, "A")
    connect(editing, stack, "", gamma_added, "B")
    return gamma_added


def build_material(name, blend_mode, dissolve=False):
    particle = name.startswith("M_RuntimeParticle")
    clip_bucket = name.startswith("M_RuntimeParticleClip")
    clip_test = clip_bucket and name != "M_RuntimeParticleClipFading"
    path = f"{MATERIAL_DIR}/{name}.{name}"
    tools = unreal.AssetToolsHelpers.get_asset_tools()
    material = unreal.load_asset(path)
    if material is not None and not isinstance(material, unreal.Material):
        raise RuntimeError(f"{path} exists but is not a Material")
    if material is None:
        material = tools.create_asset(
            name, MATERIAL_DIR, unreal.Material, unreal.MaterialFactoryNew()
        )
    else:
        clear_expressions(material)
    if material is None:
        raise RuntimeError(f"could not create {path}")
    # One batch: the graph compiles once, complete, when it ends (#2547).
    with batch(material):
        editing = unreal.MaterialEditingLibrary
        prop = unreal.MaterialProperty

        texture = expression(
            material, unreal.MaterialExpressionTextureSampleParameter2D, -420, -120
        )
        texture.set_editor_property("parameter_name", "BaseColor")
        if particle:
            # The solid-color path still compiles this sample. Give it a valid neutral
            # texture; a dynamic HasTexture=0 does not remove an unbound sampler.
            neutral = unreal.load_asset("/Engine/EngineResources/WhiteSquareTexture")
            if neutral is None:
                raise RuntimeError("particle masters require the engine white texture")
            texture.set_editor_property("texture", neutral)
        coordinates = expression(material, unreal.MaterialExpressionTextureCoordinate, -1080, -120)
        if not particle:
            # Retail texture scrolling (the TextureVelocity hook: the Mag-Ma! lava floor, the acid
            # sheets). Retail adds a wrapping offset to the mesh's own UVs each tick; here the offset
            # is frac(Time x rate), the per-primitive rate in custom primitive data 8/9
            # (AcTextureScroll), so scrolling never writes the material instances meshes share.
            # Applied to retail's UVs, before the V flip below. Unset primitives read 0: no motion.
            u_rate = scalar(material, "TextureScrollU", 0.0, -1500, -260)
            u_rate.set_editor_property("use_custom_primitive_data", True)
            u_rate.set_editor_property("primitive_data_index", 8)
            v_rate = scalar(material, "TextureScrollV", 0.0, -1500, -180)
            v_rate.set_editor_property("use_custom_primitive_data", True)
            v_rate.set_editor_property("primitive_data_index", 9)
            rate = expression(material, unreal.MaterialExpressionAppendVector, -1360, -220)
            connect(editing, u_rate, "", rate, "A")
            connect(editing, v_rate, "", rate, "B")
            clock = expression(material, unreal.MaterialExpressionTime, -1360, -300)
            travel = expression(material, unreal.MaterialExpressionMultiply, -1240, -260)
            connect(editing, clock, "", travel, "A")
            connect(editing, rate, "", travel, "B")
            offset = expression(material, unreal.MaterialExpressionFrac, -1140, -260)
            connect(editing, travel, "", offset, "")
            scrolled = expression(material, unreal.MaterialExpressionAdd, -1000, -200)
            connect(editing, coordinates, "", scrolled, "A")
            connect(editing, offset, "", scrolled, "B")
            coordinates = scrolled
        u_mask = expression(material, unreal.MaterialExpressionComponentMask, -920, -180)
        u_mask.set_editor_property("r", True)
        u_mask.set_editor_property("g", False)
        u_mask.set_editor_property("b", False)
        u_mask.set_editor_property("a", False)
        v_mask = expression(material, unreal.MaterialExpressionComponentMask, -920, -40)
        v_mask.set_editor_property("r", False)
        v_mask.set_editor_property("g", True)
        v_mask.set_editor_property("b", False)
        v_mask.set_editor_property("a", False)
        one_minus_v = expression(material, unreal.MaterialExpressionOneMinus, -760, -40)
        select_v = expression(material, unreal.MaterialExpressionLinearInterpolate, -700, 40)
        flip_parameter = scalar(material, "VFlip", 1.0, -920, 100)
        flipped = expression(material, unreal.MaterialExpressionAppendVector, -600, -120)
        connect(editing, coordinates, "", u_mask, "")
        connect(editing, coordinates, "", v_mask, "")
        connect(editing, v_mask, "", one_minus_v, "")
        connect(editing, v_mask, "", select_v, "A")
        connect(editing, one_minus_v, "", select_v, "B")
        connect(editing, flip_parameter, "", select_v, "Alpha")
        connect(editing, u_mask, "", flipped, "A")
        connect(editing, select_v, "", flipped, "B")
        connect(editing, flipped, "", texture, "UVs")

        factor = expression(material, unreal.MaterialExpressionVectorParameter, -420, 80)
        factor.set_editor_property("parameter_name", "BaseColorFactor")
        factor.set_editor_property("default_value", unreal.LinearColor(1.0, 1.0, 1.0, 1.0))
        has_texture = scalar(material, "HasTexture", 1.0, -420, 180)
        surface = expression(material, unreal.MaterialExpressionLinearInterpolate, -180, 0)
        connect(editing, factor, "", surface, "A")
        connect(editing, texture, "", surface, "B")
        connect(editing, has_texture, "", surface, "Alpha")

        diffuse_scale = scalar(material, "DiffuseScale", 1.0, -180, 180)
        diffuse = expression(material, unreal.MaterialExpressionMultiply, 40, 0)
        connect(editing, surface, "", diffuse, "A")
        connect(editing, diffuse_scale, "", diffuse, "B")
        connect_property(editing, diffuse, "", prop.MP_BASE_COLOR)

        emissive_scale = scalar(material, "EmissiveScale", 0.0, -180, 280)
        # Per-PRIMITIVE fixture glow (custom primitive data float 0, additive with the authored
        # EmissiveScale instance parameter). Light-owning fixture housings are lit through this
        # so the treatment never mutates materials -- world meshes share cached weather-wrapper
        # MIDs, and an instance-parameter write there would glow every mesh sharing the wrapper
        # while clobbering authored emissive overrides. Unset primitives fall back to the
        # parameter default (0), so non-fixture meshes are unaffected.
        fixture_boost = scalar(material, "FixtureEmissiveBoost", 0.0, -400, 340)
        fixture_boost.set_editor_property("use_custom_primitive_data", True)
        fixture_boost.set_editor_property("primitive_data_index", 0)
        # Per-PRIMITIVE interior cell ambient (custom primitive data float 1). Retail lights
        # every interior cell by its own constant ambient, independent of the day/night curve;
        # the streamer writes this onto interior EnvCell geometry (shells + furniture) so the
        # room self-lights like retail while the outdoors seen through the doorway keeps the
        # true time-of-day (a global-SkyLight floor was tried first and made night look like
        # day through every door). Albedo-shaped like the rest of the emissive path, and unset
        # primitives fall back to the parameter default (0): outdoor meshes are unaffected.
        interior_ambient = scalar(material, "InteriorCellAmbient", 0.0, -400, 410)
        interior_ambient.set_editor_property("use_custom_primitive_data", True)
        interior_ambient.set_editor_property("primitive_data_index", 1)
        boost_total = expression(material, unreal.MaterialExpressionAdd, -290, 375)
        connect(editing, fixture_boost, "", boost_total, "A")
        connect(editing, interior_ambient, "", boost_total, "B")
        emissive_total = expression(material, unreal.MaterialExpressionAdd, -180, 340)
        connect(editing, emissive_scale, "", emissive_total, "A")
        connect(editing, boost_total, "", emissive_total, "B")
        emissive = expression(material, unreal.MaterialExpressionMultiply, 40, 100)
        connect(editing, surface, "", emissive, "A")
        connect(editing, emissive_total, "", emissive, "B")
        connect_property(editing, emissive, "", prop.MP_EMISSIVE_COLOR)

        factor_alpha = scalar(material, "BaseAlphaFactor", 1.0, -180, -120)
        alpha = expression(material, unreal.MaterialExpressionLinearInterpolate, 0, -160)
        opacity_scale = scalar(material, "OpacityScale", 1.0, 0, -300)
        opacity = expression(material, unreal.MaterialExpressionMultiply, 360, -140)
        connect(editing, factor_alpha, "", alpha, "A")
        connect(editing, texture, "A", alpha, "B")
        connect(editing, has_texture, "", alpha, "Alpha")
        if particle:
            decode_inverse = scalar(material, "DecodeInvertedAlpha", 0.0, -400, -650)
            source_alpha = expression(material, unreal.MaterialExpressionOneMinus, -180, -650)
            decoded_alpha = expression(material, unreal.MaterialExpressionLinearInterpolate, 0, -650)
            connect(editing, texture, "A", source_alpha, "")
            connect(editing, texture, "A", decoded_alpha, "A")
            connect(editing, source_alpha, "", decoded_alpha, "B")
            connect(editing, decode_inverse, "", decoded_alpha, "Alpha")
            connect(editing, decoded_alpha, "", alpha, "B")
        connect(editing, alpha, "", opacity, "A")
        connect(editing, opacity_scale, "", opacity, "B")
        if particle:
            # Independent primitive alpha: indices 0/1 already mean fixture glow/cell ambient.
            life = scalar(material, "ParticleOpacity", 1.0, 160, -400)
            life.set_editor_property("use_custom_primitive_data", True)
            life.set_editor_property("primitive_data_index", 2)
            faded = expression(material, unreal.MaterialExpressionMultiply, 500, -140)
            connect(editing, opacity, "", faded, "A")
            connect(editing, life, "", faded, "B")
            inverse_blend = scalar(material, "InverseAlphaBlend", 0.0, 360, -750)
            inverse_faded = expression(material, unreal.MaterialExpressionOneMinus, 650, -140)
            connect(editing, faded, "", inverse_faded, "")
            if blend_mode != unreal.BlendMode.BLEND_ADDITIVE or clip_bucket:
                blend_alpha = expression(material, unreal.MaterialExpressionLinearInterpolate, 800, -140)
                connect(editing, faded, "", blend_alpha, "A")
                connect(editing, inverse_faded, "", blend_alpha, "B")
                connect(editing, inverse_blend, "", blend_alpha, "Alpha")
                connect_property(editing, blend_alpha, "", prop.MP_OPACITY)
            threshold = scalar(material, "MaskThreshold", 100.0 / 255.0, 180, -500)
            mask = expression(material, unreal.MaterialExpressionIf, 500, -300)
            zero = expression(material, unreal.MaterialExpressionConstant, 300, -450)
            one = expression(material, unreal.MaterialExpressionConstant, 300, -500)
            one.set_editor_property("r", 1.0)
            mask.set_editor_property("equals_threshold", 0.0)
            connect(editing, opacity, "", mask, "A")
            connect(editing, threshold, "", mask, "B")
            connect(editing, one, "", mask, "A > B")
            connect(editing, one, "", mask, "A == B")
            connect(editing, zero, "", mask, "A < B")
            connect_property(editing, mask, "", prop.MP_OPACITY_MASK)
            exposure = expression(material, unreal.MaterialExpressionEyeAdaptationInverse, 300, 340)
            exposed = expression(material, unreal.MaterialExpressionMultiply, 560, 100)
            connect(editing, emissive, "", exposed, "A")
            connect(editing, exposure, "", exposed, "B")
            connect_property(editing, exposed, "", prop.MP_EMISSIVE_COLOR)
            if clip_test:
                # D3D9 GEQUAL compares an 8-bit alpha reference. Preserve accepted
                # fractional coverage for blending; discarded pixels must not write depth.
                coverage = blend_alpha
                if blend_mode == unreal.BlendMode.BLEND_ADDITIVE:
                    source_blend = scalar(material, "SourceAlphaBlend", 1.0, 800, -850)
                    coverage = expression(material, unreal.MaterialExpressionLinearInterpolate, 980, -140)
                    connect(editing, one, "", coverage, "A")
                    connect(editing, blend_alpha, "", coverage, "B")
                    connect(editing, source_blend, "", coverage, "Alpha")
                tested = expression(material, unreal.MaterialExpressionCustom, 1180, -140)
                tested.set_editor_property("output_type", unreal.CustomMaterialOutputType.CMOT_FLOAT1)
                inputs = []
                for input_name in ("SourceAlpha", "Threshold", "Coverage"):
                    item = unreal.CustomInput()
                    item.set_editor_property("input_name", input_name)
                    inputs.append(item)
                tested.set_editor_property("inputs", inputs)
                tested.set_editor_property("code", "clip(floor(SourceAlpha * 255.0 + 0.5) - floor(Threshold * 255.0 + 0.5)); return Coverage;")
                connect(editing, faded, "", tested, "SourceAlpha")
                connect(editing, threshold, "", tested, "Threshold")
                connect(editing, coverage, "", tested, "Coverage")
                connect_property(editing, tested, "", prop.MP_OPACITY)
            if blend_mode == unreal.BlendMode.BLEND_ADDITIVE and not clip_bucket:
                # Retail's gamma-space add (gamma_space_add). StackDepth K (custom primitive data
                # 5, from the emitter's expected overlap) stands for the quads stacked over a pixel.
                # Every additive binding takes this add: a plain linear sum matches retail only over
                # black and hid dim puffs over lit scenes (#4097).
                ramp_power = expression(material, unreal.MaterialExpressionPower, 180, 520)
                ramp_power.set_editor_property("const_exponent", 2.2)
                connect(editing, life, "", ramp_power, "Base")
                textured = expression(material, unreal.MaterialExpressionMultiply, 350, 420)
                connect(editing, surface, "", textured, "A")
                connect(editing, opacity, "", textured, "B")
                ramped = expression(material, unreal.MaterialExpressionMultiply, 500, 420)
                connect(editing, textured, "", ramped, "A")
                connect(editing, ramp_power, "", ramped, "B")
                encoded = expression(material, unreal.MaterialExpressionPower, 350, 900)
                encoded.set_editor_property("const_exponent", 1.0 / 2.2)
                connect(editing, surface, "", encoded, "Base")
                source = expression(material, unreal.MaterialExpressionMultiply, 500, 900)
                connect(editing, encoded, "", source, "A")
                connect(editing, faded, "", source, "B")
                stack_depth = scalar(material, "StackDepth", 1.0, 350, 1300)
                stack_depth.set_editor_property("use_custom_primitive_data", True)
                stack_depth.set_editor_property("primitive_data_index", 5)
                stack = expression(material, unreal.MaterialExpressionMax, 500, 1300)
                stack.set_editor_property("const_b", 1.0)
                connect(editing, stack_depth, "", stack, "A")
                gamma_added = gamma_space_add(material, editing, source, stack, 200, 1100)
                boost = scalar(material, "Boost", 1.0, 500, 680)
                boosted = expression(material, unreal.MaterialExpressionMultiply, 1250, 420)
                connect(editing, gamma_added, "", boosted, "A")
                connect(editing, boost, "", boosted, "B")
                # InvAlpha is (1 - texture_alpha * material_alpha), not a faded
                # pre-inverted texture. Keep the existing ordinary-additive HDR
                # calibration untouched; inverse surfaces use the native equation.
                inverse_color = expression(material, unreal.MaterialExpressionMultiply, 800, 760)
                additive_color = expression(material, unreal.MaterialExpressionLinearInterpolate, 960, 760)
                connect(editing, surface, "", inverse_color, "A")
                connect(editing, inverse_faded, "", inverse_color, "B")
                connect(editing, boosted, "", additive_color, "A")
                connect(editing, inverse_color, "", additive_color, "B")
                connect(editing, inverse_blend, "", additive_color, "Alpha")
                # The lit contribution must fade too: additive blending below uses opacity 1. It is
                # albedo, lit and exposed by the renderer, so it takes the scene-linear coverage-
                # weighted colour, never the display-space gamma-add delta the emissive carries.
                lit_linear = expression(material, unreal.MaterialExpressionMultiply, 800, 600)
                connect(editing, ramped, "", lit_linear, "A")
                connect(editing, boost, "", lit_linear, "B")
                lit_color = expression(material, unreal.MaterialExpressionLinearInterpolate, 960, 620)
                connect(editing, lit_linear, "", lit_color, "A")
                connect(editing, inverse_color, "", lit_color, "B")
                connect(editing, inverse_blend, "", lit_color, "Alpha")
                lit = expression(material, unreal.MaterialExpressionMultiply, 1100, 540)
                connect(editing, lit_color, "", lit, "A")
                connect(editing, diffuse_scale, "", lit, "B")
                connect_property(editing, lit, "", prop.MP_BASE_COLOR)
                luminous = expression(material, unreal.MaterialExpressionMultiply, 960, 420)
                connect(editing, additive_color, "", luminous, "A")
                connect(editing, emissive_total, "", luminous, "B")
                connect(editing, luminous, "", exposed, "A")
                # Opacity was baked into emissive above; do not multiply it again in blending.
                connect_property(editing, one, "", prop.MP_OPACITY)
        elif dissolve:
            # Camera-proximity / portal crossfade twin. MASKED + temporal dither (not true alpha): the
            # per-pixel coverage = cutout * (1 - AcDissolve) drives a NaN-safe golden-ratio temporal
            # dither (see surface_weather_graph.build_dissolve_dither) that clips whole pixels, so the
            # pass WRITES DEPTH exactly like the opaque character. That removes the see-through --
            # translucency cannot self-occlude AC's single-quad shells, so the face bled through the back
            # of the head -- at the cost of a dither the temporal upscaler resolves. ApplyMeshDissolve
            # drives AcDissolve each frame; every other param is copied from the live MID.
            import surface_weather_graph
            ac_dissolve = scalar(material, "AcDissolve", 0.0, 200, -260)
            dissolve_keep = expression(material, unreal.MaterialExpressionOneMinus, 360, -260)
            connect(editing, ac_dissolve, "", dissolve_keep, "")
            coverage = expression(material, unreal.MaterialExpressionMultiply, 520, -140)
            connect(editing, opacity, "", coverage, "A")
            connect(editing, dissolve_keep, "", coverage, "B")
            dither = surface_weather_graph.build_dissolve_dither(material, coverage)
            connect_property(editing, dither, "", prop.MP_OPACITY_MASK)
        elif blend_mode == unreal.BlendMode.BLEND_ADDITIVE:
            # A retail model's additive surface (#4881: the glowing skeleton remains, the Bak'tshay's
            # glow, ...) takes the same gamma-space add as an additive particle; added linearly, a
            # dark texel meant to glow over the floor all but vanished. Retail draws it as texel *
            # min(1, light + luminosity), and nearly every one is luminous (luminosity 1): the unlit
            # texel, which light cannot raise further. So it is drawn unlit, all of it through the
            # gamma-space add, scaled like a particle's by its EmissiveScale (the binding gives every
            # additive surface at least 1, so the one Setup at luminosity 0 is drawn this way too, an
            # approximation) and the fixture boost. Interior cell ambient is light, which a luminous
            # surface does not take, so it stays out.
            encoded = expression(material, unreal.MaterialExpressionPower, 360, 700)
            encoded.set_editor_property("const_exponent", 1.0 / 2.2)
            connect(editing, surface, "", encoded, "Base")
            source = expression(material, unreal.MaterialExpressionMultiply, 500, 700)
            connect(editing, encoded, "", source, "A")
            connect(editing, opacity, "", source, "B")
            one = expression(material, unreal.MaterialExpressionConstant, 500, 1300)
            one.set_editor_property("r", 1.0)
            gamma_added = gamma_space_add(material, editing, source, one, 200, 1100)
            additive_scale = expression(material, unreal.MaterialExpressionAdd, 1250, 760)
            connect(editing, emissive_scale, "", additive_scale, "A")
            connect(editing, fixture_boost, "", additive_scale, "B")
            scaled = expression(material, unreal.MaterialExpressionMultiply, 1400, 860)
            connect(editing, gamma_added, "", scaled, "A")
            connect(editing, additive_scale, "", scaled, "B")
            exposure = expression(material, unreal.MaterialExpressionEyeAdaptationInverse, 1400, 1000)
            exposed = expression(material, unreal.MaterialExpressionMultiply, 1550, 900)
            connect(editing, scaled, "", exposed, "A")
            connect(editing, exposure, "", exposed, "B")
            connect_property(editing, exposed, "", prop.MP_EMISSIVE_COLOR)
            unlit = expression(material, unreal.MaterialExpressionConstant, 650, 540)
            unlit.set_editor_property("r", 0.0)
            connect_property(editing, unlit, "", prop.MP_BASE_COLOR)
            # Coverage is in both halves already; the additive blend must not apply it again.
            connect_property(editing, one, "", prop.MP_OPACITY)
        else:
            connect_property(editing, opacity, "", prop.MP_OPACITY)
            connect_property(editing, opacity, "", prop.MP_OPACITY_MASK)

        # Runtime geometry, including particle Gfx meshes, carries explicit authored sides and uses
        # backface culling, as retail does (re/offsets/render-depth-state.md).
        # UE already flips the tangent-basis normal on back faces of a
        # two-sided material; multiplying by TwoSidedSign again (the previous version of this
        # block) cancelled that flip and froze every face's shading normal to its authored
        # direction -- correct from inside the room it was authored for, wrong from anywhere else.
        # That is what lit the neighbour's copy of a shared dungeon wall from the wrong room
        # (issue #1425, measured live with ac.EnvCellDepthProbe / ac.ActorNormalProbe).
        # Winding-independent rule instead: face the viewer, in WORLD space. A tangent-space
        # (0, 0, sign) is not enough: on GPU-skinned meshes with inverted winding the
        # VertexNormalWS node and the tangent basis the output is transformed through disagree
        # by the very flip being corrected (measured: statues and golems still 90-99% facing
        # away with the tangent-space form, 1-6% with this one). Emitting VertexNormalWS flipped
        # onto the side of the rasterized triangle the camera sees sidesteps the basis entirely,
        # whichever way the triangle was wound and whichever normal the vertex factory handed
        # us. The side comes from the triangle's plane, not from the smoothed normal itself:
        # testing the normal against the camera flipped leaning floor normals into the floor
        # (camera-following dark ellipses). Requires bTangentSpaceNormal = False (below).
        normal = camera_facing_world_normal(
            material, expression(material, unreal.MaterialExpressionVertexNormalWS, -420, 380),
            -180, 400)
        connect_property(editing, normal, "", prop.MP_NORMAL)
        quiet(material, "tangent_space_normal", False)

        roughness = expression(material, unreal.MaterialExpressionConstant, 40, 220)
        roughness.set_editor_property("r", 1.0)
        connect_property(editing, roughness, "", prop.MP_ROUGHNESS)
        specular = expression(material, unreal.MaterialExpressionConstant, 40, 280)
        specular.set_editor_property("r", 0.0)
        connect_property(editing, specular, "", prop.MP_SPECULAR)

        if name in ("M_RuntimeContentSurface", "M_RuntimeContentOpaque",
                    "M_RuntimeContentSurfaceDissolve"):
            compose_surface_weather(material, diffuse)

        quiet(material, "blend_mode", blend_mode)
        if clip_bucket:
            quiet(material, "translucency_pass", unreal.MaterialTranslucencyPass.MTP_BEFORE_STANDARD)
            quiet(material, "write_translucent_depth", clip_test)
        if dissolve:
            # Keep the same raster policy as the opaque character, just dithered out.
            quiet(material, "opacity_mask_clip_value", 0.333)
        quiet(material, "two_sided", False)
        # Cook both runtime mesh permutations into Base. Characters and HISM scenery
        # share these masters, and packaged builds cannot auto-enable a missing usage. The dissolve twin
        # also applies to non-instanced static part-swap followers (paletted armor), so cook that usage.
        quiet(material, "used_with_skeletal_mesh", True)
        quiet(material, "used_with_instanced_static_meshes", True)
        if dissolve:
            quiet(material, "used_with_static_mesh", True)
    if not unreal.EditorAssetLibrary.save_asset(path, only_if_is_dirty=False):
        raise RuntimeError(f"could not save {path}")
    unreal.log(f"[runtime_content_base] built {path}")


def build(particles_only=False):
    # The editor's interpreter keeps sys.modules across runs, and the helpers below import the
    # shared graph module lazily; refresh it so a rebuild never composes with a stale copy.
    importlib.reload(importlib.import_module("surface_weather_graph"))
    for name, blend_mode in MATERIALS:
        if particles_only and not name.startswith("M_RuntimeParticle"):
            continue
        build_material(name, blend_mode)
    if not particles_only:
        # Masked, temporal-dithered crossfade twin of M_RuntimeContentSurface (same parameter names)
        # so the camera-proximity / portal character dissolve reproduces the runtime-compose look
        # while writing depth (no see-through).
        build_material("M_RuntimeContentSurfaceDissolve",
                       unreal.BlendMode.BLEND_MASKED, dissolve=True)
        # Its front-surface translucent twin, for steady translucency and the close-camera fade (#4750).
        import front_surface_twin
        importlib.reload(front_surface_twin)
        front_surface_twin.build(f"{MATERIAL_DIR}/M_RuntimeContentSurfaceDissolve")
    if not particles_only:
        import holtburg_building_material
        importlib.reload(holtburg_building_material)
        holtburg_building_material.build()
    import remastered_geyser
    remastered_geyser.build()


if __name__ == "__main__":
    build(particles_only="--particles-only" in sys.argv)
