"""Promote authored regional terrain materials and resolve their saved bindings."""

import hashlib
import json
import os

import unreal

from holtburg_turf_manifest import resolve_holtburg_turf
from import_assets_authored import build_volcanic_pillar_material, build_volcanic_relief_material
from import_assets_manifests import read_authored_manifest
from import_assets_materials import RUNTIME_CONTENT_ROOT, TerrainBaker_RoadType, import_texture
from import_assets_surface_variants import build_surface_shader_variants
from import_assets_terrain import build_splat_array_material, build_texture_array
from manifest_io import write_json_atomic
from tundra_ground_manifest import resolve_tundra_ground
from volcanic_ground_manifest import STUDY_LANDBLOCKS, resolve_volcanic_ground


def _terrain_puddle_affinity(source_dir=None, saved_manifest=None):
    """Return the closed terrain-type affinity table exported from RegionDesc metadata.

    Missing or stale metadata fails to the conservative damp-only value. Road is a generated
    terrain type rather than a RegionDesc entry, so it is explicitly impermeable.
    """
    values = [0.0] * (TerrainBaker_RoadType + 1)
    records = None
    if source_dir:
        path = os.path.join(source_dir, "weather_profiles.json")
        if os.path.exists(path):
            weather = json.load(open(path))
            if weather.get("schema_version", 0) >= 2:
                records = weather.get("terrain_climates")
    if records is None and saved_manifest:
        records = saved_manifest.get("terrain_response")
    for record in records or []:
        index = int(record.get("terrain_index", -1))
        if 0 <= index < len(values):
            values[index] = max(0.0, min(1.0, float(record.get("puddle_affinity", 0.0))))
    values[TerrainBaker_RoadType] = 1.0
    return values


def _tundra_ground_from_manifest(manifest):
    return resolve_tundra_ground(
        manifest, lambda asset_path: unreal.load_asset(asset_path) is not None)


def _existing_tundra_ground():
    _, manifest = read_authored_manifest("terrain_splat.json", default=None)
    if manifest is None:
        return None
    return _tundra_ground_from_manifest(manifest)


def _existing_holtburg_turf():
    _, manifest = read_authored_manifest("terrain_splat.json", default=None)
    if manifest is None:
        return None
    return resolve_holtburg_turf(
        manifest, lambda asset_path: unreal.load_asset(asset_path) is not None)


def _volcanic_ground_from_manifest(manifest):
    return resolve_volcanic_ground(
        manifest, lambda asset_path: unreal.load_asset(asset_path) is not None)


def _existing_volcanic_ground():
    _, manifest = read_authored_manifest("terrain_splat.json", default=None)
    if manifest is None:
        return None
    return _volcanic_ground_from_manifest(manifest)


