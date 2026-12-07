"""Read-only bounded mesh/material audit, run inside the Unreal editor.

Console: py <checkout>/ue/Tools/art_asset_audit.py --folder /Game/Mattekar/... --output <report.json>
Import audit(paths=[...], assets=[loaded_or_transient_asset]) for unsaved auditions.
Compilation may finish in memory; this tool never saves, stages or promotes assets.
"""
import argparse
import json
from pathlib import Path
import sys

import unreal

REPO = Path(unreal.Paths.project_dir()).resolve().parent
sys.path.insert(0, str(REPO))


def vector(value):
    return [value.x, value.y, value.z]


def path_of(asset):
    return asset.get_path_name() if asset else None


def shader_state(problems):
    if not problems:
        return "complete"
    if all("no material resource" in item or "still pending" in item for item in problems):
        return "unavailable"
    return "failed"


def effective_property(material, name):
    seen = set()
    while isinstance(material, unreal.MaterialInstance):
        if material in seen:
            raise ValueError("Cyclic material parent chain")
        seen.add(material)
        overrides = material.get_editor_property("base_property_overrides")
        if overrides.get_editor_property("override_" + name):
            return overrides.get_editor_property(name)
        material = material.get_editor_property("parent")
    if not material:
        raise ValueError("Missing material parent")
    return material.get_editor_property(name)


def material_info(material):
    editing = unreal.MaterialEditingLibrary
    base = material if isinstance(material, unreal.Material) else material.get_base_material()
    result = {"path": path_of(material), "base_material": path_of(base), "warnings": []}
    if not base:
        result.update(shader_state="unavailable", statistics=None)
        result["warnings"].append("Missing base material")
        return result
    # Material instances can override base properties; retain effective overrides.
    for name in ("blend_mode", "two_sided"):
        value = effective_property(material, name)
        result[name] = value.name if name == "blend_mode" else bool(value)
    uses_attributes = base.get_editor_property("use_material_attributes")
    result["wpo_input_connected"] = None if uses_attributes else bool(editing.get_material_property_input_node(base, unreal.MaterialProperty.MP_WORLD_POSITION_OFFSET))
    if uses_attributes:
        result["warnings"].append("WPO connection unavailable for a material-attributes graph")
    result["wpo_note"] = "Base graph connection; static switches/material attributes can affect effective WPO."
    problems = list(unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(material))
    result["shader_state"] = shader_state(problems)
    result["warnings"].extend(problems)
    result["statistics"] = None
    if result["shader_state"] == "complete":
        stats = editing.get_statistics(material)
        result["statistics"] = {}
        for name in ("num_pixel_shader_instructions", "num_vertex_shader_instructions", "num_samplers"):
            value = int(stats.get_editor_property(name))
            # Zero instructions are the engine's default when representative
            # counts are unavailable. Zero samplers, however, is meaningful.
            result["statistics"][name] = value if value >= 0 and (name == "num_samplers" or value > 0) else None
        if any(value is None for value in result["statistics"].values()):
            result["warnings"].append("Some representative compiler metrics are unavailable")
    result["textures"] = [path_of(texture) for texture in editing.get_material_used_textures(material)]
    return result


def mesh_info(mesh):
    editor = unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
    thresholds = list(editor.get_lod_screen_sizes(mesh))
    materials = [mesh.get_material(i) for i in range(len(mesh.get_editor_property("static_materials")))]
    result = {"path": path_of(mesh), "materials": [path_of(material) for material in materials],
              "positive_bounds_extension_cm": vector(mesh.get_editor_property("positive_bounds_extension")),
              "negative_bounds_extension_cm": vector(mesh.get_editor_property("negative_bounds_extension")),
              "lods": [], "warnings": []}
    for level in range(mesh.get_num_lods()):
        sections = mesh.get_num_sections(level)
        slots = [editor.get_lod_material_slot(mesh, level, index) for index in range(sections)]
        result["lods"].append({"level": level, "triangles": mesh.get_num_triangles(level),
                               "sections": sections, "material_slots": slots,
                               "screen_size": thresholds[level] if level < len(thresholds) else None})
        if any(slot < 0 or slot >= len(materials) or materials[slot] is None for slot in slots):
            result["warnings"].append(f"LOD {level} has a missing material binding")
    if any(material is None for material in materials):
        result["warnings"].append("Unbound material slot")
    return result, [material for material in materials if material]


