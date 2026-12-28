"""Build Classic terrain, texture overrides, and shared SurfaceResponse materials."""

import glob
import json
import os
import sys

import unreal

import manifest_io
from biome_motion_material import build_biome_motion_mf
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
from import_assets_inputs import code_salt, files_fingerprint
from import_assets_manifests import copy_manifest, manifest_path, pass_record, pass_should_skip
from import_assets_materials import (
    CONTENT_ROOT,
    RUNTIME_CONTENT_ROOT,
    TerrainBaker_RoadType,
    _coverage_default_texture,
    _expr,
    _matte,
    import_texture,
)
from import_assets_meshes import SHARED_ROOT
from import_assets_portal_effects import build_body_dissolve_material
from import_assets_surface_variants import build_surface_shader_variants
from import_assets_terrain import build_splat_array_material, build_terrain_array
from import_assets_water import (
    build_water_surface_material,
    build_water_underwater_material,
    build_water_underwater_reviewed_bodies,
)
from import_assets_weather import (
    build_snow_accumulation_material,
    build_surface_weather_mf,
)
from manifest_io import read_json_manifest, write_json_atomic
from shared_surface_kinds import (
    classify_surviving_surface_parent,
    is_shared_surface_name,
    load_shared_surface_kinds,
    require_complete_shared_surface_masters,
    resolve_shared_surface_master,
)


def import_surface_response(tools):
    """ADR 0016 P0: build MPC_AcWeather and write surface_assets.json (the runtime manifest
    UAcAssetLibrary loads to reach the collection). Not hash-gated -- the MPC builder is itself
    idempotent (stable GUIDs) and the manifest is a single line."""
    mpc_obj = build_weather_mpc(tools)
    if mpc_obj is None:
        return
    snow_material = build_snow_accumulation_material(tools)
    build_world_origin_mpc(tools)
    biome_mpc = build_biome_motion_mpc(tools)
    manifest = {"weather_mpc": mpc_obj,
                "biome_motion_mpc": biome_mpc,
                "snow_accumulation_material": snow_material}
    out = manifest_path("surface_assets.json")
    os.makedirs(os.path.dirname(out), exist_ok=True)
    write_json_atomic(out, manifest, indent=1)
    unreal.log(f"[import_assets] surface-response manifest -> {out}")


