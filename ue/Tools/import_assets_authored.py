"""Project-authored render-asset builders for the AC->UE importer (domain module of
import_assets.py). Verbatim code motion out of import_assets.py: the world/weather/biome-motion
Material Parameter Collections, the M_AcOverride fallback material, the shared-surface master
builder, and the volcanic-ground pillar/relief masters -- the authored materials/MPCs the importer
constructs, as opposed to the per-DAT-content domain materials (water/terrain/weather/portal).
Uses only the import_assets_materials foundation, pin_runtime_texture_defaults, and unreal."""

import os
import sys

_TOOLS_DIR = os.path.dirname(os.path.abspath(__file__))
if _TOOLS_DIR not in sys.path:
    sys.path.insert(0, _TOOLS_DIR)

import unreal
from runtime_material_defaults import pin_runtime_texture_defaults
from import_assets_materials import (
    RUNTIME_CONTENT_ROOT,
    WATER_MOVER_VECTORS,
    WATER_WAKE_CRUMBS,
    _coverage_default_texture,
    _expr,
    _fresh_material,
    _matte,
)

def build_world_origin_mpc(tools, mpc_path=RUNTIME_CONTENT_ROOT, mpc_name="MPC_AcWorld"):
    """Create/refresh MPC_AcWorld: the vector parameter WorldOriginCm holding the current
    UWorld::OriginLocation (world-origin rebasing, PR #201) and the season weights (ADR 0062).
    The shader-side WorldPosition node is origin-RELATIVE under rebasing, so any material that maps
    world position to world-anchored data (M_AcTerrainSplat control/tile UVs) adds WorldOriginCm back
    to recover absolute AC world cm. The runtime (UAcBridgeSubsystem::MaybeRebaseWorldOrigin) writes
    it on every rebase; the default (0,0,0) matches the un-rebased origin. UAcSeasonDomain alone
    writes the eased weights. At most one is nonzero and all default to zero.
    Idempotent at the parameter-GUID level: materials bind CollectionParameter nodes by the
    parameter's hidden FGuid (resolved from the name in PostEditChangeProperty and baked into the
    compiled shader), and FCollectionParameterBase mints a NEW random GUID per construction -- so once
    a parameter exists it must NEVER be recreated, or every previously-built material silently loses
    its binding. Missing parameters are appended to the existing lists (their structs, hidden GUID
    included, are kept as they are), and nothing is saved when the full set is already present."""
    obj = f"{mpc_path}/{mpc_name}.{mpc_name}"
    mpc = unreal.load_asset(obj) if unreal.EditorAssetLibrary.does_asset_exist(obj) else None
    if mpc is None:
        mpc = tools.create_asset(mpc_name, mpc_path, unreal.MaterialParameterCollection,
                                 unreal.MaterialParameterCollectionFactoryNew())
    if mpc is None:
        unreal.log_warning("[import_assets] MPC_AcWorld creation failed")
        return None
    changed = False
    vectors = list(mpc.get_editor_property("vector_parameters") or [])
    have_v = {str(p.get_editor_property("parameter_name")) for p in vectors}
    from spell_scour_material import scour_parameters
    for name in (["WorldOriginCm"] + scour_parameters()):
        if name not in have_v:
            p = unreal.CollectionVectorParameter()
            p.set_editor_property("parameter_name", name)
            p.set_editor_property("default_value", unreal.LinearColor(0.0, 0.0, 0.0, 0.0))
            vectors.append(p)
            changed = True
    scalars = list(mpc.get_editor_property("scalar_parameters") or [])
    for name in ("SeasonWinter", "SeasonSpring", "SeasonAutumn", "NightBlend"):
        if name not in {str(p.get_editor_property("parameter_name")) for p in scalars}:
            p = unreal.CollectionScalarParameter()
            p.set_editor_property("parameter_name", name)
            p.set_editor_property("default_value", 0.0)
            scalars.append(p)
            changed = True
    if not changed:
        unreal.log(f"[import_assets] world-origin MPC unchanged (stable parameter GUIDs) -> {obj}")
        return obj
    mpc.set_editor_property("scalar_parameters", scalars)
    mpc.set_editor_property("vector_parameters", vectors)
    unreal.EditorAssetLibrary.save_asset(obj)
    unreal.log(f"[import_assets] built world-origin MPC -> {obj}")
    return obj


