"""Rebind shared material defaults without regenerating weather/lighting graphs.

Run with the editor closed through the PythonScript commandlet. No DAT import is needed.
"""
import os
import sys

import unreal

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from runtime_material_defaults import DEFAULTS, ROOT, pin_runtime_texture_defaults
import surface_shader_variants


def main():
    materials = {}
    for name in DEFAULTS:
        path = f"{ROOT}/{name}.{name}"
        material = unreal.load_asset(path)
        if not isinstance(material, unreal.Material):
            raise RuntimeError(f"missing runtime master: {path}")
        changed = pin_runtime_texture_defaults(material)
        unreal.MaterialEditingLibrary.recompile_material(material)
        if not unreal.EditorAssetLibrary.save_loaded_asset(material, only_if_is_dirty=False):
            raise RuntimeError(f"cannot save repaired runtime master: {path}")
        materials[path] = material
        unreal.log(f"[runtime-defaults] {name}: defaults pinned (changed={changed})")

    count = 0
    for row in surface_shader_variants.build_manifest(f"{ROOT}/SurfaceShaderVariants")["variants"]:
        if row["source"] not in materials:
            continue
        instance = unreal.load_asset(row["path"])
        if (not isinstance(instance, unreal.MaterialInstanceConstant) or
                instance.get_editor_property("parent") != materials[row["source"]]):
            raise RuntimeError(f"missing or mismatched surface variant: {row['path']}")
        unreal.MaterialEditingLibrary.update_material_instance(instance)
        if not unreal.EditorAssetLibrary.save_loaded_asset(instance, only_if_is_dirty=False):
            raise RuntimeError(f"cannot save refreshed surface variant: {row['path']}")
        count += 1
    unreal.log(f"[runtime-defaults] PASS: {len(materials)} masters, {count} existing variants refreshed")


if __name__ == "__main__":
    main()
