"""Build project-authored runtime packages and publish their shipping sidecars."""

import os

import unreal

import surface_shader_variants as surface_variant_contract
from biome_motion_material import build_biome_motion_mf
from holtburg_turf_manifest import preserve_holtburg_turf
from import_assets_authored import (
    build_biome_motion_mpc,
    build_override_material,
    build_shared_surface_master,
    build_weather_mpc,
    build_world_origin_mpc,
)
from import_assets_ground import (
    _existing_holtburg_turf,
    _existing_tundra_ground,
    _existing_volcanic_ground,
    _terrain_puddle_affinity,
)
from import_assets_manifests import read_authored_manifest
from import_assets_materials import RUNTIME_CONTENT_ROOT, _coverage_default_texture
from import_assets_portal import build_body_dissolve_material, build_marker_material, portal_remastered_asset_row
from import_assets_portal_passes import import_portalspace, import_remastered_portal_space
from import_assets_surface_variants import build_surface_shader_variants
from import_assets_terrain import build_splat_array_material, build_terrain_array
from import_assets_water import (
    build_water_surface_material,
    build_water_underwater_material,
    build_water_underwater_reviewed_bodies,
)
from import_assets_weather import build_snow_accumulation_material, build_snow_shell_material, build_surface_weather_mf
from manifest_io import write_json_atomic
from tundra_ground_manifest import preserve_tundra_ground
from volcanic_ground_manifest import preserve_volcanic_ground


def build_authored_runtime_content(tools):
    """Build only project-authored packages required by both editor and shipping game.

    This path intentionally needs no DAT export or imported AcAssets tree. Small neutral textures are
    used as compile-time defaults; the cookless runtime binds the player's transient Classic textures.
    """
    coverage = _coverage_default_texture(tools)
    coverage_texture = unreal.load_asset(coverage)
    world_mpc = build_world_origin_mpc(tools)
    weather_mpc = build_weather_mpc(tools)
    surface_mf = build_surface_weather_mf(
        tools, weather_mpc, world_mpc_obj=world_mpc)
    build_snow_accumulation_material(tools)
    build_snow_shell_material(tools, weather_mpc, world_mpc)

    default_array = build_terrain_array(
        tools, {"00": coverage}, array_path=RUNTIME_CONTENT_ROOT,
        array_name="T_AcTerrainArrayDefault")
    tundra_ground = _existing_tundra_ground()
    volcanic_ground = _existing_volcanic_ground()
    build_splat_array_material(
        tools, default_array, coverage, coverage, world_mpc, surface_mf,
        terrain_puddle_affinity=_terrain_puddle_affinity(),
        tundra_ground=tundra_ground, volcanic_ground=volcanic_ground,
        holtburg_turf=_existing_holtburg_turf())
    build_water_surface_material(tools, world_mpc, weather_mpc)
    build_water_underwater_material(tools)
    build_water_underwater_reviewed_bodies(tools)

    biome_mpc = build_biome_motion_mpc(tools)
    biome_mf = build_biome_motion_mf(tools, biome_mpc)
    for name, blend in (("M_AcSurfaceOpaque", "opaque"),
                        ("M_AcSurfaceMask", "mask"),
                        ("M_AcSurfaceBlend", "blend")):
        build_shared_surface_master(
            tools, name, blend, surface_mf, world_mpc, coverage, biome_mf)
    surface_args = dict(
        mf_obj=surface_mf, world_mpc_obj=world_mpc,
        coverage_default_obj=coverage)
    build_override_material(tools, coverage_texture, **surface_args)

    library_flag = os.environ.get("AC_IMPORT_GFX_LIBRARY")
    os.environ["AC_IMPORT_GFX_LIBRARY"] = "1"
    try:
        import import_gfx
    finally:
        if library_flag is None:
            os.environ.pop("AC_IMPORT_GFX_LIBRARY", None)
        else:
            os.environ["AC_IMPORT_GFX_LIBRARY"] = library_flag
    import_gfx.build_palette_lut_material(
        tools, default_idx_tex=coverage_texture, **surface_args)
    import_gfx.build_palette_lut_material(
        tools, default_idx_tex=coverage_texture, translucent=True, **surface_args)
    build_body_dissolve_material(tools)
    import_portalspace(tools)
    import_remastered_portal_space(tools)
    build_marker_material(tools)
    import import_holtburg_lifestone
    import_holtburg_lifestone.build()
    import import_holtburg_common_props
    import_holtburg_common_props.build()
    build_surface_shader_variants(tools)
    write_authored_runtime_sidecars()
    unreal.EditorLoadingAndSavingUtils.save_dirty_packages(
        save_map_packages=False, save_content_packages=True)
    unreal.log("[import_assets] authored RuntimeContent build complete")


def write_authored_runtime_sidecars():
    """Publish the exact project-authored metadata staged by shipping builds."""
    _, existing_terrain_splat = read_authored_manifest("terrain_splat.json", default={})
    output = os.path.abspath(os.path.join(
        unreal.Paths.project_content_dir(), "Mattekar", "Rendition", "Authored"))
    os.makedirs(output, exist_ok=True)
    root = RUNTIME_CONTENT_ROOT
    terrain_splat = preserve_tundra_ground(existing_terrain_splat, {
        "material": f"{root}/M_AcTerrainSplat.M_AcTerrainSplat",
        "mpc": f"{root}/MPC_AcWorld.MPC_AcWorld",
    })
    terrain_splat = preserve_volcanic_ground(existing_terrain_splat, terrain_splat)
    terrain_splat = preserve_holtburg_turf(existing_terrain_splat, terrain_splat)
    documents = {
        "terrain_splat.json": terrain_splat,
        "override_assets.json": {
            "master": f"{root}/M_AcOverride.M_AcOverride",
        },
        "surface_assets.json": {
            "weather_mpc": f"{root}/MPC_AcWeather.MPC_AcWeather",
            "biome_motion_mpc": f"{root}/MPC_AcWeather.MPC_AcWeather",
            "snow_accumulation_material": f"{root}/M_AcSnowAccumulate.M_AcSnowAccumulate",
            "snow_shell_material": f"{root}/M_AcSnowShell.M_AcSnowShell",
        },
        "surface_shader_variants.json": surface_variant_contract.build_manifest(
            f"{root}/SurfaceShaderVariants"),
            "portalspace_assets.json": {
                "schema": "mattekar.effects.portal-space-assets.v2",
                "setup_did": 0x02000306,
                "backdrop_master": f"{root}/M_AcPortalBackdrop.M_AcPortalBackdrop",
                "composite_master": f"{root}/M_AcPortalComposite.M_AcPortalComposite",
                "warp_master": f"{root}/M_AcPortalWarp.M_AcPortalWarp",
                "dissolve_master": f"{root}/M_AcPortalDissolve.M_AcPortalDissolve",
                "renditions": {
                    "remastered": portal_remastered_asset_row(),
                },
            },
    }
    for name, document in documents.items():
        write_json_atomic(os.path.join(output, name), document, indent=2)
