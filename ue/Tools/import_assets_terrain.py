"""Terrain array + splat material builders for the AC->UE importer (domain module of
import_assets.py). Verbatim code motion out of import_assets.py; shares helpers/constants
via import_assets_materials."""
import os
import sys
_TOOLS_DIR = os.path.dirname(os.path.abspath(__file__))
if _TOOLS_DIR not in sys.path:
    sys.path.insert(0, _TOOLS_DIR)
import unreal
from runtime_material_defaults import pin_runtime_texture_defaults
# Warm-editor iteration: whoever refreshes this module (the import_assets facade's eviction, the
# Holtburg turf reload) re-runs this file, so drop the splat stage modules split out of it as well
# and each run builds from their current source.
for _stale_splat_stage in (
        "terrain_splat_inputs", "terrain_splat_weather_inputs", "terrain_splat_water", "terrain_splat_tundra",
        "terrain_splat_volcanic", "terrain_splat_surface_response", "terrain_splat_enhancement",
        "terrain_splat_season"):
    sys.modules.pop(_stale_splat_stage, None)
from terrain_splat_inputs import (
    TERRAIN_BLEND_GATHER_HLSL as TERRAIN_BLEND_GATHER_HLSL,
    build_puddle_affinity,
    build_splat_layers,
)
from terrain_splat_weather_inputs import build_snow_depth, build_sky_open
from terrain_splat_water import build_classic_water
# preview_tundra_slate.py reads TUNDRA_BEDROCK_GRADE out of this module's namespace.
from terrain_splat_tundra import TUNDRA_BEDROCK_GRADE, build_tundra_ground  # noqa: F401
from terrain_splat_volcanic import build_volcanic_ground
from terrain_splat_surface_response import build_surface_response
from terrain_splat_season import apply_settled_snow
from import_assets_materials import (
    RUNTIME_CONTENT_ROOT,
    TerrainBaker_RoadType as TerrainBaker_RoadType,
    _expr,
)


def build_texture_array(tools, slice_objs, array_path, array_name, srgb=False, save=True,
                        compression=None, mip_gen=None, never_stream=None):
    """Build a Texture2DArray from an ordered list of texture asset paths (slice index == list
    index). Load-or-create like build_terrain_array so a rebuild keeps existing references.

    save=False defers persistence to the caller (the turf refresh saves its slices and the array
    together only after every in-memory step has succeeded); the default keeps every existing
    caller's behaviour."""
    slices = [unreal.load_asset(path) for path in slice_objs]
    if not slices or any(tex is None for tex in slices):
        unreal.log_warning(f"[import_assets] texture array {array_name}: a slice failed to load")
        return None
    obj = f"{array_path}/{array_name}.{array_name}"
    arr = unreal.load_asset(obj) if unreal.EditorAssetLibrary.does_asset_exist(obj) else None
    if arr is None:
        arr = tools.create_asset(array_name, array_path, unreal.Texture2DArray, unreal.Texture2DArrayFactory())
    if arr is None:
        unreal.log_warning(f"[import_assets] Texture2DArray creation failed: {obj}")
        return None
    arr.set_editor_property("srgb", srgb)
    if compression is not None:
        arr.set_editor_property("compression_settings", compression)
    if mip_gen is not None:
        arr.set_editor_property("mip_gen_settings", mip_gen)
    if never_stream is not None:
        arr.set_editor_property("never_stream", never_stream)
    # Assigning the same slice objects again is no change, so the array would keep the pixels it
    # derived from their previous import (a reimported turf set kept its old maps). Clearing the
    # list first makes the assignment a change, which re-derives the source from the slices.
    arr.set_editor_property("source_textures", [])
    arr.set_editor_property("source_textures", slices)
    if save:
        unreal.EditorAssetLibrary.save_asset(obj, only_if_is_dirty=False)
    unreal.log(f"[import_assets] built texture array: {len(slices)} slices -> {obj}")
    return obj


