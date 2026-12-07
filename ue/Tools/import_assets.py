"""Import datpipe-exported glTF into native UE StaticMesh assets, and write the
setup_id -> mesh and landblock -> mesh object-path maps the runtime reads.

Run headless via the editor's Python commandlet:
  UnrealEditor-Cmd.exe <Mattekar.uproject> -run=pythonscript \
      -script="<repo>/ue/Tools/import_assets.py" -unattended -nullrhi -stdout

Config via environment (the commandlet doesn't forward argv reliably):
  AC_IMPORT_SRC   datpipe output dir (default <repo>/datpipe/out)
  AC_IMPORT_IDS   comma list of setup ids (e.g. 0x0200004E,0x02000001); empty = all
  AC_IMPORT_LIMIT cap the setup count (0 = no cap)
  AC_IMPORT_SHARED=0 disable the shared material/texture dedup (stock per-asset import).
  AC_IMPORT_SURFACE_ONLY=1 (or -AcImportSurfaceOnly) rebuild only ADR 0016/P4-B surface assets.
  AC_IMPORT_SNOW_ACCUMULATION_ONLY=1 rebuild only M_AcSnowAccumulate.
  AC_IMPORT_WATER_SURFACE_ONLY=1 rebuild only the MPCs + M_AcWaterSurface (build_water_surface_only.py).
                  Dedup needs shared_materials_*.gltf in the src dir -- generate once with
                  py ue/Tools/gen_shared_materials.py after each datpipe export.

  setup_<hex>.gltf -> /Game/AcAssets/setup_<hex>/...   (recorded in setup_meshes.json)
  land_<hex>.gltf  -> /Game/AcAssets/land_<hex>/...     (recorded in landblock_meshes.json)

datpipe bakes each Setup and each landblock into a single merged mesh, so each file
yields one StaticMesh. The resolved object paths are recorded keyed by setup id /
landblock word (the 0xXXYY high word of a cell id).
"""
import os
import glob
import json
import time
import hashlib
import sys
import math
import shutil
from pathlib import Path

import unreal

TOOLS_DIR = os.path.dirname(os.path.abspath(__file__))
if TOOLS_DIR not in sys.path:
    sys.path.insert(0, TOOLS_DIR)
# Warm-editor iteration: Unreal keeps this process (and sys.modules) alive across runs, and the
# warm entry points (import_warm.py exec's this file; import_remastered_portal_space.py reloads it)
# refresh only THIS facade. Drop the sibling modules split out of this file from the cache first, so
# each run re-imports their CURRENT source instead of a stale cached copy -- before the split this
# file was one module, so re-running it re-ran all of it. Harmless on a cold start (no-op pop).
for _stale_import_assets_module in (
        "import_assets_materials", "import_assets_water", "import_assets_terrain",
        "import_assets_weather", "import_assets_portal", "import_assets_authored",
        "import_assets_inputs", "import_assets_manifests", "import_assets_ui",
        "import_assets_sky", "import_assets_loose", "import_assets_world",
        "import_assets_audio", "import_assets_particles", "import_assets_portal_passes",
        "import_assets_meshes", "import_assets_surface_variants", "import_assets_ground",
        "import_assets_surface_passes", "import_assets_runtime_content", "import_assets_dispatch",
        "surface_weather_graph"):
    sys.modules.pop(_stale_import_assets_module, None)
from shard_manifest import merge_write_map, merge_write_tombstones
import manifest_io
from manifest_io import read_json_manifest, write_json_atomic
from import_assets_inputs import (
    blob_fingerprint,
    code_salt,
    files_fingerprint,
    gltf_fingerprint,
    gltf_has_importable_geometry,
)
from import_assets_manifests import (
    PASS_HASHES,
    authored_manifest_path,
    copy_manifest,
    env,
    env_flag,
    load_map,
    manifest_path,
    pass_record,
    pass_should_skip,
    write_map,
)
from import_assets_loose import (
    copy_biome_artifacts,
    copy_loose_artifact_group,
    copy_runtime_bound_mesh,
    copy_water_artifacts,
    stage_loose_runtime_manifest,
    validate_biome_artifact_group,
)
from import_assets_world import (
    _validate_coverage_world,
    copy_coverage_world,
    copy_placement_bins,
    copy_shape_slots,
    copy_terrain_world,
)
import import_detail
from shared_surface_kinds import (classify_surviving_surface_parent,
                                    is_shared_surface_name,
                                    load_shared_surface_kinds,
                                    require_complete_shared_surface_masters,
                                    resolve_shared_surface_master)