def import_surface_response_only(tools, source_dir=None):
    """Fast ADR 0016 iteration: rebuild the MPC, material function, and existing terrain master
    without reimporting terrain textures/control maps or walking unrelated asset families."""
    splat_json = manifest_path("terrain_splat.json")
    if not os.path.exists(splat_json):
        unreal.log_warning("[import_assets] surface-only requires terrain_splat.json; run terrain import first")
        return
    manifest = json.load(open(splat_json))
    region = manifest.get("region") or {}
    array_obj = manifest.get("array")
    idx_obj = region.get("idx")
    wt_obj = region.get("wt")
    if not all((array_obj, idx_obj, wt_obj)):
        unreal.log_warning("[import_assets] surface-only terrain manifest lacks array/idx/wt assets")
        return

    world_mpc_obj = build_world_origin_mpc(tools)
    weather_mpc_obj = build_weather_mpc(tools)
    if world_mpc_obj is None or weather_mpc_obj is None:
        return
    mf_obj = build_surface_weather_mf(tools, weather_mpc_obj, world_mpc_obj=world_mpc_obj)
    if mf_obj is None:
        return
    material = build_splat_array_material(
        tools, array_obj, idx_obj, wt_obj, world_mpc_obj, mf_obj,
        terrain_puddle_affinity=_terrain_puddle_affinity(
            source_dir=source_dir, saved_manifest=manifest),
        tundra_ground=_existing_tundra_ground(),
        volcanic_ground=_existing_volcanic_ground(),
        holtburg_turf=_existing_holtburg_turf())
    if material is None:
        return
    build_water_surface_material(tools, world_mpc_obj, weather_mpc_obj)
    build_water_underwater_material(tools)
    build_water_underwater_reviewed_bodies(tools)
    manifest["material"] = material
    manifest["mpc"] = world_mpc_obj
    if source_dir:
        weather_profiles_path = os.path.join(source_dir, "weather_profiles.json")
        if os.path.exists(weather_profiles_path):
            weather_profiles = json.load(open(weather_profiles_path))
            if weather_profiles.get("schema_version", 0) >= 2:
                manifest["terrain_response"] = weather_profiles.get("terrain_climates") or []
    write_json_atomic(splat_json, manifest, indent=1)
    if source_dir:
        response_path = os.path.join(source_dir, "surface_response.json")
        try:
            response_doc = json.load(open(response_path))
        except (OSError, ValueError, TypeError) as exc:
            raise RuntimeError(
                f"surface-only requires a readable surface_response.json ({exc})"
            ) from exc
        if response_doc.get("schema_version") != 2:
            raise RuntimeError(
                "surface-only requires surface_response.json schema_version 2; "
                "run datpipe export-surface-response first"
            )
        copy_manifest(source_dir, "surface_response.json", "surface response")
        copy_manifest(source_dir, "surface_response_coverage.json", "surface response coverage")
        copy_manifest(source_dir, "setup_surface_slots.json", "setup surface slots")
    import_surface_response(tools)
    build_and_apply_shared_surface_masters(tools, source_dir)
    # Composed characters do not use the harvested shared-surface parents. Their palette and
    # texture-override masters embed compose_wet_only directly, so every surface-graph iteration
    # must rebuild those masters too or live armor silently keeps the previous compiled response.
    library_flag = os.environ.get("AC_IMPORT_GFX_LIBRARY")
    os.environ["AC_IMPORT_GFX_LIBRARY"] = "1"
    try:
        import import_gfx
    finally:
        if library_flag is None:
            os.environ.pop("AC_IMPORT_GFX_LIBRARY", None)
        else:
            os.environ["AC_IMPORT_GFX_LIBRARY"] = library_flag
    mf_obj = f"{RUNTIME_CONTENT_ROOT}/MF_AcSurfaceWeather.MF_AcSurfaceWeather"
    world_mpc_obj = f"{RUNTIME_CONTENT_ROOT}/MPC_AcWorld.MPC_AcWorld"
    coverage_default_obj = f"{RUNTIME_CONTENT_ROOT}/T_AcCoverageDefault.T_AcCoverageDefault"
    surface_args = dict(mf_obj=mf_obj, world_mpc_obj=world_mpc_obj,
                        coverage_default_obj=coverage_default_obj)

    palette_path = manifest_path("palette_assets.json")
    try:
        palette_manifest = json.load(open(palette_path))
    except (OSError, ValueError, TypeError) as exc:
        raise RuntimeError(
            f"surface-only requires a readable palette_assets.json ({exc})"
        ) from exc
    if not isinstance(palette_manifest, dict):
        raise RuntimeError("surface-only requires palette_assets.json with an object root")
    palette_textures = palette_manifest.get("textures")
    if not isinstance(palette_textures, dict):
        raise RuntimeError("surface-only requires palette_assets.json with a textures object")
    first_index_path = next((entry.get("index") for entry in
                             palette_textures.values()
                             if isinstance(entry, dict)
                             and isinstance(entry.get("index"), str)
                             and entry.get("index")), None)
    first_index = unreal.load_asset(first_index_path) if first_index_path else None
    if not first_index:
        raise RuntimeError(
            "surface-only requires palette_assets.json with a loadable index texture"
        )
    import_gfx.build_palette_lut_material(tools, default_idx_tex=first_index, **surface_args)
    import_gfx.build_palette_lut_material(
        tools, default_idx_tex=first_index, translucent=True, **surface_args)

    override_path = manifest_path("override_assets.json")
    try:
        override_manifest = json.load(open(override_path))
    except (OSError, ValueError, TypeError) as exc:
        raise RuntimeError(
            f"surface-only requires a readable override_assets.json ({exc})"
        ) from exc
    if not isinstance(override_manifest, dict):
        raise RuntimeError("surface-only requires override_assets.json with an object root")
    override_textures = override_manifest.get("textures")
    if not isinstance(override_textures, dict):
        raise RuntimeError("surface-only requires override_assets.json with a textures object")
    first_override_path = next((path for path in override_textures.values()
                                if isinstance(path, str) and path), None)
    first_override = unreal.load_asset(first_override_path) if first_override_path else None
    if not first_override:
        raise RuntimeError(
            "surface-only requires override_assets.json with a loadable texture"
        )
    build_override_material(tools, first_override, **surface_args)
    build_body_dissolve_material(tools)
    build_surface_shader_variants(tools)
    unreal.log("[import_assets] surface-only rebuild complete")