def build_terrain_array(tools, type_objs, array_path="/Game/AcAssets", array_name="T_AcTerrainArray"):
    """Build a Texture2DArray whose slice index == terrain type value (0x00..0x20). The splat material
    samples it by the type indices stored in the control map, so the SAME terrain type uses the SAME
    texture in every landblock (no per-block layer remapping => no seams). Missing types reuse a
    fallback slice. Returns the array object path."""
    if not type_objs:
        unreal.log_warning("[import_assets] no terrain type textures decoded; skipping array/material")
        return None
    obj = f"{array_path}/{array_name}.{array_name}"
    # Slice index == terrain type value; pad up to the road type so array[0x20] (the road slice the
    # material always samples) exists even if a type texture is missing. Missing slices reuse a fallback.
    max_type = max(max(int(k, 16) for k in type_objs), TerrainBaker_RoadType)
    fallback = unreal.load_asset(next(iter(type_objs.values())))
    slices = []
    sizes = set()
    for i in range(max_type + 1):
        p = type_objs.get(f"0x{i:02x}")
        tex = unreal.load_asset(p) if p else fallback
        slices.append(tex)
        try:
            if tex:
                sizes.add((tex.blueprint_get_size_x(), tex.blueprint_get_size_y()))
        except Exception:
            pass  # size introspection is best-effort; never block the import on it
    if len(sizes) > 1:
        # A Texture2DArray requires uniform slice dimensions; the factory would fail or resample.
        unreal.log_warning(f"[import_assets] terrain type textures have non-uniform sizes {sizes}; array may be wrong")
    # Idempotent: reuse the existing array in place rather than delete-then-create. Under -unattended,
    # create_asset over an existing package raises "CanCreateAsset ... already exists" (the just-deleted
    # package can linger in memory until GC), which UE logs as an Error and uses to flip the commandlet
    # exit code -- making an otherwise-clean re-run/nightly report failure. Load-or-create sidesteps it,
    # and reusing the asset preserves any references (e.g. from M_AcTerrainSplat).
    arr = unreal.load_asset(obj) if unreal.EditorAssetLibrary.does_asset_exist(obj) else None
    if arr is None:
        arr = tools.create_asset(array_name, array_path, unreal.Texture2DArray, unreal.Texture2DArrayFactory())
    if arr is None:
        unreal.log_warning("[import_assets] Texture2DArray creation failed")
        return None
    # The factory's InitialTextures isn't script-exposed; set SourceTextures on the asset instead and let
    # PostEditChangeProperty (fired by set_editor_property) rebuild the array source from the slices.
    arr.set_editor_property("source_textures", slices)
    n = len(arr.get_editor_property("source_textures") or [])
    unreal.EditorAssetLibrary.save_asset(obj)
    unreal.log(f"[import_assets] built terrain array: {n} source slices -> {obj}")
    return obj