def build_weather_mpc(tools, mpc_path=RUNTIME_CONTENT_ROOT, mpc_name="MPC_AcWeather"):
    """Create/refresh MPC_AcWeather (ADR 0016): the global weather surface-response drivers every
    MF_AcSurfaceWeather surface samples. Scalars Wetness + RainIntensity (P0), SnowfallRate (P4),
    SnowCover + the Ultra-only SnowDisplacement gate (P5), the developer-only
    SurfaceDebugMode diagnostic, and WetPresentationScale for live response calibration,
    plus Wind, ADR 0030's bounded biome wind/contact drivers, and 24 shared rain-impact slots.
    UAcSurfaceResponseDomain writes these each
    frame from the ADR 0015 weather seam. Idempotent at the parameter-GUID level like
    build_world_origin_mpc: materials bind CollectionParameter nodes by a hidden per-parameter GUID,
    so an existing parameter is NEVER recreated -- missing parameters are appended to the existing
    lists (leaving prior GUIDs, and every previously compiled material binding, intact), and nothing
    is touched when the full set is already present."""
    obj = f"{mpc_path}/{mpc_name}.{mpc_name}"
    mpc = unreal.load_asset(obj) if unreal.EditorAssetLibrary.does_asset_exist(obj) else None
    if mpc is None:
        mpc = tools.create_asset(mpc_name, mpc_path, unreal.MaterialParameterCollection,
                                 unreal.MaterialParameterCollectionFactoryNew())
    if mpc is None:
        unreal.log_warning("[import_assets] MPC_AcWeather creation failed")
        return None

    changed = False
    scalars = list(mpc.get_editor_property("scalar_parameters") or [])
    have_s = {str(p.get_editor_property("parameter_name")) for p in scalars}
    # WaterWeatherClock (issue #1268): the dedicated water surface's wave/foam clock. One global
    # value per frame, written once by UAcWaterDomain instead of once per water MID.
    # WaterHorizonTintScale and (below) WaterSurfaceWind (issue #1268 follow-up): the two other
    # dedicated-water inputs that move continuously (the night blend, the interpolated wind);
    # as per-MID parameters they forced a write to every water region every frame.
    for name in ("Wetness", "RainIntensity", "SnowfallRate", "SnowCover", "SnowDisplacement",
                 "SurfaceDebugMode", "WetPresentationScale", "BiomeReducedMotion", "SnowWindBlend",
                 "WaterWeatherClock", "WaterHorizonTintScale"):
        if name not in have_s:
            p = unreal.CollectionScalarParameter()
            p.set_editor_property("parameter_name", name)
            p.set_editor_property("default_value",
                                  1.0 if name in ("WetPresentationScale", "WaterHorizonTintScale") else 0.0)
            scalars.append(p)
            changed = True
    vectors = list(mpc.get_editor_property("vector_parameters") or [])
    have_v = {str(p.get_editor_property("parameter_name")) for p in vectors}
    for name in (["Wind", "BiomeWind", "WindPhaseOffset", "WaterSurfaceWind", "WindView"] +
                 [f"BiomeContact{i}" for i in range(4)] +
                 [f"BiomeContactDirection{i}" for i in range(4)] +
                 [f"BiomeRest{i}" for i in range(8)] +
                 [f"BiomeRestExtent{i}" for i in range(8)]):
        if name not in have_v:
            v = unreal.CollectionVectorParameter()
            v.set_editor_property("parameter_name", name)
            v.set_editor_property("default_value", unreal.LinearColor(0.0, 0.0, 0.0, 0.0))
            vectors.append(v)
            changed = True
    if "PlayerSnowCarve" not in have_v:
        v = unreal.CollectionVectorParameter()
        v.set_editor_property("parameter_name", "PlayerSnowCarve")
        v.set_editor_property("default_value", unreal.LinearColor(0.0, 0.0, 0.0, 0.0))
        vectors.append(v)
        changed = True
    for name in ("PlayerSnowFootL", "PlayerSnowFootR", "PlayerSnowKneeL", "PlayerSnowKneeR",
                 "PlayerSnowTrailStartL", "PlayerSnowTrailEndL",
                 "PlayerSnowTrailStartR", "PlayerSnowTrailEndR"):
        if name not in have_v:
            v = unreal.CollectionVectorParameter()
            v.set_editor_property("parameter_name", name)
            v.set_editor_property("default_value", unreal.LinearColor(0.0, 0.0, 0.0, 0.0))
            vectors.append(v)
            changed = True
    for name in (f"RainImpact{i}" for i in range(24)):
        if name not in have_v:
            v = unreal.CollectionVectorParameter()
            v.set_editor_property("parameter_name", name)
            v.set_editor_property("default_value", unreal.LinearColor(0.0, 0.0, 0.0, 0.0))
            vectors.append(v)
            changed = True
    # Issue #1581 / #7739: player wading wake shared between M_AcWaterSurface (deep) and
    # M_AcTerrainSplat (shallow shoreline / classic water) so ripples, foam and duckweed parting
    # run continuously from ankle-deep shore water into hip-deep pools.
    for name in (["WaterWakeBody", "WaterWakeMotion", "WaterWakeShape"] +
                 [f"WaterWakeCrumb{i}" for i in range(WATER_WAKE_CRUMBS)] +
                 [f"WaterMover{i}" for i in range(WATER_MOVER_VECTORS)] + ["WaterMoverOwners"]):
        if name not in have_v:
            v = unreal.CollectionVectorParameter()
            v.set_editor_property("parameter_name", name)
            v.set_editor_property("default_value", unreal.LinearColor(0.0, 0.0, 0.0, 0.0))
            vectors.append(v)
            changed = True
    # Issue #8567: near-to-far sea WPO taper range (FadeStartCm, FadeEndCm, 0, 0), updated by
    # UAcWaterDomain from the active WaterQuality tier so near sea waves fade smoothly to 0 before
    # the coarse wave-free far-sea swap distance.
    if "WaterFarSeaRangeCm" not in have_v:
        v = unreal.CollectionVectorParameter()
        v.set_editor_property("parameter_name", "WaterFarSeaRangeCm")
        v.set_editor_property("default_value", unreal.LinearColor(44000.0, 52000.0, 0.0, 0.0))
        vectors.append(v)
        changed = True
    if not changed:
        unreal.log(f"[import_assets] weather MPC unchanged (stable parameter GUIDs) -> {obj}")
        return obj
    mpc.set_editor_property("scalar_parameters", scalars)
    mpc.set_editor_property("vector_parameters", vectors)
    unreal.EditorAssetLibrary.save_asset(obj)
    unreal.log(f"[import_assets] built weather MPC -> {obj}")
    return obj


