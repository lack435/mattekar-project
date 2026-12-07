"""Rebuild only biome motion; optionally verify an existing foliage caller survives.

Run this after editing biome_motion_material.py and commit the re-saved
MF_AcBiomeMotion; tree imports report a stale function but never rebuild it.

Use the PythonScript commandlet with the editor closed. Run AcBiomeP2AssetGen
-MaterialOnly after the first migration to wire the new rooted-plant parameters.
Then repeat this script with -VerifyBiomeMotionLinks to test stable function pins.
-WireWorldArtPins sets every world-art tree and foliage material's rig pins
(world_art_pins: SpringHz, MotionStrength, RawPush) as import_temperate_wind_tree.py
would, without re-importing the trees.
"""
import os
import sys

import unreal

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from biome_motion_material import MF_NAME, MF_PATH, build_biome_motion_mf, world_art_pins

WORLD_ART = '/Game/Mattekar/Rendition/WorldArt/'


def verify_caller(material):
    mel = unreal.MaterialEditingLibrary
    motion = mel.get_material_property_input_node(material, unreal.MaterialProperty.MP_WORLD_POSITION_OFFSET)
    if not isinstance(motion, unreal.MaterialExpressionMaterialFunctionCall):
        raise RuntimeError("foliage WPO is disconnected from biome motion")
    names = list(mel.get_material_expression_input_names(motion))
    inputs = list(mel.get_inputs_for_material_expression(material, motion))
    expected = {"MotionStrength", "Archetype", "CalmBreeze", "Rooted", "RootHeightCm", "MaximumOffsetCm"}
    if not expected <= set(names) or len(names) != len(inputs):
        raise RuntimeError(f"unexpected biome motion interface: {names}")
    if any(inputs[names.index(name)] is None for name in expected):
        raise RuntimeError("foliage biome motion has disconnected inputs")
    return motion, dict(zip(names, inputs))


def links_preserved(before, after):
    """Every pin the caller had keeps its source; a pin the function gained may stay unwired."""
    return before[0] == after[0] and all(after[1].get(name) == source for name, source in before[1].items())


def set_constant_pin(material, call, names, inputs, pin, value):
    """Set the constant feeding a function-call pin, adding one if the pin is unwired."""
    mel = unreal.MaterialEditingLibrary
    if pin not in names:
        raise RuntimeError(f"{material.get_name()}: biome motion call has no {pin} pin")
    source = inputs[names.index(pin)]
    if source is None:
        source = mel.create_material_expression(
            material, unreal.MaterialExpressionConstant,
            call.get_editor_property("material_expression_editor_x") - 250,
            call.get_editor_property("material_expression_editor_y") + 60 * len(names))
        if not mel.connect_material_expressions(source, "", call, pin):
            raise RuntimeError(f"{material.get_name()}: cannot wire {pin}")
    elif not isinstance(source, unreal.MaterialExpressionConstant):
        raise RuntimeError(f"{material.get_name()}: {pin} is fed by {source.get_class().get_name()}")
    source.set_editor_property("r", value)


def wire_world_art_pins():
    mel = unreal.MaterialEditingLibrary
    function_path = f"{MF_PATH}/{MF_NAME}"
    registry = unreal.AssetRegistryHelpers.get_asset_registry()
    options = unreal.AssetRegistryDependencyOptions(
        include_soft_package_references=False, include_hard_package_references=True,
        include_searchable_names=False, include_soft_management_references=False,
        include_hard_management_references=False)
    packages = sorted(str(p) for p in registry.get_referencers(function_path, options) or [])
    wired = 0
    for package in packages:
        if not package.startswith(WORLD_ART):
            continue
        material = unreal.load_asset(package)
        if not isinstance(material, unreal.Material):
            # Every world-art caller is a tree or foliage material; skipping one would leave it
            # on the previous pins while the run reports success.
            raise RuntimeError(f"{package} references MF_AcBiomeMotion but is not a loadable material")
        call = next((node for node in mel.get_material_expressions(material)
                     if isinstance(node, unreal.MaterialExpressionMaterialFunctionCall) and
                     node.get_editor_property("material_function") and
                     node.get_editor_property("material_function").get_path_name().startswith(function_path)),
                    None)
        if call is None:
            raise RuntimeError(f"{package}: no MF_AcBiomeMotion call")
        names = list(mel.get_material_expression_input_names(call))
        inputs = list(mel.get_inputs_for_material_expression(material, call))
        pins = world_art_pins(material.get_name())
        for pin, value in pins.items():
            set_constant_pin(material, call, names, inputs, pin, value)
        mel.recompile_material(material)
        if not unreal.EditorAssetLibrary.save_loaded_asset(material, only_if_is_dirty=False):
            raise RuntimeError(f"cannot save {package}")
        unreal.log(f"[biome-motion] pins {material.get_name()} {pins}")
        wired += 1
    return wired


def main():
    command_line = unreal.SystemLibrary.get_command_line().lower()
    verify = "-verifybiomemotionlinks" in command_line
    material = unreal.load_asset('/Game/Mattekar/Rendition/Biome/P2/M_BiomeFoliage') if verify else None
    before = verify_caller(material) if verify else None
    # Always rebuild: this is the explicit regeneration path, and link verification
    # is only meaningful when the graph was actually recreated.
    result = build_biome_motion_mf(unreal.AssetToolsHelpers.get_asset_tools(),
                                  '/Game/Mattekar/RuntimeContent/MPC_AcWeather.MPC_AcWeather',
                                  force=True)
    if not result:
        raise RuntimeError("biome motion regeneration failed")
    if verify:
        if not links_preserved(before, verify_caller(material)):
            raise RuntimeError("regenerating biome motion changed existing foliage links")
        unreal.MaterialEditingLibrary.recompile_material(material)
        if not unreal.EditorAssetLibrary.save_loaded_asset(material, only_if_is_dirty=False):
            raise RuntimeError("cannot save verified foliage material")
    wired = wire_world_art_pins() if "-wireworldartpins" in command_line else 0
    unreal.log(f"[biome-motion] PASS regenerated; preserved caller links={verify}; world-art wired={wired}")


if __name__ == '__main__':
    main()