import surface_shader_variants as surface_variant_contract
import authored_surface_tiers
from runtime_material_defaults import pin_runtime_texture_defaults
from biome_motion_material import build_biome_motion_mf
from tundra_ground_manifest import preserve_tundra_ground, resolve_tundra_ground
from holtburg_turf_manifest import preserve_holtburg_turf, resolve_holtburg_turf
from volcanic_ground_manifest import (
    STUDY_LANDBLOCKS,
    preserve_volcanic_ground,
    resolve_volcanic_ground,
)

REPO_ROOT = os.path.abspath(os.path.join(TOOLS_DIR, "..", ".."))
if REPO_ROOT not in sys.path:
    sys.path.insert(0, REPO_ROOT)
from import_assets_audio import (
    audio_p4,
    copy_frozen_audio_contract,
    import_sounds,
    sound_manifest_io,
)

# --- material decomposition: shared foundation + domain builder modules ---
# RUNTIME_CONTENT_ROOT and the material helpers/constants now live in
# import_assets_materials.py; the water/terrain/weather builders in their own
# modules. Re-imported here so this module's remaining code and callers resolve
# them unchanged (import_assets.<name>).
from import_assets_materials import (
    CONTENT_ROOT,
    RUNTIME_CONTENT_ROOT,
    TerrainBaker_RoadType,
    import_texture,
    _coverage_default_texture,
    _expr,
    _fresh_material,
    _matte,
)
from import_assets_sky import (
    REMASTERED_MOON_CONTENT_ROOT,
    REMASTERED_MOON_DISCS,
    REMASTERED_MOON_SIDECAR,
    REMASTERED_SKY_CONTENT_ROOT,
    REMASTERED_SKY_SIDECAR,
    REMASTERED_SKY_STARS_RUNTIME,
    import_remastered_moons,
    import_remastered_sky,
)
from import_assets_ui import (
    import_cursors,
    import_item_icons,
    import_preworld_art,
    import_spell_icons,
)
from import_assets_water import (
    build_water_surface_material,
    build_water_underwater_material,
    build_water_underwater_reviewed_bodies,
)
from import_assets_terrain import build_terrain_array, build_texture_array, build_splat_array_material
from import_assets_weather import (
    build_surface_weather_mf,
    build_snow_accumulation_material,
    build_snow_shell_material,
)
# --- portal/particle/marker material cluster now lives in import_assets_portal.py; re-imported
# so this module's remaining code and callers resolve import_assets.<name> unchanged. ---
from import_assets_portal import (
    PORTAL_PROTOTYPE_ROOT,
    PORTAL_PROTOTYPE_MESH_NAME,
    PORTAL_PROTOTYPE_MESH,
    PORTAL_OUTER_RENT_THRESHOLD,
    PORTAL_PROTOTYPE_LAYERS,
    build_particle_material,
    build_marker_material,
    portal_remastered_asset_row,
    _validate_portal_prototype_source,
    _save_generated_portal_asset,
    build_portal_flow_material,
    _build_portal_flow_instance,
    _configure_portal_tunnel_mesh,
    build_portal_backdrop_material,
    _portal_radial_warp_graph,
    build_portal_composite_material,
    build_portal_warp_material,
    build_portal_dissolve_material,
    build_portal_nebula_cloud_material,
    build_body_dissolve_material,
)
from import_assets_particles import import_particles
from import_assets_portal_passes import (
    PORTAL_PROTOTYPE_SOURCE,
    import_portalspace,
    import_remastered_portal_space,
)
from import_assets_meshes import (
    GLTF_ASSETS_PIPE,
    GLTF_PIPE,
    SHARED_ROOT,
    SHARD_I,
    SHARD_N,
    _mapped_mesh_present,
    _shard_config,
    _shared_keepalive,
    chunk_missing_shared_assets,
    configure_gltf_assets_pipe,
    enable_instanced_usage,
    find_static_mesh,
    import_shared_materials,
    make_shared_pipeline,
    preload_shared_materials,
    prepare_dest,
    run_pass,
    scripted_import,
    shared_enabled,
    warn_if_default_materials,
)
from import_assets_surface_variants import build_surface_shader_variants, verify_shader_maps