def build_biome_motion_mpc(tools, mpc_path=RUNTIME_CONTENT_ROOT):
    """Return the shared weather collection that owns P3 biome drivers.

    Shared AC masters already consume MPC_AcWeather and MPC_AcWorld, the engine's hard maximum
    of two collections per material. Keeping biome drivers in MPC_AcWeather preserves that bound.
    """
    return build_weather_mpc(tools, mpc_path, "MPC_AcWeather")


def build_override_material(tools, default_tex, mat_path=RUNTIME_CONTENT_ROOT, mat_name="M_AcOverride",
                            mf_obj=None, world_mpc_obj=None, coverage_default_obj=None):
    """Master material for runtime per-object texture-map overrides (shop signs, dyed
    clothing, etc.): a "BaseColor" TextureSampleParameter2D drives BaseColor and (for
    cutout textures) OpacityMask. Two-sided since AC signs/props are single quads. The
    runtime makes a MID per override target texture and sets the BaseColor param."""
    obj = f"{mat_path}/{mat_name}.{mat_name}"
    if unreal.EditorAssetLibrary.does_asset_exist(obj):
        unreal.EditorAssetLibrary.delete_asset(obj)
    mat = tools.create_asset(mat_name, mat_path, unreal.Material, unreal.MaterialFactoryNew())
    MEL = unreal.MaterialEditingLibrary
    MP = unreal.MaterialProperty

    tex = _expr(mat, unreal.MaterialExpressionTextureSampleParameter2D, -380, 0)
    tex.set_editor_property("parameter_name", "BaseColor")
    if default_tex:
        tex.set_editor_property("texture", default_tex)
    # Flip V: datpipe bakes raw AC UVs (top-left) and the glTF importer's base materials
    # come out upright, but a hand-built sampler on the same mesh UVs renders V-flipped
    # (glTF's OpenGL-heritage bottom-left vs UE), so mirror V -> (U, 1-V) to match.
    # PARAMETERIZED ("VFlip", default 1): that convention holds for STATIC meshes only --
    # the skeletal Interchange import bakes the V-flip into the mesh UVs, so a skeletal MID
    # sets VFlip=0 (else signs/clothing render upside-down). lerp(V, 1-V, VFlip).
    uv = _expr(mat, unreal.MaterialExpressionTextureCoordinate, -900, 0)
    umask = _expr(mat, unreal.MaterialExpressionComponentMask, -740, -60)
    umask.set_editor_property("r", True); umask.set_editor_property("g", False)
    umask.set_editor_property("b", False); umask.set_editor_property("a", False)
    vmask = _expr(mat, unreal.MaterialExpressionComponentMask, -740, 80)
    vmask.set_editor_property("r", False); vmask.set_editor_property("g", True)
    vmask.set_editor_property("b", False); vmask.set_editor_property("a", False)
    vflip = _expr(mat, unreal.MaterialExpressionOneMinus, -580, 80)
    vsel = _expr(mat, unreal.MaterialExpressionLinearInterpolate, -520, 160)
    vparam = _expr(mat, unreal.MaterialExpressionScalarParameter, -740, 220)
    vparam.set_editor_property("parameter_name", "VFlip")
    vparam.set_editor_property("default_value", 1.0)
    flipped = _expr(mat, unreal.MaterialExpressionAppendVector, -460, 0)
    MEL.connect_material_expressions(uv, "", umask, "")
    MEL.connect_material_expressions(uv, "", vmask, "")
    MEL.connect_material_expressions(vmask, "", vflip, "")
    MEL.connect_material_expressions(vmask, "", vsel, "A")     # VFlip=0 -> raw V (skeletal)
    MEL.connect_material_expressions(vflip, "", vsel, "B")     # VFlip=1 -> 1-V (static)
    MEL.connect_material_expressions(vparam, "", vsel, "Alpha")
    MEL.connect_material_expressions(umask, "", flipped, "A")
    MEL.connect_material_expressions(vsel, "", flipped, "B")
    MEL.connect_material_expressions(flipped, "", tex, "UVs")
    has_surface = all((mf_obj, world_mpc_obj, coverage_default_obj))
    if has_surface:
        sys.path.append(os.path.dirname(os.path.abspath(__file__)))
        import surface_weather_graph as swg
        swg.compose_wet_only(mat, tex, "RGB", mf_obj, world_mpc_obj, coverage_default_obj,
                             x=-120, y=0)
    else:
        MEL.connect_material_property(tex, "RGB", MP.MP_BASE_COLOR)
    # Masked: opaque paletted textures decode with alpha=255 (stay solid); the rare
    # clip-cutout override then cuts out instead of rendering its key color.
    mat.set_editor_property("blend_mode", unreal.BlendMode.BLEND_MASKED)
    mat.set_editor_property("two_sided", True)
    # Animated setups (swinging signs, clothed NPCs/players) mirror as SKELETAL meshes, so
    # override MIDs land on skeletal components too -- without this usage flag those render
    # the default material in game builds.
    mat.set_editor_property("used_with_skeletal_mesh", True)
    MEL.connect_material_property(tex, "A", MP.MP_OPACITY_MASK)
    if not has_surface:
        _matte(mat)
    pin_runtime_texture_defaults(mat)
    MEL.recompile_material(mat)
    unreal.EditorAssetLibrary.save_asset(obj)
    unreal.log(f"[import_assets] built override material -> {obj}")
    return obj


