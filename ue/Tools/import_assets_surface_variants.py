"""Build and verify authored surface shader variants for the asset importer."""

import unreal

import authored_surface_tiers
import surface_shader_variants as surface_variant_contract
from import_assets_manifests import manifest_path
from import_assets_materials import RUNTIME_CONTENT_ROOT
from manifest_io import write_json_atomic


def verify_shader_maps(materials):
    """Refuse to publish a master or curated instance whose shader map is incomplete.

    The terrain base pass sits at D3D12's 64-shader-resource limit; one texture too many
    fails a single lighting-policy permutation with an empty error list, the affected blocks
    render the grey default material, and nothing else in the import complains. The editor
    library waits for compilation and checks every quality level's shader map (issue: the
    Holtburg turf hazard recorded in docs/holtburg-performance-baseline.md)."""
    problems = []
    for material in materials:
        if material is None:
            continue
        problems.extend(str(item) for item in
                        unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(material))
    if problems:
        raise RuntimeError("shader map guard failed:\n  " + "\n  ".join(problems))


def build_surface_shader_variants(tools, families=None):
    """Author the curated family/tier MIC product, or refresh selected families."""
    root = f"{RUNTIME_CONTENT_ROOT}/SurfaceShaderVariants"
    manifest = surface_variant_contract.build_manifest(root)
    if not surface_variant_contract.validate_manifest(manifest):
        raise RuntimeError("internal surface shader variant manifest is invalid")
    selected = None if families is None else {str(value) for value in families}
    mel = unreal.MaterialEditingLibrary
    built = 0
    for row in manifest["variants"]:
        if selected is not None and row["family"] not in selected:
            continue
        parent = unreal.load_asset(row["source"])
        if parent is None:
            raise RuntimeError(
                f"surface shader family {row['family']} missing parent {row['source']}")
        switch_names = {str(value) for value in mel.get_static_switch_parameter_names(parent)}
        required_switches = {"SurfaceTierEnabled", "SurfaceTierHigh"}
        if not required_switches.issubset(switch_names):
            raise RuntimeError(
                f"surface shader family {row['family']} lacks tier gates: "
                f"{sorted(required_switches - switch_names)}")
        instance = authored_surface_tiers.write_tier_instance(
            parent, row["path"], int(row["tier_index"]))
        built += 1
        verify_shader_maps([parent, instance])
    if selected is None or 'terrain' in selected:
        from terrain_sampling_optimization import build_non_volcanic_variants
        build_non_volcanic_variants(tools,
            unreal.load_asset(RUNTIME_CONTENT_ROOT + '/M_AcTerrainSplat'), root, verify_shader_maps)
    out = manifest_path("surface_shader_variants.json")
    if selected is None:
        write_json_atomic(out, manifest, indent=1)
    unreal.log(f"[import_assets] authored {built} curated surface shader variants -> {out}")
    return manifest