def import_tundra_ground_surface(tools, src):
    """Promote the authored tundra bedrock maps and rebuild only the live terrain master.

    This remains part of the shared terrain system. The material defaults safely closed;
    generated terrain supplies the accepted snow-corner ellipse as runtime parameters.
    """
    bundle_path = os.path.join(src, "tundra-exposed-bedrock.material.json")
    try:
        with open(bundle_path, "r", encoding="ascii") as handle:
            bundle = json.load(handle)
    except (OSError, ValueError, TypeError) as exc:
        raise RuntimeError(f"tundra ground surface requires a readable material bundle ({exc})") from exc
    if (bundle.get("schema") != "mattekar.authored-terrain-material.v1"
            or bundle.get("asset_id") != "tundra-exposed-bedrock"):
        raise RuntimeError("tundra ground surface material bundle identity is invalid")

    expected_roles = {"base_color", "normal", "surface", "macro_surface"}
    map_records = bundle.get("maps")
    if not isinstance(map_records, list):
        raise RuntimeError("tundra ground surface material bundle has no maps list")
    by_role = {entry.get("role"): entry for entry in map_records if isinstance(entry, dict)}
    if set(by_role) != expected_roles:
        raise RuntimeError(f"tundra ground surface maps must be exactly {sorted(expected_roles)}")

    imported = {}
    output_dir = f"{RUNTIME_CONTENT_ROOT}/SnowTundraGroundSurface"
    settings = {
        "base_color": (True, unreal.TextureCompressionSettings.TC_DEFAULT),
        "normal": (False, unreal.TextureCompressionSettings.TC_NORMALMAP),
        "surface": (False, unreal.TextureCompressionSettings.TC_MASKS),
        "macro_surface": (False, unreal.TextureCompressionSettings.TC_MASKS),
    }
    for role in sorted(expected_roles):
        record = by_role[role]
        filename = os.path.basename(str(record.get("relative_path") or ""))
        source_path = os.path.join(src, filename)
        if not filename or not os.path.isfile(source_path):
            raise RuntimeError(f"tundra ground surface {role} map is missing: {source_path}")
        actual_sha = hashlib.sha256(open(source_path, "rb").read()).hexdigest()
        if actual_sha != record.get("sha256"):
            raise RuntimeError(
                f"tundra ground surface {role} hash mismatch: {actual_sha} != {record.get('sha256')}")
        srgb, compression = settings[role]
        imported[role] = import_texture(
            tools, source_path, output_dir, srgb=srgb, compression=compression)
        if not imported[role]:
            raise RuntimeError(f"tundra ground surface failed to import {role}: {source_path}")
    imported["tile_scale_m"] = float(bundle.get("tile_scale_m", 12.0))
    imported["macro_scale_m"] = float(bundle.get("macro_scale_m", 72.0))

    splat_json, manifest = read_authored_manifest("terrain_splat.json", required=True)
    # The accepted cookless set intentionally has no imported Classic array/control UAssets.
    # Runtime binds those from the player's loose DAT-derived payload, so compile the authored
    # master against the same neutral defaults as build_authored_runtime_content().
    array_obj = f"{RUNTIME_CONTENT_ROOT}/T_AcTerrainArrayDefault.T_AcTerrainArrayDefault"
    control_default = f"{RUNTIME_CONTENT_ROOT}/T_AcCoverageDefault.T_AcCoverageDefault"
    mpc_obj = manifest.get("mpc") or f"{RUNTIME_CONTENT_ROOT}/MPC_AcWorld.MPC_AcWorld"
    mf_obj = f"{RUNTIME_CONTENT_ROOT}/MF_AcSurfaceWeather.MF_AcSurfaceWeather"
    if not all(unreal.load_asset(path) for path in
               (array_obj, control_default, mpc_obj, mf_obj)):
        raise RuntimeError("tundra ground surface terrain dependencies are incomplete")

    material = build_splat_array_material(
        tools, array_obj, control_default, control_default, mpc_obj, mf_obj,
        terrain_puddle_affinity=_terrain_puddle_affinity(),
        tundra_ground=imported,
        volcanic_ground=_existing_volcanic_ground(),
        holtburg_turf=_existing_holtburg_turf())
    if not material:
        raise RuntimeError("tundra ground surface failed to rebuild the terrain material")
    build_surface_shader_variants(tools, families={"terrain"})
    manifest["material"] = material
    manifest.pop("tundra_ground_preview", None)
    manifest["tundra_ground"] = {
        "asset_id": bundle["asset_id"],
        "authored_revision": bundle.get("authored_revision"),
        "maps": imported,
        "parameter": "TundraBedrockStrength",
        "eligibility": "runtime-parameterized tundra geological envelope",
    }
    write_json_atomic(splat_json, manifest, indent=1)
    unreal.log(f"[import_assets] tundra ground surface -> {material}")