def build_shared_surface_master(tools, name, blend_mode, mf_obj, world_mpc_obj,
                                coverage_default_obj, biome_motion_mf_obj=None):
    """Mattekar-owned parent for harvested AC surface MICs.

    The imported instances carry BaseColorTexture plus optional emissive parameters. Reparenting them
    from the engine glTF masters to these equivalent lit/two-sided variants gives ordinary buildings,
    statics, characters, and equipment the same coverage-aware wet-only stage as palette/override art.
    """
    sys.path.append(os.path.dirname(os.path.abspath(__file__)))
    import surface_weather_graph as swg
    mat, obj = _fresh_material(tools, name, RUNTIME_CONTENT_ROOT)
    if mat is None:
        unreal.log_warning(f"[import_assets] failed to build {name}")
        return None
    mel = unreal.MaterialEditingLibrary
    mp = unreal.MaterialProperty
    white = unreal.load_asset("/Engine/EngineResources/WhiteSquareTexture.WhiteSquareTexture")

    base_tex = _expr(mat, unreal.MaterialExpressionTextureSampleParameter2D, -520, 0)
    base_tex.set_editor_property("parameter_name", "BaseColorTexture")
    if white: base_tex.set_editor_property("texture", white)
    base_factor = _expr(mat, unreal.MaterialExpressionVectorParameter, -520, -120)
    base_factor.set_editor_property("parameter_name", "BaseColorFactor")
    base_factor.set_editor_property("default_value", unreal.LinearColor(1.0, 1.0, 1.0, 1.0))
    base = _expr(mat, unreal.MaterialExpressionMultiply, -340, 0)
    if not mel.connect_material_expressions(base_tex, "RGB", base, "A"):
        raise RuntimeError(f"{name}: failed to connect BaseColorTexture.RGB")
    # VectorParameter exposes its full vector on the unnamed output. Asking for "RGB" silently
    # leaves Multiply.B unbound, whose zero default flattens every valid texture sample to black.
    if not mel.connect_material_expressions(base_factor, "", base, "B"):
        raise RuntimeError(f"{name}: failed to connect BaseColorFactor")
    swg.compose_wet_only(mat, base, "", mf_obj, world_mpc_obj, coverage_default_obj,
                         x=-120, y=0, allow_snow=blend_mode != "blend")
    if biome_motion_mf_obj:
        motion = _expr(mat, unreal.MaterialExpressionMaterialFunctionCall, -120, 620)
        motion_function = unreal.load_asset(biome_motion_mf_obj)
        if motion_function is None or not motion.set_material_function(motion_function):
            raise RuntimeError(f"{name}: failed to bind biome motion material function")
        strength = _expr(mat, unreal.MaterialExpressionScalarParameter, -360, 620)
        strength.set_editor_property("parameter_name", "BiomeMotionStrength")
        strength.set_editor_property("default_value", 0.0)
        archetype = _expr(mat, unreal.MaterialExpressionScalarParameter, -360, 700)
        archetype.set_editor_property("parameter_name", "BiomeMotionArchetype")
        archetype.set_editor_property("default_value", 0.0)
        if not mel.connect_material_expressions(strength, "", motion, "MotionStrength"):
            raise RuntimeError(f"{name}: failed to connect biome motion strength")
        if not mel.connect_material_expressions(archetype, "", motion, "Archetype"):
            raise RuntimeError(f"{name}: failed to connect biome motion archetype")
        if not mel.connect_material_property(motion, "", mp.MP_WORLD_POSITION_OFFSET):
            raise RuntimeError(f"{name}: failed to connect biome motion WPO")

    opacity = _expr(mat, unreal.MaterialExpressionMultiply, -160, -170)
    mel.connect_material_expressions(base_tex, "A", opacity, "A")
    mel.connect_material_expressions(base_factor, "A", opacity, "B")

    emissive_tex = _expr(mat, unreal.MaterialExpressionTextureSampleParameter2D, -520, 220)
    emissive_tex.set_editor_property("parameter_name", "EmissiveTexture")
    if white: emissive_tex.set_editor_property("texture", white)
    emissive_factor = _expr(mat, unreal.MaterialExpressionVectorParameter, -520, 340)
    emissive_factor.set_editor_property("parameter_name", "EmissiveFactor")
    emissive_factor.set_editor_property("default_value", unreal.LinearColor(0.0, 0.0, 0.0, 1.0))
    emissive_strength = _expr(mat, unreal.MaterialExpressionScalarParameter, -520, 440)
    emissive_strength.set_editor_property("parameter_name", "EmissiveStrength")
    emissive_strength.set_editor_property("default_value", 1.0)
    emissive_color = _expr(mat, unreal.MaterialExpressionMultiply, -320, 280)
    emissive = _expr(mat, unreal.MaterialExpressionMultiply, -140, 280)
    mel.connect_material_expressions(emissive_tex, "RGB", emissive_color, "A")
    mel.connect_material_expressions(emissive_factor, "", emissive_color, "B")
    mel.connect_material_expressions(emissive_color, "", emissive, "A")
    mel.connect_material_expressions(emissive_strength, "", emissive, "B")
    mel.connect_material_property(emissive, "", mp.MP_EMISSIVE_COLOR)

    if blend_mode == "mask":
        mat.set_editor_property("blend_mode", unreal.BlendMode.BLEND_MASKED)
        mat.set_editor_property("opacity_mask_clip_value", 0.5)
        mel.connect_material_property(opacity, "", mp.MP_OPACITY_MASK)
    elif blend_mode == "blend":
        mat.set_editor_property("blend_mode", unreal.BlendMode.BLEND_TRANSLUCENT)
        mat.set_editor_property("translucency_lighting_mode",
                                unreal.TranslucencyLightingMode.TLM_SURFACE_PER_PIXEL_LIGHTING)
        mel.connect_material_property(opacity, "", mp.MP_OPACITY)
    mat.set_editor_property("shading_model", unreal.MaterialShadingModel.MSM_DEFAULT_LIT)
    mat.set_editor_property("two_sided", True)
    mat.set_editor_property("used_with_static_mesh", True)
    mat.set_editor_property("used_with_skeletal_mesh", True)
    mat.set_editor_property("used_with_instanced_static_meshes", True)
    mel.recompile_material(mat)
    unreal.EditorAssetLibrary.save_asset(obj)
    return obj


