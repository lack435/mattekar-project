# fix_material_sheen.py -- zero the specular "sheen" on already-imported AC materials.
#
# AC's renderer was Gouraud diffuse: world geometry has no specular response. The
# Interchange glTF import leaves SpecularFactor at the glTF default (1.0 -> UE
# Specular 0.5), which reads as a white sheen the original client never had. datpipe
# now emits KHR_materials_specular specularFactor=0 on every material (Exporter.cs),
# so FUTURE imports are correct; this script retrofits the thousands of already-
# imported MaterialInstanceConstants without a full re-import.
#
# Idempotent: an instance whose effective SpecularFactor is already 0 is skipped, so
# re-runs (and the post-import hook in import_assets.py) are cheap.
#
# Run standalone:
#   UnrealEditor-Cmd.exe <proj> -run=pythonscript -script=ue/Tools/fix_material_sheen.py
# or from another import script: fix_material_sheen.fix_all()

import unreal

ROOTS = ["/Game/AcAssets"]
GC_EVERY = 500  # periodic GC: thousands of loaded MICs otherwise balloon the editor


def fix_all(roots=None):
    ar = unreal.AssetRegistryHelpers.get_asset_registry()
    mel = unreal.MaterialEditingLibrary
    fixed = skipped = 0
    dirty = []
    for root in roots or ROOTS:
        assets = ar.get_assets_by_path(root, recursive=True)
        for a in assets:
            if str(a.asset_class_path.asset_name) != "MaterialInstanceConstant":
                continue
            path = f"{a.package_name}.{a.asset_name}"
            mic = unreal.load_object(None, path)
            if not mic:
                continue
            # Only touch instances that actually expose the Interchange glTF param;
            # hand-built masters (M_AcTerrainSplat, M_AcOverride, M_AcPaletteLUT) fix
            # specular in their own graphs and have no such param.
            if "SpecularFactor" not in [str(n) for n in mel.get_scalar_parameter_names(mic)]:
                skipped += 1
                continue
            if mel.get_material_instance_scalar_parameter_value(mic, "SpecularFactor") == 0.0:
                skipped += 1
                continue
            mel.set_material_instance_scalar_parameter_value(mic, "SpecularFactor", 0.0)
            dirty.append(path)
            fixed += 1
            if len(dirty) >= GC_EVERY:
                _save(dirty)
                dirty = []
                unreal.SystemLibrary.collect_garbage()
    if dirty:
        _save(dirty)
    unreal.log(f"[fix_material_sheen] SpecularFactor=0 on {fixed} material instance(s); "
               f"{skipped} already correct or not applicable")
    return fixed


def _save(paths):
    for p in paths:
        unreal.EditorAssetLibrary.save_asset(p, only_if_is_dirty=True)


if __name__ == "__main__":
    fix_all()