def import_terrain(tools, src):
    """Import per-type ground textures (-> Texture2DArray) + per-landblock index/weight control maps,
    build the array splat material, and write terrain_splat.json (the runtime manifest)."""
    dm_path = os.path.join(src, "terrain_manifest.json")
    if not os.path.exists(dm_path):
        unreal.log_warning(f"[import_assets] no terrain_manifest.json under {src}; skipping terrain")
        return
    dm = json.load(open(dm_path))

    # Hash-gate the whole pass: it isn't per-file skipped by run_pass, so without this it re-imports
    # every ground/control texture + rebuilds the array & splat material on EVERY run. Inputs = the
    # manifest + per-type ground PNGs + the region control-map pair.
    inputs = [dm_path] + [os.path.join(src, "terrain", f"terrain_{h}.png") for h in dm.get("types", [])]
    weather_profiles_path = os.path.join(src, "weather_profiles.json")
    if os.path.exists(weather_profiles_path):
        inputs.append(weather_profiles_path)
    _rgn = dm.get("region") or {}
    if _rgn.get("idx"):
        inputs.append(os.path.join(src, _rgn["idx"]))
    if _rgn.get("wt"):
        inputs.append(os.path.join(src, _rgn["wt"]))
    # Salt on every function whose body shapes the terrain output, incl. the shared helpers the build
    # funcs call (import_texture holds the control-map srgb/nearest/no-mip settings; _expr builds every
    # material node) + the road-type constant -- else a change to those would silently skip the rebuild.
    inputs.append(os.path.join(os.path.dirname(__file__), "volcanic_surface_sampling.py"))
    inputs.append(os.path.join(os.path.dirname(__file__), "volcanic_combined_read.py"))
    inputs.append(os.path.join(os.path.dirname(__file__), "volcanic_contact_blend.py"))
    inputs.append(os.path.join(os.path.dirname(__file__), "terrain_splat_inputs.py"))
    inputs.append(os.path.join(os.path.dirname(__file__), "terrain_splat_enhancement.py"))
    fp = files_fingerprint(inputs, salt=code_salt(
        import_terrain, build_terrain_array, build_splat_array_material, build_world_origin_mpc,
        build_weather_mpc, build_surface_weather_mf,
        import_texture, _coverage_default_texture, _expr, _matte)
        + f":road{TerrainBaker_RoadType}")
    splat_json = manifest_path("terrain_splat.json")
    if pass_should_skip("terrain", fp, [
            f"{RUNTIME_CONTENT_ROOT}/M_AcTerrainSplat.M_AcTerrainSplat",
            f"{RUNTIME_CONTENT_ROOT}/MPC_AcWorld.MPC_AcWorld",
            f"{RUNTIME_CONTENT_ROOT}/MPC_AcWeather.MPC_AcWeather",
            f"{RUNTIME_CONTENT_ROOT}/MF_AcSurfaceWeather.MF_AcSurfaceWeather", splat_json]):
        unreal.log("[import_assets] terrain: unchanged (skipped)")
        return

    # Per-type ground textures (sRGB diffuse) -> slices of one global Texture2DArray.
    tex_dir = f"{CONTENT_ROOT}/terrain"
    type_paths = {}
    for hexname in dm.get("types", []):
        png = os.path.join(src, "terrain", f"terrain_{hexname}.png")
        if not os.path.exists(png):
            continue
        obj = import_texture(tools, png, tex_dir, srgb=True,
                             compression=unreal.TextureCompressionSettings.TC_DEFAULT)
        if obj:
            type_paths[hexname.lower()] = obj
    array_obj = build_terrain_array(tools, type_paths)
    if array_obj is None:
        unreal.log_warning("[import_assets] terrain array build failed; skipping terrain material/manifest")
        return

    # One continuous region control texture pair (sampled by world position):
    #   idx: linear, uncompressed, NEAREST, no mips (type bytes must stay exact).
    #   wt:  linear, uncompressed, bilinear (smooth blends).
    region = dm.get("region")
    if not region:
        unreal.log_warning("[import_assets] manifest has no region block; skipping terrain")
        return
    ctrl_dir = f"{CONTENT_ROOT}/terrain_ctrl"
    uncompressed = unreal.TextureCompressionSettings.TC_VECTOR_DISPLACEMENTMAP
    idx_obj = import_texture(tools, os.path.join(src, region["idx"]), ctrl_dir, srgb=False,
                             compression=uncompressed, nearest=True, no_mip=True)
    wt_obj = import_texture(tools, os.path.join(src, region["wt"]), ctrl_dir, srgb=False,
                            compression=uncompressed, no_mip=True)
    unreal.log(f"[import_assets] terrain: {len(type_paths)} type textures, region {region['nx']}x{region['ny']} blocks")

    mpc_obj = build_world_origin_mpc(tools)
    # ADR 0016: the weather driver MPC + the shared surface-response function the splat composes.
    weather_mpc_obj = build_weather_mpc(tools)
    mf_obj = build_surface_weather_mf(tools, weather_mpc_obj, world_mpc_obj=mpc_obj) if weather_mpc_obj else None
    terrain_affinity = _terrain_puddle_affinity(source_dir=src)
    material = build_splat_array_material(
        tools, array_obj, idx_obj, wt_obj, mpc_obj, mf_obj,
        terrain_puddle_affinity=terrain_affinity,
        tundra_ground=_existing_tundra_ground(),
        volcanic_ground=_existing_volcanic_ground(),
        holtburg_turf=_existing_holtburg_turf())
    build_water_surface_material(tools, mpc_obj, weather_mpc_obj)
    build_water_underwater_material(tools)
    build_water_underwater_reviewed_bodies(tools)

    terrain_response = []
    if os.path.exists(weather_profiles_path):
        weather_profiles = json.load(open(weather_profiles_path))
        if weather_profiles.get("schema_version", 0) >= 2:
            terrain_response = weather_profiles.get("terrain_climates") or []

    manifest = {
        "material": material,
        "mpc": mpc_obj,                      # MPC_AcWorld (the world-origin rebasing offset)
        "array": array_obj,                  # global Texture2DArray (slice = terrain type value)
        "terrain_response": terrain_response,
        "region": {                          # one control texture pair, mapped to world by these bounds
            "idx": idx_obj, "wt": wt_obj,
            "minLbX": region["minLbX"], "minLbY": region["minLbY"],
            "nx": region["nx"], "ny": region["ny"],
        },
    }
    out = manifest_path("terrain_splat.json")
    os.makedirs(os.path.dirname(out), exist_ok=True)
    write_json_atomic(out, manifest, indent=1)
    pass_record("terrain", fp)   # gate the next run's terrain pass on these same inputs
    unreal.log(f"[import_assets] terrain manifest -> {out}")