def build_splat_array_material(tools, array_obj, idx_default, wt_default, mpc_obj,
                               mf_obj=None, terrain_puddle_affinity=None,
                               tundra_ground=None, volcanic_ground=None, holtburg_turf=None,
                               mat_path=RUNTIME_CONTENT_ROOT, mat_name="M_AcTerrainSplat"):
    """Create M_AcTerrainSplat: tiles array[baseType] and array[overlayType] by world position (TileScale),
    lerps by the type share, then lerps to array[road] by wt.G. baseType/overlayType and the share come
    from a manual-bilinear gather of the index/weight control maps (TERRAIN_BLEND_GATHER_HLSL), so types
    are globally consistent and a two-type transition is one continuous ramp. The two control maps are
    overridden per landblock at runtime (MID); the array is the same everywhere.
    World position is restored to ABSOLUTE AC world cm (precision_field.add_world_position_cm; the shader
    WorldPosition node is origin-relative under world-origin rebasing); without it every rebase slides
    the control UVs by an arbitrary non-landblock-aligned offset (misaligned splats, missing roads)."""
    obj = f"{mat_path}/{mat_name}.{mat_name}"
    if unreal.EditorAssetLibrary.does_asset_exist(obj):
        unreal.EditorAssetLibrary.delete_asset(obj)
    mat = tools.create_asset(mat_name, mat_path, unreal.Material, unreal.MaterialFactoryNew())
    MEL = unreal.MaterialEditingLibrary
    MP = unreal.MaterialProperty
    array_asset = unreal.load_asset(array_obj)
    mat.set_editor_property("used_with_instanced_static_meshes", True)

    (absolute_world, wmask, from_asset, cadd, cscale_xy, cidx_obj,
     cwt_obj, base_idx, over_idx, wt_r, wt_g, over_w, base_s, over_s, ground,
     blend_road, terrain_arr_obj, enhance_strength) = build_splat_layers(
        mat, array_asset, idx_default, wt_default, mpc_obj)
    bedrock_mask = None
    bedrock_normal = None
    bedrock_surface = None
    volcanic_emissive = None
    volcanic_dry_specular = None
    volcanic_snow_retention = None
    volcanic_active = None
    volcanic_wpo = None
    tundra_visible_snow = None
    tundra_snow_tint = None
    if tundra_ground:
        (ground, bedrock_mask, bedrock_normal, bedrock_surface, tundra_visible_snow,
         tundra_snow_tint) = build_tundra_ground(
            mat, tundra_ground, wmask, base_idx, over_idx, over_w, ground, from_asset)
    if volcanic_ground:
        (ground, bedrock_mask, bedrock_normal, bedrock_surface, volcanic_emissive,
         volcanic_dry_specular, volcanic_snow_retention, volcanic_active, volcanic_wpo) = build_volcanic_ground(
            mat, volcanic_ground, wmask=wmask, absolute_world=absolute_world,
            base_idx=base_idx, over_idx=over_idx, wt_r=wt_r, cadd=cadd, cidx_obj=cidx_obj,
            cscale_xy=cscale_xy, cwt_obj=cwt_obj, ground=ground, bedrock_mask=bedrock_mask,
            bedrock_normal=bedrock_normal, bedrock_surface=bedrock_surface, tools=tools)
    road_w, final = blend_road(ground)
    if tundra_visible_snow is not None and tundra_snow_tint is not None:
        # The road layer is composed after the terrain identities. In the snow corner its
        # inherited close-range paving/striated texture was therefore painted back over the
        # fully-authored snow body above. Snow is allowed to bury that source road where cold
        # cover is continuous; exposed bedrock remains protected by tundra_visible_snow.
        buried_road_snow = _expr(mat, unreal.MaterialExpressionMultiply, 660, 80)
        MEL.connect_material_expressions(tundra_visible_snow, "", buried_road_snow, "A")
        MEL.connect_material_expressions(road_w, "", buried_road_snow, "B")
        final_with_buried_road = _expr(mat, unreal.MaterialExpressionLinearInterpolate, 760, 20)
        MEL.connect_material_expressions(final, "", final_with_buried_road, "A")
        MEL.connect_material_expressions(tundra_snow_tint, "", final_with_buried_road, "B")
        MEL.connect_material_expressions(buried_road_snow, "", final_with_buried_road, "Alpha")
        final = final_with_buried_road

    import holtburg_ground_material
    town_ground = holtburg_ground_material.build(mat, _expr, wmask, road_w, wt_g, final,
                                                 base_idx, over_idx, over_w, turf=holtburg_turf,
                                                 volcanic_active=volcanic_active)
    final = town_ground

    puddle_affinity = build_puddle_affinity(
        mat, terrain_puddle_affinity, base_idx, over_idx, over_w, road_w)

    skyopen = build_sky_open(mat, tools, wmask, from_asset)
    snow_depth = build_snow_depth(mat, tools, wmask)

    (final, final_weather, water_mask, dedicated_fraction,
     sea_mask, marsh_tint, water_flow, wet_bank_rim, film_rough_add,
     swamp_mat, swamp_mat_cover, wading_wake,
     water_boundary, water_shore, water_flow_valid,
     water_clock, water_wind, water_rain, water_reduced) = build_classic_water(
        mat, tools, wmask, base_idx, over_idx, wt_r, wt_g, base_s, over_s, final, skyopen)

    build_surface_response(
        mat, mf_obj, wmask=wmask, base_idx=base_idx, over_idx=over_idx, over_w=over_w, final=final,
        final_weather=final_weather, water_mask=water_mask, dedicated_fraction=dedicated_fraction,
        sea_mask=sea_mask, marsh_tint=marsh_tint, water_flow=water_flow, wet_bank_rim=wet_bank_rim,
        film_rough_add=film_rough_add, swamp_mat=swamp_mat, swamp_mat_cover=swamp_mat_cover,
        wading_wake=wading_wake, water_boundary=water_boundary, water_flow_valid=water_flow_valid,
        water_shore=water_shore, road_coverage=wt_g, water_clock=water_clock,
        water_wind=water_wind, water_rain=water_rain, water_reduced=water_reduced,
        puddle_affinity=puddle_affinity, skyopen=skyopen, snow_depth=snow_depth,
        town_ground=town_ground, bedrock_mask=bedrock_mask, bedrock_normal=bedrock_normal,
        bedrock_surface=bedrock_surface, volcanic_dry_specular=volcanic_dry_specular,
        volcanic_snow_retention=volcanic_snow_retention)
    if volcanic_emissive is not None:
        MEL.connect_material_property(volcanic_emissive, "", MP.MP_EMISSIVE_COLOR)
    if volcanic_wpo is not None:
        MEL.connect_material_property(volcanic_wpo, "", MP.MP_WORLD_POSITION_OFFSET)

    mat.set_editor_property("blend_mode", unreal.BlendMode.BLEND_MASKED)
    mat.set_editor_property("opacity_mask_clip_value", 0.333)
    mat.set_editor_property("two_sided", True)
    from terrain_sampling_optimization import specialize_volcanic_layer, specialize_tundra_layer
    specialize_volcanic_layer(mat)
    specialize_tundra_layer(mat)
    if mf_obj:
        import obsidian_plains_material
        obsidian_plains_material.compose(mat)
        # Issue #8996: macro breakup, road verge shoulder, and slope-driven 3D triplanar cliffs.
        import terrain_splat_enhancement
        terrain_splat_enhancement.compose(
            mat, absolute_world=absolute_world, wmask=wmask,
            terrain_arr_obj=terrain_arr_obj, enhance_strength=enhance_strength,
            bedrock_mask=bedrock_mask)
        # ADR 0062: settled Winter snow, the same patch every regional copy of this master takes.
        apply_settled_snow(mat)
    if volcanic_ground:
        import volcanic_combined_read
        volcanic_combined_read.apply(mat)
    MEL.delete_unused_expressions(mat)
    pin_runtime_texture_defaults(mat)
    MEL.recompile_material(mat)
    unreal.EditorAssetLibrary.save_asset(obj)
    unreal.log(f"[import_assets] built splat array material -> {obj}")
    import holtburg_road_material
    holtburg_road_material.build()
    return obj
