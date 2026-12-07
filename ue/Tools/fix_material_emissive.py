"""Apply exported glTF emissive strength to existing AC material instances.

Fresh Interchange imports consume KHR_materials_emissive_strength directly. The
shared-material harvest deliberately preserves existing packages, though, so assets
created before datpipe emitted the extension keep the glTF default strength of 1.
This migration reads the harvested material definitions and updates those instances
in place. Updating the scalar preserves every mesh reference; deleting/recreating a
shared MIC would not.
"""

import glob
import json
import math
import os

import unreal


ROOTS = ["/Game/AcAssets"]
GC_EVERY = 500
DEFAULT_EMISSIVE_STRENGTH = 1.0


def load_strengths(src):
    """Return material name -> glTF emissive strength from shared harvest files."""
    strengths = {}
    for path in sorted(glob.glob(os.path.join(src, "shared_materials_*.gltf"))):
        with open(path, encoding="utf-8") as stream:
            document = json.load(stream)
        for material in document.get("materials", []):
            name = material.get("name")
            if not name:
                continue
            extension = material.get("extensions", {}).get(
                "KHR_materials_emissive_strength", {}
            )
            strength = float(
                extension.get("emissiveStrength", DEFAULT_EMISSIVE_STRENGTH)
            )
            if not math.isfinite(strength) or strength < 0.0:
                raise ValueError(f"{path}: {name} has invalid emissive strength {strength}")
            previous = strengths.get(name)
            if previous is not None and not math.isclose(previous, strength):
                raise ValueError(
                    f"conflicting emissive strengths for {name}: {previous} vs {strength}"
                )
            strengths[name] = strength
    return strengths


def fix_all(src, roots=None):
    strengths = load_strengths(src)
    if not strengths:
        unreal.log_warning(
            f"[fix_material_emissive] no shared material definitions under {src}"
        )
        return 0

    registry = unreal.AssetRegistryHelpers.get_asset_registry()
    mel = unreal.MaterialEditingLibrary
    fixed = skipped = 0
    dirty = []
    for root in roots or ROOTS:
        for asset in registry.get_assets_by_path(root, recursive=True):
            if str(asset.asset_class_path.asset_name) != "MaterialInstanceConstant":
                continue
            desired = strengths.get(str(asset.asset_name))
            if desired is None:
                continue
            path = f"{asset.package_name}.{asset.asset_name}"
            mic = unreal.load_object(None, path)
            if not mic:
                continue
            if "EmissiveStrength" not in [
                str(name) for name in mel.get_scalar_parameter_names(mic)
            ]:
                skipped += 1
                continue
            current = mel.get_material_instance_scalar_parameter_value(
                mic, "EmissiveStrength"
            )
            if math.isclose(current, desired, rel_tol=0.0, abs_tol=1e-6):
                skipped += 1
                continue
            mel.set_material_instance_scalar_parameter_value(
                mic, "EmissiveStrength", desired
            )
            dirty.append(path)
            fixed += 1
            if len(dirty) >= GC_EVERY:
                _save(dirty)
                dirty = []
                unreal.SystemLibrary.collect_garbage()
    if dirty:
        _save(dirty)
    unreal.log(
        f"[fix_material_emissive] applied exported strength to {fixed} material "
        f"instance(s); {skipped} already correct or not applicable"
    )
    return fixed


def _save(paths):
    for path in paths:
        unreal.EditorAssetLibrary.save_asset(path, only_if_is_dirty=True)


if __name__ == "__main__":
    source = os.environ.get("AC_IMPORT_SRC")
    if not source:
        source = os.path.abspath(
            os.path.join(os.path.dirname(__file__), "..", "..", "datpipe", "out")
        )
    fix_all(source)