def build_and_apply_shared_surface_masters(tools, source_dir=None):
    """Build the three AC surface parents, apply DAT-authored response constants, and reparent MICs.

    The MIC name is only the stable Surface DID identity exported by datpipe. Weather semantics come
    exclusively from surface_response.json; missing or malformed records use the documented Neutral
    constants rather than texture names, slot names, or decoded image content.
    """
    # Capture the source-authored blend kind BEFORE rebuilding any parent. _fresh_material deletes and
    # recreates an existing master at the same path; UE correctly clears loaded MIC parent pointers when
    # that asset is deleted. Inferring the kind from Parent after the rebuild therefore strands every MIC
    # on Parent=None and renders WorldGridMaterial. The harvest glTF is the authoritative OPAQUE/MASK/BLEND
    # source and also lets this pass repair packages already damaged by the old ordering.
    source_kinds = load_shared_surface_kinds(source_dir) if source_dir else {}
    if not source_kinds:
        unreal.log_warning("[import_assets] no source-authored shared surface kinds; "
                           "using surviving parents plus Opaque orphan recovery")

    mf_obj = f"{RUNTIME_CONTENT_ROOT}/MF_AcSurfaceWeather.MF_AcSurfaceWeather"
    world_mpc_obj = f"{RUNTIME_CONTENT_ROOT}/MPC_AcWorld.MPC_AcWorld"
    if not all(unreal.EditorAssetLibrary.does_asset_exist(p) for p in (mf_obj, world_mpc_obj)):
        unreal.log_warning("[import_assets] P3 shared masters need MF_AcSurfaceWeather + MPC_AcWorld")
        return
    # Also retain the current classification for MICs not present in this harvest. A sharded
    # or intentionally reduced source set must not orphan older material instances.
    registry = unreal.AssetRegistryHelpers.get_asset_registry()
    instances = []
    for data in registry.get_assets_by_path(f"{SHARED_ROOT}/Materials", recursive=True):
        inst = data.get_asset()
        if inst is None or not isinstance(inst, unreal.MaterialInstanceConstant):
            continue
        name = inst.get_name().lower()
        if not is_shared_surface_name(name):
            continue
        parent = inst.get_editor_property("parent")
        parent_path = parent.get_path_name() if parent else ""
        surviving_kind = classify_surviving_surface_parent(parent_path)
        instances.append((inst, name, surviving_kind))

    coverage_default = _coverage_default_texture(tools)
    biome_mpc_obj = build_biome_motion_mpc(tools)
    biome_motion_mf_obj = build_biome_motion_mf(tools, biome_mpc_obj) if biome_mpc_obj else None
    master_paths = {
        "Opaque": build_shared_surface_master(tools, "M_AcSurfaceOpaque", "opaque", mf_obj,
                                                world_mpc_obj, coverage_default,
                                                biome_motion_mf_obj),
        "Mask": build_shared_surface_master(tools, "M_AcSurfaceMask", "mask", mf_obj,
                                              world_mpc_obj, coverage_default,
                                              biome_motion_mf_obj),
        "Blend": build_shared_surface_master(tools, "M_AcSurfaceBlend", "blend", mf_obj,
                                                world_mpc_obj, coverage_default,
                                                biome_motion_mf_obj),
    }
    masters = {
        key: unreal.load_asset(path) if path else None
        for key, path in master_paths.items()
    }
    require_complete_shared_surface_masters(masters)
    neutral = {
        "porosity": 0.45,
        "wet_darkening": 0.76,
        "wet_roughness": 0.52,
        "wet_specular": 0.50,
        "snow_retention": 0.68,
    }
    authored = {}
    response_path = os.path.join(source_dir, "surface_response.json") if source_dir else ""
    if response_path and os.path.exists(response_path):
        try:
            response_doc = json.load(open(response_path))
            if response_doc.get("schema_version") == 2:
                authored = response_doc.get("surfaces") or {}
            else:
                unreal.log_warning("[import_assets] unsupported surface_response.json schema; "
                                   "using Neutral constants")
        except (OSError, ValueError, TypeError) as exc:
            unreal.log_warning(f"[import_assets] invalid surface_response.json ({exc}); "
                               "using Neutral constants")
    else:
        unreal.log_warning("[import_assets] surface_response.json absent; using Neutral constants")

    changed = 0
    parameterized = 0
    neutral_fallbacks = 0
    opaque_recovery_names = []
    source_missing_names = []
    for inst, name, surviving_kind in instances:
        parent = inst.get_editor_property("parent")
        if name not in source_kinds:
            source_missing_names.append(name)
        kind, master, used_opaque_recovery = resolve_shared_surface_master(
            name, source_kinds, surviving_kind, masters)
        if master is None:
            raise RuntimeError(f"no loaded shared surface master for {name} ({kind})")
        if used_opaque_recovery:
            # A partial harvest cannot classify a package orphaned by an older broken run.
            # Opaque restores rendering without inventing transparency; a later complete
            # harvest remains authoritative and will move it to Mask or Blend if needed.
            opaque_recovery_names.append(name)
        parent_changed = parent != master
        if parent_changed:
            inst.set_editor_property("parent", master)
            changed += 1
        did = f"0x{int(name[len('surface_0x'):], 16):08X}"
        record = authored.get(did)
        if not isinstance(record, dict):
            record = neutral
            neutral_fallbacks += 1
        values = {
            "SurfacePorosity": record.get("porosity", neutral["porosity"]),
            "SurfaceWetDarkeningTarget": record.get("wet_darkening", neutral["wet_darkening"]),
            "SurfaceWetRoughnessTarget": record.get("wet_roughness", neutral["wet_roughness"]),
            "SurfaceWetSpecularTarget": record.get("wet_specular", neutral["wet_specular"]),
            "SurfaceSnowRetention": record.get("snow_retention", neutral["snow_retention"]),
        }
        try:
            for parameter, value in values.items():
                unreal.MaterialEditingLibrary.set_material_instance_scalar_parameter_value(
                    inst, parameter, float(value))
        except (TypeError, ValueError) as exc:
            unreal.log_warning(f"[import_assets] invalid response constants for {did}: {exc}; "
                               "using Neutral constants")
            for parameter, key in (("SurfacePorosity", "porosity"),
                                   ("SurfaceWetDarkeningTarget", "wet_darkening"),
                                   ("SurfaceWetRoughnessTarget", "wet_roughness"),
                                   ("SurfaceWetSpecularTarget", "wet_specular"),
                                   ("SurfaceSnowRetention", "snow_retention")):
                unreal.MaterialEditingLibrary.set_material_instance_scalar_parameter_value(
                    inst, parameter, neutral[key])
        parameterized += 1
        if parent_changed or did is not None:
            unreal.EditorAssetLibrary.save_loaded_asset(inst)
    if opaque_recovery_names:
        unreal.log_warning(
            f"[import_assets] recovered {len(opaque_recovery_names)} already-orphaned shared "
            "surface MIC(s) as Opaque because neither the current harvest nor a surviving "
            f"parent classified them; examples: {', '.join(opaque_recovery_names[:5])}")
    if source_missing_names:
        unreal.log_warning(
            f"[import_assets] current harvest omits {len(source_missing_names)} existing shared "
            "surface MIC(s); retained their pre-rebuild parent kind, or used Opaque recovery "
            f"when already orphaned; examples: {', '.join(source_missing_names[:5])}")
    unreal.log(f"[import_assets] P3 shared surface parents: reparented {changed} / "
               f"{len(instances)} MICs; "
               f"parameterized {parameterized}, Neutral fallback {neutral_fallbacks}, "
               f"opaque recovery {len(opaque_recovery_names)}, "
               f"absent from harvest {len(source_missing_names)}")