def import_holtburg_town_turf(tools, src):
    """Promote the authored Holtburg town turf maps and rebuild only the live terrain master.

    The maps are sampled by the Holtburg ground expression on the town's grass identities
    inside its envelope; without a binding the expression's turf branch stays disabled.
    """
    bundle_path = os.path.join(src, "holtburg-town-turf.material.json")
    try:
        with open(bundle_path, "r", encoding="ascii") as handle:
            bundle = json.load(handle)
    except (OSError, ValueError, TypeError) as exc:
        raise RuntimeError(f"Holtburg town turf requires a readable material bundle ({exc})") from exc
    if (bundle.get("schema") != "mattekar.authored-terrain-material.v1"
            or bundle.get("asset_id") != "holtburg-town-turf"):
        raise RuntimeError("Holtburg town turf material bundle identity is invalid")

    expected_roles = {"base_color", "normal", "surface", "macro_surface"}
    map_records = bundle.get("maps")
    if not isinstance(map_records, list):
        raise RuntimeError("Holtburg town turf material bundle has no maps list")
    by_role = {entry.get("role"): entry for entry in map_records if isinstance(entry, dict)}
    if set(by_role) != expected_roles:
        raise RuntimeError(f"Holtburg town turf maps must be exactly {sorted(expected_roles)}")

    imported = {}
    output_dir = f"{RUNTIME_CONTENT_ROOT}/HoltburgTownTurf"
    # Every slice of a Texture2DArray shares one format and gamma, so all four import as linear
    # RGBA (the expression decodes the sRGB base color itself). The slice order is the
    # expression's contract: 0 base color, 1 normal, 2 surface, 3 macro.
    slice_roles = ("base_color", "normal", "surface", "macro_surface")
    for role in slice_roles:
        record = by_role[role]
        filename = os.path.basename(str(record.get("relative_path") or ""))
        source_path = os.path.join(src, filename)
        if not filename or not os.path.isfile(source_path):
            raise RuntimeError(f"Holtburg town turf {role} map is missing: {source_path}")
        actual_sha = hashlib.sha256(open(source_path, "rb").read()).hexdigest()
        if actual_sha != record.get("sha256"):
            raise RuntimeError(
                f"Holtburg town turf {role} hash mismatch: {actual_sha} != {record.get('sha256')}")
        imported[role] = import_texture(
            tools, source_path, output_dir, srgb=False,
            compression=unreal.TextureCompressionSettings.TC_DEFAULT)
        if not imported[role]:
            raise RuntimeError(f"Holtburg town turf failed to import {role}: {source_path}")
    # One array = one shader resource: the terrain base pass sits at the D3D12 limit of 64.
    imported["array"] = build_texture_array(
        tools, [imported[role] for role in slice_roles], output_dir, "T_HoltburgTownTurfArray")
    if not imported["array"]:
        raise RuntimeError("Holtburg town turf failed to build its texture array")
    imported["tile_scale_m"] = float(bundle.get("tile_scale_m", 6.0))
    imported["macro_scale_m"] = float(bundle.get("macro_scale_m", 48.0))

    splat_json, manifest = read_authored_manifest("terrain_splat.json", required=True)
    # Same neutral-default compile as the other authored ground sets; see the tundra importer.
    array_obj = f"{RUNTIME_CONTENT_ROOT}/T_AcTerrainArrayDefault.T_AcTerrainArrayDefault"
    control_default = f"{RUNTIME_CONTENT_ROOT}/T_AcCoverageDefault.T_AcCoverageDefault"
    mpc_obj = manifest.get("mpc") or f"{RUNTIME_CONTENT_ROOT}/MPC_AcWorld.MPC_AcWorld"
    mf_obj = f"{RUNTIME_CONTENT_ROOT}/MF_AcSurfaceWeather.MF_AcSurfaceWeather"
    if not all(unreal.load_asset(path) for path in
               (array_obj, control_default, mpc_obj, mf_obj)):
        raise RuntimeError("Holtburg town turf terrain dependencies are incomplete")

    material = build_splat_array_material(
        tools, array_obj, control_default, control_default, mpc_obj, mf_obj,
        terrain_puddle_affinity=_terrain_puddle_affinity(),
        tundra_ground=_existing_tundra_ground(),
        volcanic_ground=_existing_volcanic_ground(),
        holtburg_turf=imported)
    if not material:
        raise RuntimeError("Holtburg town turf failed to rebuild the terrain material")
    build_surface_shader_variants(tools, families={"terrain"})
    manifest["material"] = material
    manifest["holtburg_turf"] = {
        "asset_id": bundle["asset_id"],
        "authored_revision": bundle.get("authored_revision"),
        "maps": imported,
        "parameter": "HoltburgGroundStrength",
        "eligibility": "Holtburg town envelope on grass identities 1, 3 and 9, evaluated in the Holtburg ground expression",
    }
    write_json_atomic(splat_json, manifest, indent=1)
    unreal.log(f"[import_assets] Holtburg town turf -> {material}")