# --- authored render-asset builders (MPCs, override, shared-surface master, volcanic
# masters) now live in import_assets_authored.py; re-imported so import_assets.<name> and
# this module's remaining code resolve unchanged. ---
from import_assets_authored import (
    build_world_origin_mpc,
    build_weather_mpc,
    build_biome_motion_mpc,
    build_override_material,
    build_shared_surface_master,
    build_volcanic_pillar_material,
    build_volcanic_relief_material,
)

from import_assets_ground import (
    _existing_holtburg_turf,
    _existing_tundra_ground,
    _existing_volcanic_ground,
    _terrain_puddle_affinity,
    _tundra_ground_from_manifest,
    _volcanic_ground_from_manifest,
    import_holtburg_town_turf,
    import_tundra_ground_surface,
    import_volcanic_ground_surface,
)
from import_assets_surface_passes import (
    build_and_apply_shared_surface_masters,
    import_overrides,
    import_surface_response,
    import_surface_response_only,
    import_terrain,
)
from import_assets_runtime_content import build_authored_runtime_content, write_authored_runtime_sidecars
from import_assets_dispatch import run_focused_pass


def main():
    src = os.path.abspath(env("AC_IMPORT_SRC") or
                          os.path.join(os.path.dirname(__file__), "..", "..", "datpipe", "out"))
    ids = [s.strip().lower() for s in env("AC_IMPORT_IDS").split(",") if s.strip()]
    try:
        limit = int(env("AC_IMPORT_LIMIT", "0"))
    except ValueError:
        limit = 0

    tools = unreal.AssetToolsHelpers.get_asset_tools()

    if run_focused_pass(tools, src):
        return

    # Shared material/texture harvest (dedup): must run before any model pass so Reference-mode
    # imports have MICs to point at. Falls back to the stock per-asset path if disabled or the
    # harvest files are missing.
    shared_pipeline = None
    if shared_enabled():
        # Sharded workers NEVER (re)write the harvest: N editors saving the same Shared
        # packages is a corruption race, and AC_IMPORT_FORCE would otherwise defeat the
        # hash-gate and trigger exactly that. The orchestrator harvests solo
        # (AC_IMPORT_HARVEST_ONLY) first; workers only preload + reference. A missing
        # harvest degrades to the stock per-surface fallback (warned), not a crash.
        if SHARD_N > 1 or import_shared_materials(tools, src):
            preload_shared_materials()  # mesh factories ResolveObject these -- must stay loaded
            shared_pipeline = make_shared_pipeline(harvest=False)

            # Fresh imports consume KHR_materials_emissive_strength directly. Existing
            # shared MICs are content-addressed and intentionally skipped by the harvest,
            # so migrate their scalar in place from the current source definitions. Run
            # this only in the solo harvest process; sharded workers must never race saves.
            if SHARD_N == 1:
                # `sys` is the module-level import (line 31). A nested `import sys` here made it a
                # main()-local, leaving the later sys.path.append on the sharded worker-0 singleton
                # path (SHARD_N>1, which skips this branch) an UnboundLocalError.
                sys.path.append(os.path.dirname(os.path.abspath(__file__)))
                import fix_material_emissive
                emissive_chunks = sorted(
                    glob.glob(os.path.join(src, "shared_materials_*.gltf"))
                )
                emissive_fp = files_fingerprint(
                    emissive_chunks,
                    salt=code_salt(
                        fix_material_emissive.load_strengths,
                        fix_material_emissive.fix_all,
                    ),
                )
                if pass_should_skip("emissive_fix", emissive_fp, []):
                    unreal.log("[import_assets] emissive fix: already applied (skipped)")
                else:
                    fix_material_emissive.fix_all(src)
                    pass_record("emissive_fix", emissive_fp)

    # AC_IMPORT_HARVEST_ONLY=1: stop after the shared harvest. The sharded-import
    # orchestrator runs this solo BEFORE spawning workers -- N workers harvesting the
    # same Shared assets concurrently would race on the same packages.
    if env_flag("AC_IMPORT_HARVEST_ONLY", "0"):
        unreal.log("[import_assets] AC_IMPORT_HARVEST_ONLY set; exiting after the shared harvest")
        return
    if SHARD_N > 1:
        unreal.log(f"[import_assets] sharded worker {SHARD_I}/{SHARD_N}: model passes take "
                   f"every {SHARD_N}th file; singleton passes run on worker 0 only")

    # Detail report (plan 3.3), covering the model passes and every singleton pass
    # below. Written only when AC_IMPORT_DIAGNOSTICS_FILE is set (the orchestrator
    # sets it for a measurement run); otherwise it is a no-op and the import is
    # unchanged.
    diag_path = env("AC_IMPORT_DIAGNOSTICS_FILE") or None
    if diag_path and SHARD_N > 1:
        # Every shard inherits the SAME path from the launcher's env; without a
        # per-shard suffix each DetailReport would atomically replace the last and
        # the file would hold only one worker's data. Mirror the cohort launcher's
        # per-worker naming.
        _base, _ext = os.path.splitext(diag_path)
        diag_path = f"{_base}.shard{SHARD_I}{_ext}"
    report = import_detail.DetailReport(
        diag_path, "static", src, extra={
            "shard_index": SHARD_I, "shard_count": SHARD_N,
            "ids": ids or None, "limit": limit,
            # Scope note (review 3.3): the report starts here, AFTER the shared-
            # material harvest + emissive migration above, so those are deliberately
            # not part of this profile.
            "excludes": "shared-material harvest (runs before this report starts)"})

    # Stage 4 model/singleton split (sharded static import). The launcher runs N sharded MODEL
    # workers with AC_IMPORT_SKIP_SINGLETONS=1, merges their private .shard manifests, then runs ONE
    # unsharded AC_IMPORT_SINGLETONS_ONLY=1 pass. Singletons like import_particles read the CANONICAL
    # model manifests (setup_meshes.json), which only hold EVERY shard's meshes AFTER the merge -- so
    # they must run once, after it, never inline on worker 0 before the other shards have landed.
    singletons_only = env("AC_IMPORT_SINGLETONS_ONLY", "0") not in ("0", "", "false", "False")
    skip_singletons = env("AC_IMPORT_SKIP_SINGLETONS", "0") not in ("0", "", "false", "False")

    # Setups (id-filterable, count-cappable). AC_IMPORT_SKIP_SETUPS=1 skips the whole setup
    # pass -- useful when the 5,935 setups are already imported and you only want to (re)import
    # terrain, which otherwise costs a needless full re-import of every setup mesh.
    if singletons_only or env("AC_IMPORT_SKIP_SETUPS", "0") not in ("0", "", "false", "False"):
        if not singletons_only:
            unreal.log("[import_assets] AC_IMPORT_SKIP_SETUPS set; skipping setup import")
    else:
        setups = sorted(glob.glob(os.path.join(src, "setup_0x*.gltf")))
        if ids:
            # An id selects its canonical mesh AND its placement variants (setup_<id>_p<key>):
            # the runtime resolves wielded objects to the variant, so a scoped import that
            # skipped them would leave those objects falling back to the canonical pose.
            want = {f"setup_{x}" for x in ids}
            variant_prefixes = tuple(f"setup_{x}_p" for x in ids)
            setups = [f for f in setups
                      if (n := os.path.splitext(os.path.basename(f))[0].lower()) in want
                      or n.startswith(variant_prefixes)]
        if limit > 0:
            setups = setups[:limit]
        setups = setups[SHARD_I::SHARD_N]
        unreal.log(f"[import_assets] {len(setups)} setup(s) from {src}")
        if setups:
            run_pass(tools, setups, "setup_meshes.json", "setups", shared_pipeline,
                     report=report)

    # GfxObj (0x01) models referenced by static scene objects (buildings/props). These aren't in the
    # 0x02 Setup export, so datpipe's export-objects emits them as gfxobj_0x*.gltf. Import them into the
    # SAME model map (setup_meshes.json) keyed by full id (0x0100XXXX) -- the subsystem resolves a scene
    # object's model by full id, so 0x01 and 0x02 share one map. Always run (cheap; not part of the bulk).
    gfxobjs = [] if singletons_only else sorted(glob.glob(os.path.join(src, "gfxobj_0x*.gltf")))
    if ids:
        # AC_IMPORT_IDS scopes every model pass, so a subset/force run can't fan out into a full
        # gfxobj/envcell re-import (0x01/0x02 ids select gfxobjs; 8-hex shape keys select envcells).
        want = {f"gfxobj_{x}" for x in ids}
        gfxobjs = [f for f in gfxobjs if os.path.splitext(os.path.basename(f))[0].lower() in want]
    gfxobjs = gfxobjs[SHARD_I::SHARD_N]
    if gfxobjs:
        unreal.log(f"[import_assets] {len(gfxobjs)} gfxobj(s) from {src}")
        run_pass(tools, gfxobjs, "setup_meshes.json", "gfxobjs", shared_pipeline,
                 report=report)

    # Dungeon/interior EnvCell geometry (ADR 0003 P3): ONE mesh per unique shape, imported into its
    # OWN map (envcell_meshes.json) keyed by the u32 shape key (8 hex; see datpipe EnvCells.cs),
    # which the runtime resolves per cell from the envcells manifest -- each cell's tileset is then
    # applied at spawn via the slot-map sidecar copied below. Hash-skipped like setups.
    envcells = [] if singletons_only else sorted(glob.glob(os.path.join(src, "envcell_0x*.gltf")))
    if ids:
        want = {f"envcell_{x}" for x in ids}
        envcells = [f for f in envcells if os.path.splitext(os.path.basename(f))[0].lower() in want]
    envcells = envcells[SHARD_I::SHARD_N]
    if envcells:
        unreal.log(f"[import_assets] {len(envcells)} envcell mesh(es) from {src}")
        run_pass(tools, envcells, "envcell_meshes.json", "envcells", shared_pipeline,
                 report=report)
    if SHARD_I == 0 and not singletons_only:
        with report.pass_timer("shape_slots"):
            copy_shape_slots(src)  # shape key -> per-slot surface index map (runtime retexture)

    # Landblock terrain + splat. AC_IMPORT_SKIP_TERRAIN=1 skips the whole terrain pass -- useful when
    # terrain is already imported and you're only iterating on models (re-importing 225 heightmeshes +
    # rebuilding the splat array/material is the slow tail of a model-only verify loop).
    if singletons_only or env("AC_IMPORT_SKIP_TERRAIN", "0") not in ("0", "", "false", "False"):
        if not singletons_only:
            unreal.log("[import_assets] AC_IMPORT_SKIP_TERRAIN set; skipping terrain import")
    elif SHARD_I != 0:
        unreal.log("[import_assets] sharded worker > 0: terrain pass left to worker 0")
    else:
        lands = sorted(glob.glob(os.path.join(src, "land_0x*.gltf")))
        unreal.log(f"[import_assets] {len(lands)} landblock(s) from {src}")
        if lands:
            run_pass(tools, lands, "landblock_meshes.json", "landblocks", report=report)
        # Terrain splat: per-type textures + per-landblock control maps + splat material + manifest.
        with report.pass_timer("terrain"):
            import_terrain(tools, src)
        # Full-world terrain blobs the runtime streams (heightmesh + per-landblock control generated on
        # the fly). The per-type ground-texture array + splat material built by import_terrain are reused.
        with report.pass_timer("terrain_world"):
            copy_terrain_world(src)

    if SHARD_I != 0:
        # Every remaining pass is a singleton (manifest copies, overrides, particles):
        # concurrent workers would race writing the same files/assets, and worker 0 covers them.
        unreal.log("[import_assets] sharded worker done (model passes only)")
        report.finish("ok")
        return

    if skip_singletons:
        # Sharded MODEL pass (worker 0). The singletons below read the CANONICAL model manifests,
        # which only hold every shard's meshes after the launcher merges the .shard files -- so the
        # launcher defers them to a single unsharded AC_IMPORT_SINGLETONS_ONLY pass run AFTER merge.
        unreal.log("[import_assets] AC_IMPORT_SKIP_SINGLETONS set; singletons deferred to the "
                   "post-merge pass")
        report.finish("ok")
        return

    # Placement manifests (buildings/props + procedural scenery): pure data (models already imported
    # above), so just copy datpipe's manifests into Content/AcAssets where the runtime subsystem loads them.
    # Each copy is timed as its own pass; the copy_manifest calls stay direct (string
    # literal + section kwarg at the call site) so the copy_manifest schema guard in
    # test_manifest_io.py can still see which callers pass a section.
    with report.pass_timer("manifest:scene_objects"):
        copy_manifest(src, "landblock_objects.json", "scene objects", section="objects")
    with report.pass_timer("manifest:scenery"):
        copy_manifest(src, "landblock_scenery.json", "scenery", section="objects")
    with report.pass_timer("manifest:envcell_placements"):
        copy_manifest(src, "landblock_envcells.json", "envcells", section="cells")  # dungeon/interior placements (ADR 0003 P3)
    with report.pass_timer("placement_bins"):
        copy_placement_bins(src)  # packed whole-world placement blobs; take precedence over the JSONs above
    with report.pass_timer("runtime_bound_mesh"):
        copy_runtime_bound_mesh(src)
    with report.pass_timer("coverage_world"):
        copy_coverage_world(src)  # ACCV v3 binary + manifest; validated and staged as one artifact
    with report.pass_timer("water_artifacts"):
        copy_water_artifacts(src)
    with report.pass_timer("biome_artifacts"):
        copy_biome_artifacts(src)
    with report.pass_timer("manifest:setup_lights"):
        copy_manifest(src, "setup_lights.json", "setup lights")     # per-setup AC light sources (dungeon glow)
    with report.pass_timer("manifest:weather_profiles"):
        copy_manifest(src, "weather_profiles.json", "weather profiles")  # ADR 0015 global profiles + terrain climates
    with report.pass_timer("manifest:audio_p4"):
        copy_frozen_audio_contract(src)
    # A product bundle deliberately contains no generated /Game/AcAssets tree. Rebuild
    # the retail sound corpus here, in the singleton phase, so a clean editor-less
    # install creates both the USoundWave packages and sound_assets.json before the
    # rendition catalog is joined. The sounds-only entry point remains useful for
    # focused iteration, but cannot be a hidden prerequisite of the production pack.
    with report.pass_timer("sounds"):
        import_sounds(tools, src)
    with report.pass_timer("manifest:placement_variants"):
        copy_manifest(src, "setup_placements.json", "placement variants")  # (setup, placement) -> mesh-key suffix
    with report.pass_timer("manifest:surface_response"):
        copy_manifest(src, "surface_response.json", "surface response")  # Surface DID -> P6A response constants
    with report.pass_timer("manifest:surface_response_coverage"):
        copy_manifest(src, "surface_response_coverage.json", "surface response coverage")
    with report.pass_timer("manifest:setup_surface_slots"):
        copy_manifest(src, "setup_surface_slots.json", "setup surface slots")  # setup slot -> Surface DID

    # Weather surface response (ADR 0016 P0): the MPC_AcWeather driver collection + its manifest.
    with report.pass_timer("surface_response_mpc"):
        import_surface_response(tools)
    # ADR 0016 P3: ordinary harvested AC surfaces use Mattekar-owned coverage-aware parents.
    with report.pass_timer("shared_surface_masters"):
        build_and_apply_shared_surface_masters(tools, src)

    # Runtime per-object texture overrides: import the override target textures, build the
    # master material, and pass setup_overrides.json + override_assets.json to the runtime.
    # AC_IMPORT_SKIP_OVERRIDES=1 skips this (re-importing ~154 textures + rebuilding the master
    # material runs unconditionally otherwise -- it isn't hash-gated, so it dominates an otherwise
    # all-skipped warm re-run). Skip it when iterating on models, not overrides.
    if env_flag("AC_IMPORT_SKIP_OVERRIDES", "0"):
        unreal.log("[import_assets] AC_IMPORT_SKIP_OVERRIDES set; skipping override import")
    else:
        with report.pass_timer("overrides"):
            import_overrides(tools, src)

    # Real SpellTable icon textures for the native action bar (ADR 0013 A2).
    with report.pass_timer("spell_icons"):
        import_spell_icons(tools, src)

    # Layered inventory textures for ADR 0017 P1.
    with report.pass_timer("item_icons"):
        import_item_icons(tools, src)

    # Deterministic client and Mattekar cursor variants for ADR 0023.
    with report.pass_timer("cursors"):
        import_cursors(tools, src)

    # Retail character-creation presentation set for ADR 0020 (map, illustrations, lore).
    with report.pass_timer("preworld_art"):
        import_preworld_art(tools, src)

    # DAT particle emitters (portal swirls, campfire flames): textures + master material +
    # manifests. Hash-gated; the particle meshes themselves ride the gfxobj pass above.
    with report.pass_timer("particles"):
        import_particles(tools, src)

    # Mirror the two runtime manifests just produced (preworld_art.json, particle_assets.json)
    # from manifests/ to the AcAssets root so a cookless set serves them as loose artifacts
    # (RUNTIME_LOOSE_FILES). Runs after both producing passes; idempotent digest-checked copy.
    with report.pass_timer("loose_runtime_manifests"):
        stage_loose_runtime_manifest("preworld_art.json")
        stage_loose_runtime_manifest("particle_assets.json")

    # Portal-space visual (ADR 0012 P2): authored compositor/effect materials plus the source-DID
    # manifest. The exact tunnel mesh and surface textures resolve from the cookless Local archive.
    with report.pass_timer("portalspace"):
        import_portalspace(tools)
    with report.pass_timer("surface_shader_variants"):
        build_surface_shader_variants(tools)

    # D3DService world-marker master material (ADR 0008 B2c). No external inputs, so gate on its
    # own source: build once, skip on warm re-runs (like the sheen fix). Missing asset re-runs.
    marker_fp = code_salt(build_marker_material, _expr)
    if pass_should_skip("marker_mat", marker_fp, [
            f"{RUNTIME_CONTENT_ROOT}/M_AcMarker.M_AcMarker"]):
        unreal.log("[import_assets] marker material: unchanged (skipped)")
    else:
        with report.pass_timer("marker_material"):
            build_marker_material(tools)
        pass_record("marker_mat", marker_fp)

    # Kill the glTF-default specular sheen on any MIC imported from a pre-
    # KHR_materials_specular datpipe export (new exports are correct at the source --
    # see datpipe Exporter.cs SpecularOff). One-time migration: scanning all 37k+ MICs
    # loads every one, so hash-gate it like the other singleton passes (re-runs only
    # when fix_all's source changes, or under AC_IMPORT_FORCE; idempotent either way).
    sys.path.append(os.path.dirname(os.path.abspath(__file__)))
    import fix_material_sheen
    sheen_fp = code_salt(fix_material_sheen.fix_all)
    if pass_should_skip("sheen_fix", sheen_fp, []):
        unreal.log("[import_assets] sheen fix: already applied (skipped)")
    else:
        with report.pass_timer("sheen_fix"):
            fix_material_sheen.fix_all()
        pass_record("sheen_fix", sheen_fp)

    # Reset textures Interchange misclassified as normal maps before scripted_import
    # disabled the detection heuristic (TC_Normalmap/BC5 drops the blue channel -- green
    # lifestones). One-time migration, hash-gated like the sheen fix; idempotent.
    import fix_normalmap_textures
    nm_fp = code_salt(fix_normalmap_textures.fix_all)
    if pass_should_skip("normalmap_fix", nm_fp, []):
        unreal.log("[import_assets] normal-map fix: already applied (skipped)")
    else:
        with report.pass_timer("normalmap_fix"):
            fix_normalmap_textures.fix_all()
        pass_record("normalmap_fix", nm_fp)

    report.finish("ok")


# Narrow import entry scripts set their environment and import this module to run. Library callers
# (e.g. rebuilding a single material) set AC_IMPORT_ASSETS_LIBRARY=1 to import the helpers without
# running the full pipeline, mirroring import_gfx's AC_IMPORT_GFX_LIBRARY guard.
if not env_flag("AC_IMPORT_ASSETS_LIBRARY", "0"):
    main()