def build_volcanic_pillar_material(tools, obsidian_maps):
    """Create the bounded material-only treatment for the retained pillar family.

    Pillars use world-scaled obsidian maps and the standard weather/snow response.
    The legacy UV parent is retained for older material instances.
    """
    output_dir = f"{RUNTIME_CONTENT_ROOT}/VolcanicGroundSurface"
    name = "MI_VolcanicObsidianPillar"
    object_path = f"{output_dir}/{name}.{name}"
    # Keep the legacy parent reproducible for older instances without rebuilding
    # M_AcSurfaceOpaque. Current foreground relief has its own world-space parent.
    mf_obj = f"{RUNTIME_CONTENT_ROOT}/MF_AcSurfaceWeather.MF_AcSurfaceWeather"
    world_mpc_obj = f"{RUNTIME_CONTENT_ROOT}/MPC_AcWorld.MPC_AcWorld"
    if not all(unreal.EditorAssetLibrary.does_asset_exist(p) for p in (mf_obj, world_mpc_obj)):
        raise RuntimeError("volcanic pillar material requires MF_AcSurfaceWeather and MPC_AcWorld")
    parent_path = build_shared_surface_master(
        tools, "M_AcVolcanicObsidianPillarSurface", "opaque", mf_obj, world_mpc_obj,
        _coverage_default_texture(tools), None)
    parent = unreal.load_asset(parent_path) if parent_path else None
    base_color = unreal.load_asset(obsidian_maps["base_color"])
    if parent is None or base_color is None:
        raise RuntimeError("volcanic pillar material requires its surface master and obsidian base color")
    # Preserve the weather wrapper's normal and add the authored fracture relief in the same
    # retained UV frame as BaseColorTexture for legacy instances.
    mel = unreal.MaterialEditingLibrary
    weather_normal = mel.get_material_property_input_node(parent, unreal.MaterialProperty.MP_NORMAL)
    fracture_normal = _expr(parent, unreal.MaterialExpressionTextureSampleParameter2D, 4200, 1800)
    fracture_normal.set_editor_property("parameter_name", "ObsidianNormalTexture")
    fracture_normal.set_editor_property("texture", unreal.load_asset(obsidian_maps["normal"]))
    fracture_normal.set_editor_property("sampler_type", unreal.MaterialSamplerType.SAMPLERTYPE_NORMAL)
    combined_normal = _expr(parent, unreal.MaterialExpressionCustom, 4500, 1800)
    combined_normal.set_editor_property("description", "Pillar fracture relief with surface-weather normal")
    combined_normal.set_editor_property("output_type", unreal.CustomMaterialOutputType.CMOT_FLOAT3)
    inputs = []
    for input_name in ("Fracture", "Weather"):
        field = unreal.CustomInput()
        field.set_editor_property("input_name", input_name)
        inputs.append(field)
    combined_normal.set_editor_property("inputs", inputs)
    combined_normal.set_editor_property("code", "return normalize(float3(Fracture.xy + Weather.xy, Fracture.z * Weather.z));")
    mel.connect_material_expressions(fracture_normal, "RGB", combined_normal, "Fracture")
    mel.connect_material_expressions(weather_normal, "", combined_normal, "Weather")
    mel.connect_material_property(combined_normal, "", unreal.MaterialProperty.MP_NORMAL)
    mel.recompile_material(parent)
    unreal.EditorAssetLibrary.save_loaded_asset(parent)
    instance = unreal.load_asset(object_path)
    if instance is not None and not isinstance(instance, unreal.MaterialInstanceConstant):
        unreal.EditorAssetLibrary.delete_asset(object_path)
        instance = None
    if instance is None:
        instance = tools.create_asset(
            name, output_dir, unreal.MaterialInstanceConstant,
            unreal.MaterialInstanceConstantFactoryNew())
    if instance is None:
        raise RuntimeError(f"failed to create volcanic pillar material {object_path}")
    import importlib
    import volcanic_pillar_surface
    importlib.reload(volcanic_pillar_surface)
    parent = volcanic_pillar_surface.build(tools, obsidian_maps, RUNTIME_CONTENT_ROOT,
                                           _coverage_default_texture(tools))
    instance.set_editor_property("parent", parent)
    mel = unreal.MaterialEditingLibrary
    for parameter, value in (
            ("SurfacePorosity", 0.04),
            ("SurfaceWetDarkeningTarget", 0.68),
            ("SurfaceWetRoughnessTarget", 0.10),
            ("SurfaceWetSpecularTarget", 0.48),
            ("SurfaceSnowRetention", 0.16)):
        mel.set_material_instance_scalar_parameter_value(instance, parameter, value)
    mel.update_material_instance(instance)
    unreal.EditorAssetLibrary.save_loaded_asset(instance)
    return object_path


def build_volcanic_relief_material(tools, obsidian_maps):
    """Shared authored relief material; geometry is built by AcBiomeP2AssetGen."""
    destination = f"{RUNTIME_CONTENT_ROOT}/VolcanicFractureRelief"
    name = "MI_VolcanicFractureRelief"
    material = unreal.load_asset(f"{destination}/{name}")
    if not material:
        material = tools.create_asset(name, destination, unreal.MaterialInstanceConstant,
                                      unreal.MaterialInstanceConstantFactoryNew())
    import importlib
    import volcanic_relief_surface
    importlib.reload(volcanic_relief_surface)
    parent = volcanic_relief_surface.build(
        tools, obsidian_maps, RUNTIME_CONTENT_ROOT, _coverage_default_texture(tools))
    import geyser_mineral_surface
    importlib.reload(geyser_mineral_surface)
    geyser_mineral_surface.build()
    material.set_editor_property("parent", parent)
    mel = unreal.MaterialEditingLibrary
    for key, value in (("SurfacePorosity", .04), ("SurfaceSnowRetention", 0)):
        mel.set_material_instance_scalar_parameter_value(material, key, value)
    mel.update_material_instance(material)
    unreal.EditorAssetLibrary.save_loaded_asset(material)