def dependencies(paths, limit=512):
    registry = unreal.AssetRegistryHelpers.get_asset_registry()
    options = unreal.AssetRegistryDependencyOptions(
        include_soft_package_references=True, include_hard_package_references=True,
        include_searchable_names=False, include_soft_management_references=False,
        include_hard_management_references=False)
    pending = sorted({path.split(".")[0] for path in paths if path})
    seen, files, warnings = set(), set(), []
    while pending:
        package = pending.pop(0)
        if package in seen or package.startswith("/Script/"):
            continue
        if len(seen) >= limit:
            warnings.append(f"Dependency limit {limit} reached; report is incomplete")
            break
        seen.add(package)
        if package.startswith("/Engine/Transient") or package.startswith("/Temp/"):
            warnings.append("Transient binding where a saved asset is expected: " + package)
            continue
        if not unreal.EditorAssetLibrary.does_asset_exist(package):
            warnings.append("Missing or unsaved dependency: " + package)
        if package.startswith("/Game/"):
            filename = REPO / "ue/Content" / (package[len("/Game/"):] + ".uasset")
            files.add(filename.relative_to(REPO).as_posix())
            if not filename.is_file():
                warnings.append("Required package is not saved: " + package)
            pending.extend(str(item) for item in (registry.get_dependencies(package, options) or []))
    return sorted(files), warnings


def audit(paths=(), folder=None, assets=(), limit=128):
    if not 1 <= limit <= 128:
        raise ValueError("Asset limit must be between 1 and 128")
    roots = list(paths)
    if folder:
        folder = folder.rstrip("/")
        if not folder.startswith("/Game/Mattekar/"):
            raise ValueError("Choose a bounded folder beneath /Game/Mattekar/")
        roots.extend(unreal.EditorAssetLibrary.list_assets(folder, recursive=True, include_folder=False))
    if len(set(roots)) + len(assets) > limit:
        raise ValueError(f"Scope exceeds {limit} assets; choose a smaller folder or explicit paths")
    report = {"meshes": [], "materials": [], "warnings": [], "required_packages": [],
              "statistics_note": "Representative compiled instructions/samplers for the current platform, not GPU frame timings."}
    loaded = list(assets)
    for path in sorted(set(roots)):
        asset = unreal.load_asset(path)
        if not asset:
            report["warnings"].append("Missing requested asset: " + path)
        else:
            loaded.append(asset)
    if not loaded:
        report["warnings"].append("No assets resolved")
    materials, inspected = {}, set()
    dependency_paths = list(roots)
    for asset in loaded:
        path = path_of(asset)
        if path in inspected:
            continue
        inspected.add(path)
        dependency_paths.append(path)
        if isinstance(asset, unreal.StaticMesh):
            info, bindings = mesh_info(asset)
            report["meshes"].append(info)
            materials.update((path_of(material), material) for material in bindings)
        elif isinstance(asset, unreal.MaterialInterface):
            materials[path] = asset
        elif not folder:
            report["warnings"].append("Requested asset is not a mesh or material: " + path)
    for path, material in sorted(materials.items()):
        info = material_info(material)
        report["materials"].append(info)
        dependency_paths.extend([path, info.get("base_material"), *info.get("textures", [])])
    files, problems = dependencies(dependency_paths)
    report["required_packages"] = files
    report["warnings"].extend(problems)
    return report


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("paths", nargs="*")
    parser.add_argument("--folder")
    parser.add_argument("--output", type=Path)
    args = parser.parse_args()
    report = audit(args.paths, args.folder)
    if args.output:
        from ue.Tools.manifest_io import write_json_atomic
        write_json_atomic(args.output, report)
    print("ART_ASSET_AUDIT " + json.dumps(report, ensure_ascii=True))


if __name__ == "__main__":
    main()