def import_volcanic_ground_surface(tools, src):
    """Promote the volcanic material family and rebuild only the shared terrain master."""
    specs = (("obsidian", "volcanic-obsidian"),
             ("cooling_lava", "volcanic-cooling-lava"),
             ("ash", "volcanic-ash"),
             ("caldera_snow", "volcanic-caldera-snow"))
    expected_roles = {"base_color", "normal", "surface", "macro_surface"}
    settings = {
        "base_color": (True, unreal.TextureCompressionSettings.TC_DEFAULT),
        "normal": (False, unreal.TextureCompressionSettings.TC_NORMALMAP),
        "surface": (False, unreal.TextureCompressionSettings.TC_MASKS),
        "macro_surface": (False, unreal.TextureCompressionSettings.TC_MASKS),
    }
    materials = {}
    output_dir = f"{RUNTIME_CONTENT_ROOT}/VolcanicGroundSurface"
    for key, asset_id in specs:
        bundle_path = os.path.join(src, f"{asset_id}.material.json")
        try:
            with open(bundle_path, "r", encoding="ascii") as handle:
                bundle = json.load(handle)
        except (OSError, ValueError, TypeError) as exc:
            raise RuntimeError(
                f"volcanic ground requires readable {asset_id} material metadata ({exc})") from exc
        if (bundle.get("schema") != "mattekar.authored-terrain-material.v1"
                or bundle.get("asset_id") != asset_id):
            raise RuntimeError(f"volcanic ground {asset_id} identity is invalid")
        map_records = bundle.get("maps")
        if not isinstance(map_records, list):
            raise RuntimeError(f"volcanic ground {asset_id} has no maps list")
        by_role = {entry.get("role"): entry for entry in map_records if isinstance(entry, dict)}
        if set(by_role) != expected_roles:
            raise RuntimeError(
                f"volcanic ground {asset_id} maps must be exactly {sorted(expected_roles)}")
        imported = {}
        for role in sorted(expected_roles):
            record = by_role[role]
            filename = os.path.basename(str(record.get("relative_path") or ""))
            source_path = os.path.join(src, filename)
            if not filename or not os.path.isfile(source_path):
                raise RuntimeError(f"volcanic ground {asset_id} {role} map is missing: {source_path}")
            actual_sha = hashlib.sha256(open(source_path, "rb").read()).hexdigest()
            if actual_sha != record.get("sha256"):
                raise RuntimeError(
                    f"volcanic ground {asset_id} {role} hash mismatch: "
                    f"{actual_sha} != {record.get('sha256')}")
            srgb, compression = settings[role]
            imported[role] = import_texture(
                tools, source_path, output_dir, srgb=srgb, compression=compression)
            if not imported[role]:
                raise RuntimeError(
                    f"volcanic ground failed to import {asset_id} {role}: {source_path}")
        imported["tile_scale_m"] = float(bundle.get("tile_scale_m", 18.0))
        imported["macro_scale_m"] = float(bundle.get("macro_scale_m", 108.0))
        materials[key] = {
            "asset_id": asset_id,
            "authored_revision": bundle.get("authored_revision"),
            "maps": imported,
        }

    splat_json, manifest = read_authored_manifest("terrain_splat.json", required=True)
    array_obj = f"{RUNTIME_CONTENT_ROOT}/T_AcTerrainArrayDefault.T_AcTerrainArrayDefault"
    control_default = f"{RUNTIME_CONTENT_ROOT}/T_AcCoverageDefault.T_AcCoverageDefault"
    mpc_obj = manifest.get("mpc") or f"{RUNTIME_CONTENT_ROOT}/MPC_AcWorld.MPC_AcWorld"
    mf_obj = f"{RUNTIME_CONTENT_ROOT}/MF_AcSurfaceWeather.MF_AcSurfaceWeather"
    if not all(unreal.load_asset(path) for path in
               (array_obj, control_default, mpc_obj, mf_obj)):
        raise RuntimeError("volcanic ground terrain dependencies are incomplete")

    volcanic_ground = {key: record["maps"] for key, record in materials.items()}
    material = build_splat_array_material(
        tools, array_obj, control_default, control_default, mpc_obj, mf_obj,
        terrain_puddle_affinity=_terrain_puddle_affinity(),
        tundra_ground=_existing_tundra_ground(), volcanic_ground=volcanic_ground,
        holtburg_turf=_existing_holtburg_turf())
    if not material:
        raise RuntimeError("volcanic ground failed to rebuild the terrain material")
    build_surface_shader_variants(tools, families={"terrain"})
    pillar_material = build_volcanic_pillar_material(tools, volcanic_ground["obsidian"])
    build_volcanic_relief_material(tools, volcanic_ground["obsidian"])
    manifest["material"] = material
    manifest["volcanic_ground"] = {
        "materials": materials,
        "parameter": "VolcanicGroundStrength",
        "eligibility": (
            "runtime-parameterized volcanic terrain envelope for obsidian type 6, "
            "cooling-lava type 25, dry ash type 26, and caldera snow on source Ice type 2; "
            "soot-darkened source type 14 is retained as the snow/heat transition"
        ),
        "pillar_material": {
            "asset": pillar_material,
            "setups": ["0x02000D66", "0x02000D67", "0x02000D68"],
            "landblocks": list(STUDY_LANDBLOCKS),
        },
        "dead_tree_material": {
            "mode": "retained-weather-wrapper-tint",
            "setups": ["0x020004C7", "0x0200071F", "0x02000847"],
            "landblocks": list(STUDY_LANDBLOCKS),
        },
    }
    write_json_atomic(splat_json, manifest, indent=1)
    unreal.log(f"[import_assets] volcanic ground surface -> {material}")
