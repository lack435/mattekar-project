"""Author the four surface shader tier MICs of every authored weather master (issue #2701).

Authored masters embed the SurfaceTierEnabled/SurfaceTierHigh static switches of compose_wet_only (or
ComposeVegetationWeather), which default on, and static switches only change through a
MaterialInstanceConstant. Every Material under the content roots that carries both switches and is not
a curated family is discovered from the asset registry (issue #2770) and gets
<folder>/SurfaceTiers/MI_<stem>_Surface<Tier>; the published authored_surface_tiers.json tells the
runtime to select them by the player's tier.

Run it inside a running editor (the shader-map guard needs rendering resources, which a
pythonscript commandlet never creates, with or without -nullrhi):
  py "<repo>/ue/Tools/authored_surface_tiers.py" [<master path> ...]   (editor console, or ExecConsole)
Master paths as arguments, or AC_SURFACE_TIER_MASTERS=<comma-separated master paths>, limit the
refresh to those masters (the manifest is still written whole, but a master outside the scope is
listed only when its four tier packages are already saved). Importers do not call it: the editor's
save hook (AcSurfaceTierSaveHook.cpp, issue #4591) calls refresh_saved for every tier-gated master
saved in a running editor, which also refreshes a rebuilt master's instances (within one editor
session they otherwise keep the old graph's compiled static permutation). Run it by hand after a
commandlet saved masters (the hook logs a PENDING line with the command) or to rebuild everything.
Only a MIC whose saved state changes (new, reparented or switched) is saved, so a rerun leaves the
tree clean.
"""
import os
import sys

import unreal

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import surface_shader_variants as contract
from manifest_io import write_json_atomic

TIER_SWITCHES = ("SurfaceTierEnabled", "SurfaceTierHigh")
CONTENT_ROOTS = ("/Game/Mattekar/Rendition", "/Game/Mattekar/RuntimeContent")


def has_tier_gates(material):
    names = unreal.MaterialEditingLibrary.get_static_switch_parameter_names(material)
    return set(TIER_SWITCHES) <= {str(name) for name in names}


def discover_masters():
    """Package paths of every tier-gated Material under the content roots, curated families excluded."""
    registry = unreal.AssetRegistryHelpers.get_asset_registry()
    curated = {source for _, source in contract.FAMILIES}
    masters = []
    for root in CONTENT_ROOTS:
        for data in registry.get_assets_by_path(root, recursive=True):
            if str(data.asset_class_path.asset_name) != "Material":
                continue
            package = str(data.package_name)
            if contract.object_path(package) in curated:
                continue
            material = unreal.load_asset(package)
            if isinstance(material, unreal.Material) and has_tier_gates(material):
                masters.append(package)
    return tuple(sorted(masters))


def write_tier_instance(parent, variant_path, tier_index):
    """Create or refresh one tier MIC of parent at variant_path; save it only when its saved state changes.

    An editor save re-renders the embedded thumbnail, so re-saving an unchanged MIC rewrites its binary
    for nothing (issue #2776). A rebuilt master needs no save either: an uncooked MIC carries no shader
    maps, and a stale switch expression GUID is re-matched by name on load. It does need the in-memory
    refresh below."""
    mel = unreal.MaterialEditingLibrary
    library = unreal.AcSurfaceMaterialGeneratorLibrary
    switches = {"SurfaceTierEnabled": tier_index > 0, "SurfaceTierHigh": tier_index >= 2}
    instance = unreal.load_asset(variant_path)
    if instance is not None and not isinstance(instance, unreal.MaterialInstanceConstant):
        unreal.EditorAssetLibrary.delete_asset(variant_path)
        instance = None
    if (instance is not None and instance.get_editor_property("parent") == parent
            and all(library.is_static_switch_overridden_to(instance, name, value)
                    for name, value in switches.items())):
        # Regenerating the parent graph does not invalidate an existing MIC's cached static
        # permutation in a running editor; refresh it without dirtying the clean package.
        library.refresh_material_instance_in_memory(instance)
        return instance
    if instance is None:
        folder, name = variant_path.split(".", 1)[0].rsplit("/", 1)
        instance = unreal.AssetToolsHelpers.get_asset_tools().create_asset(
            name, folder, unreal.MaterialInstanceConstant,
            unreal.MaterialInstanceConstantFactoryNew())
    if instance is None:
        raise RuntimeError(f"failed to create surface shader tier instance {variant_path}")
    instance.set_editor_property("parent", parent)
    # UE 5.8's editor implementation applies the value but returns false unconditionally
    # (MaterialEditingLibrary.cpp leaves bResult untouched), so callers validate the parent's
    # switch names instead of trusting the return value.
    for name, value in switches.items():
        mel.set_material_instance_static_switch_parameter_value(instance, name, value)
    mel.update_material_instance(instance)
    if not unreal.EditorAssetLibrary.save_loaded_asset(instance, only_if_is_dirty=False):
        raise RuntimeError(f"cannot save surface shader tier instance {variant_path}")
    unreal.log(f"[surface-tiers] saved {variant_path}")
    return instance