def import_overrides(tools, src):
    """Import runtime texture-override targets (datpipe export-textures output, PNGs named
    by SurfaceTexture 0x05 id) + build the override master material, then write
    override_assets.json (master + new_tex -> imported texture path) and pass
    setup_overrides.json through to Content/AcAssets. The bridge publishes overrides keyed
    by the 0x05 id, so the runtime loads the matching texture and re-skins the slot."""
    tex_dir = os.path.join(src, "textures")
    pngs = sorted(glob.glob(os.path.join(tex_dir, "05*.png")) + glob.glob(os.path.join(tex_dir, "05*.jpg")))

    # Hash-gate: this pass re-imports every 05* override PNG + rebuilds M_AcOverride on every run
    # otherwise. Inputs = the override PNGs + datpipe's setup_overrides.json passthrough.
    so_src = os.path.join(src, "setup_overrides.json")
    # Salt on the shared helpers too (import_texture imports each PNG; _expr builds the material nodes).
    sys.path.append(os.path.dirname(os.path.abspath(__file__)))
    import surface_weather_graph as swg
    fp = files_fingerprint(pngs + [so_src],
                           salt=code_salt(import_overrides, build_override_material, import_texture,
                                          swg.compose_wet_only, swg.build_sky_open, _expr, _matte))
    ov_json = manifest_path("override_assets.json")
    if pass_should_skip("overrides", fp, [
            f"{RUNTIME_CONTENT_ROOT}/M_AcOverride.M_AcOverride", ov_json]):
        unreal.log("[import_assets] overrides: unchanged (skipped)")
        return

    out_dir = f"{CONTENT_ROOT}/Overrides"
    textures = {}
    first_obj = None
    for png in pngs:
        stem = os.path.splitext(os.path.basename(png))[0]  # "05000EF2"
        try:
            tid = int(stem, 16)
        except ValueError:
            continue
        obj = import_texture(tools, png, out_dir, srgb=True,
                             compression=unreal.TextureCompressionSettings.TC_DEFAULT)
        if obj:
            textures[f"0x{tid:08X}"] = obj
            first_obj = first_obj or obj

    default_tex = unreal.load_asset(first_obj) if first_obj else None
    surface_assets = (f"{RUNTIME_CONTENT_ROOT}/MF_AcSurfaceWeather.MF_AcSurfaceWeather",
                      f"{RUNTIME_CONTENT_ROOT}/MPC_AcWorld.MPC_AcWorld")
    surface_ready = all(unreal.EditorAssetLibrary.does_asset_exist(path) for path in surface_assets)
    master = build_override_material(
        tools, default_tex,
        mf_obj=surface_assets[0] if surface_ready else None,
        world_mpc_obj=surface_assets[1] if surface_ready else None,
        coverage_default_obj=_coverage_default_texture(tools) if surface_ready else None)

    # Pass datpipe's setup -> { OrigTextureId -> material slot } map through unchanged.
    so_src = os.path.join(src, "setup_overrides.json")
    if not manifest_io.file_is_absent(so_src):
        overrides = read_json_manifest(so_src, default={},
                                       description="setup_overrides.json", expect=dict,
                                       remedy=manifest_io.SOURCE_EXPORT_REMEDY)
        # Validate the section before copying it through: an export present but
        # without "setups" would otherwise be published as the runtime manifest and
        # silently resolve every shop-sign override to nothing.
        manifest_io.read_json_section(overrides, "setups", so_src,
                                      description="setup_overrides.json",
                                      remedy=manifest_io.SOURCE_EXPORT_REMEDY)
        write_json_atomic(manifest_path("setup_overrides.json"), overrides, indent=1)

    manifest = {"master": master, "textures": textures}
    out = manifest_path("override_assets.json")
    os.makedirs(os.path.dirname(out), exist_ok=True)
    write_json_atomic(out, manifest, indent=1)
    pass_record("overrides", fp)   # gate the next run's override pass on these same inputs
    unreal.log(f"[import_assets] overrides: {len(textures)} textures, master={master} -> {out}")
