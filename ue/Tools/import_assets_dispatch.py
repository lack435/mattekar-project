"""Focused, single-pass entry points for the asset importer."""

import json

import unreal

from biome_motion_material import build_biome_motion_mf
from import_assets_audio import copy_frozen_audio_contract, import_sounds
from import_assets_authored import build_biome_motion_mpc, build_weather_mpc, build_world_origin_mpc
from import_assets_ground import import_holtburg_town_turf, import_tundra_ground_surface, import_volcanic_ground_surface
from import_assets_loose import stage_loose_runtime_manifest
from import_assets_manifests import env, env_flag, manifest_path
from import_assets_meshes import enable_instanced_usage
from import_assets_particles import import_particles
from import_assets_portal_passes import import_portalspace, import_remastered_portal_space
from import_assets_runtime_content import build_authored_runtime_content, write_authored_runtime_sidecars
from import_assets_sky import import_remastered_moons, import_remastered_sky
from import_assets_surface_passes import import_overrides, import_surface_response_only
from import_assets_ui import import_cursors, import_item_icons, import_preworld_art, import_spell_icons
from import_assets_water import build_water_surface_material
from import_assets_weather import build_snow_accumulation_material
from import_assets_world import copy_coverage_world


def run_focused_pass(tools, src):
    """Run the first requested focused pass and report whether it handled this invocation."""
    if "-AcImportBiomeMotionOnly" in unreal.SystemLibrary.get_command_line():
        biome_mpc = build_biome_motion_mpc(tools)
        if biome_mpc is None or build_biome_motion_mf(tools, biome_mpc) is None:
            raise RuntimeError("biome motion material function generation failed")
        return True

    if "-AcImportAuthoredRuntimeOnly" in unreal.SystemLibrary.get_command_line():
        build_authored_runtime_content(tools)
        return True

    if env_flag("AC_IMPORT_REMASTERED_PORTAL_ONLY", "0") or (
            "-AcImportRemasteredPortalOnly" in unreal.SystemLibrary.get_command_line()):
        import_remastered_portal_space(tools)
        write_authored_runtime_sidecars()
        return True

    # Narrowest P6A persistence iteration: rebuild only the ping-pong update material.
    if env_flag("AC_IMPORT_SNOW_ACCUMULATION_ONLY", "0"):
        build_snow_accumulation_material(tools)
        return True

    # Narrowest water iteration: refresh the two MPCs (append-only, GUID-stable, so every other
    # material's bindings stay valid) and rebuild only the dedicated water surface master. The
    # surface-only path below regenerates ~40 masters; this touches two assets.
    if env_flag("AC_IMPORT_WATER_SURFACE_ONLY", "0"):
        world_mpc = build_world_origin_mpc(tools)
        weather_mpc = build_weather_mpc(tools)
        if world_mpc is None or weather_mpc is None:
            raise RuntimeError("water surface-only rebuild requires MPC_AcWorld and MPC_AcWeather")
        build_water_surface_material(tools, world_mpc, weather_mpc)
        unreal.log("[import_assets] water surface-only rebuild complete")
        return True

    # Fast live-verification loop for ADR 0016 material work. This avoids walking the full static,
    # terrain, override, icon, and particle pipelines just to rebuild one MPC/material function.
    if env_flag("AC_IMPORT_SURFACE_ONLY", "0") or (
            "-AcImportSurfaceOnly" in unreal.SystemLibrary.get_command_line()):
        copy_coverage_world(src)
        import_surface_response_only(tools, src)
        return True

    # AC_IMPORT_OVERRIDES_ONLY=1: only (re)build the override material + import override
    # textures + write the override manifests. Fast iteration on the override pipeline
    # without re-importing setups/gfxobjs/terrain. (import_overrides is now hash-gated, so a
    # second run with unchanged inputs skips; set AC_IMPORT_FORCE=1 to rebuild while iterating.)
    if env("AC_IMPORT_OVERRIDES_ONLY", "0") not in ("0", "", "false", "False"):
        import_overrides(tools, src)
        return True

    # AC_IMPORT_SPELL_ICONS_ONLY=1: import only the client SpellTable icon set and
    # write its DID -> Texture2D manifest. The dedicated import_spell_icons.py entry
    # point uses this same function for A2 verification.
    if env_flag("AC_IMPORT_SPELL_ICONS_ONLY", "0"):
        import_spell_icons(tools, src)
        return True

    if env_flag("AC_IMPORT_ITEM_ICONS_ONLY", "0"):
        import_item_icons(tools, src)
        return True

    if env_flag("AC_IMPORT_TUNDRA_GROUND_ONLY", "0"):
        import_tundra_ground_surface(tools, src)
        return True

    if env_flag("AC_IMPORT_VOLCANIC_GROUND_ONLY", "0"):
        import_volcanic_ground_surface(tools, src)
        return True

    if env_flag("AC_IMPORT_HOLTBURG_TURF_ONLY", "0"):
        import_holtburg_town_turf(tools, src)
        return True

    if env_flag("AC_IMPORT_REMASTERED_MOONS_ONLY", "0"):
        import_remastered_moons(tools, src)
        return True

    if env_flag("AC_IMPORT_REMASTERED_SKY_ONLY", "0"):
        import_remastered_sky(tools, src)
        return True

    if env_flag("AC_IMPORT_CURSORS_ONLY", "0"):
        import_cursors(tools, src)
        return True

    # AC_IMPORT_SOUNDS_ONLY=1: import only the datpipe-exported retail waves as USoundWave
    # assets and write the DID -> USoundWave manifest (ADR 0025 P1). The dedicated
    # import_sounds.py entry point uses this same function for the P1 gate.
    if env_flag("AC_IMPORT_SOUNDS_ONLY", "0"):
        import_sounds(tools, src)
        return True

    if env_flag("AC_IMPORT_AUDIO_MANIFESTS_ONLY", "0"):
        copy_frozen_audio_contract(src)
        return True

    # AC_IMPORT_PREWORLD_ART_ONLY=1: import only the retail character-creation
    # presentation set (map, illustrations, lore) the pre-world screen reads.
    if env_flag("AC_IMPORT_PREWORLD_ART_ONLY", "0"):
        import_preworld_art(tools, src)
        stage_loose_runtime_manifest("preworld_art.json")
        return True

    # AC_IMPORT_PARTICLES_ONLY=1: (re)build only the particle masters + particle_assets.json.
    # Fast iteration on the M_AcParticle materials (e.g. their Base chunk0 relocation) without
    # walking the static/gfx/terrain pipelines. Stages the manifest loose so a cookless set serves it.
    if env_flag("AC_IMPORT_PARTICLES_ONLY", "0"):
        import_particles(tools, src)
        stage_loose_runtime_manifest("particle_assets.json")
        return True

    # AC_IMPORT_PORTALSPACE_ONLY=1: only (re)build the Mattekar-authored portal-space assets
    # (ADR 0012 P2). Fast iteration without touching setups/gfxobjs/terrain.
    if (env("AC_IMPORT_PORTALSPACE_ONLY", "0") not in ("0", "", "false", "False")
            or "-AcImportPortalSpaceOnly" in unreal.SystemLibrary.get_command_line()):
        import_portalspace(tools)
        # The runtime resolves portal metadata from the authored Base sidecar first. Keep the
        # focused pass self-contained instead of leaving an older published sidecar ahead of the
        # freshly written compatibility manifest under AcAssets/manifests.
        write_authored_runtime_sidecars()
        return True

    # AC_IMPORT_FLAG_ONLY=1: don't import anything -- just flag every already-imported model's materials
    # for instanced use (so HISM scenery renders). Fast retrofit for assets imported before this flag existed.
    if env("AC_IMPORT_FLAG_ONLY", "0") not in ("0", "", "false", "False"):
        mp_path = manifest_path("setup_meshes.json")
        mp = json.load(open(mp_path))
        flagged = set()
        for mesh_path in mp.values():
            enable_instanced_usage(mesh_path, flagged)
        unreal.log(f"[import_assets] flag-only: enabled instancing on {len(flagged)} base materials across {len(mp)} meshes")
        return True
    return False