def verify_shader_maps(materials):
    problems = []
    for material in materials:
        problems.extend(str(item) for item in
                        unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(material))
    if problems:
        raise RuntimeError("shader map guard failed:\n  " + "\n  ".join(problems))


def refresh(master):
    """Author the four tier MICs of one authored master."""
    parent = unreal.load_asset(contract.object_path(master))
    if not isinstance(parent, unreal.Material):
        raise RuntimeError(f"authored surface master missing or not a Material: {master}")
    if not has_tier_gates(parent):
        raise RuntimeError(f"authored surface master {master} lacks tier gates {TIER_SWITCHES}")
    instances = [write_tier_instance(parent, contract.authored_variant_path(master, tier), index)
                 for index, tier in enumerate(contract.TIERS)]
    verify_shader_maps([parent, *instances])
    unreal.log(f"[surface-tiers] {master}: {len(instances)} tier instances")


def manifest_file():
    return os.path.join(unreal.Paths.project_content_dir(), "Mattekar", "Rendition", "Authored",
                        "authored_surface_tiers.json")


def has_saved_tiers(master):
    return all(unreal.EditorAssetLibrary.does_asset_exist(contract.authored_variant_path(master, tier))
               for tier in contract.TIERS)


def build(masters=None, discovered=None):
    discovered = discover_masters() if discovered is None else discovered
    selected = discovered if masters is None else tuple(masters)
    unknown = sorted(set(selected) - set(discovered))
    if unknown:
        raise RuntimeError(f"not a tier-gated master under {CONTENT_ROOTS}: {unknown}")
    for master in selected:
        refresh(master)
    # A scoped run must not publish a discovered master it did not author whose tier set was never
    # saved (issue #3195): the manifest would name missing packages. Leave it out and say so.
    listed = [master for master in discovered if master in selected or has_saved_tiers(master)]
    for master in sorted(set(discovered) - set(listed)):
        unreal.log_warning(f"[surface-tiers] {master} has no saved tier set; left out of the manifest. "
                           f"Refresh it (AC_SURFACE_TIER_MASTERS={master}) to publish it.")
    manifest = contract.build_authored_manifest(listed)
    if not contract.validate_authored_manifest(manifest):
        raise RuntimeError("internal authored surface tier manifest is invalid")
    write_json_atomic(os.path.abspath(manifest_file()), manifest, indent=2, encoding="ascii",
                      newline="\n", trailing_newline=True)
    unreal.log(f"[surface-tiers] PASS: {len(selected)} masters refreshed, manifest lists "
               f"{len(manifest['materials'])}")


def refresh_saved(masters):
    """Refresh the tier sets of masters the editor just saved (the save hook's entry point, #4591).

    The hook sees every lit world master under the content roots; a curated family source is
    authored by its own importer and a master without tier gates has no set, so both are skipped."""
    discovered = discover_masters()
    selected = [master for master in dict.fromkeys(masters) if master in discovered]
    if selected:
        build(selected, discovered)


if __name__ == "__main__":
    raw = os.environ.get("AC_SURFACE_TIER_MASTERS", "").strip()
    named = sys.argv[1:] + [value.strip() for value in raw.split(",") if value.strip()]
    build(named or None)
