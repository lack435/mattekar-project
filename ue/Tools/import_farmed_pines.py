"""Import the Woodsman's small snowy pines and their whole-branch LODs outside PIE."""
import hashlib
import json
from pathlib import Path
import sys

import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
from conifer_snow_material import snow_weight_code
from temperate_conifer_authored_lods import install
from tree_mesh_import import import_mesh

root = "/Game/Mattekar/Rendition/WorldArt/FarmedPines"
source = Path(unreal.Paths.project_dir()) / "SourceArt/Mattekar/Rendition/WorldArt/FarmedPines"
library = unreal.EditorAssetLibrary
if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world():
    raise RuntimeError("Stop PIE before importing farmed pines")


def settled_snow():
    path = root + "/M_WoodsmanSettledSnow"
    original = "/Game/Mattekar/Rendition/WorldArt/TemperateCorner/M_SnowLadenSapling"
    material = unreal.load_asset(path) if library.does_asset_exist(path) else library.duplicate_asset(original, path)
    weight = snow_weight_code(json.loads((source / "settled-snow.json").read_text()))
    for prop in (unreal.MaterialProperty.MP_BASE_COLOR, unreal.MaterialProperty.MP_SUBSURFACE_COLOR):
        node = unreal.MaterialEditingLibrary.get_material_property_input_node(material, prop)
        if not isinstance(node, unreal.MaterialExpressionCustom) or node.get_editor_property("description") != "Conifer resting snow":
            raise RuntimeError("Expected the sapling's resting snow material output")
        code = node.get_editor_property("code")
        prefix, separator, finish = code.partition("return lerp(Surface,")
        if not separator or "float W=" not in prefix:
            raise RuntimeError("Unexpected sapling snow expression")
        node.set_editor_property("code", weight + separator + finish)
    unreal.MaterialEditingLibrary.recompile_material(material)
    assert library.save_loaded_asset(material, only_if_is_dirty=False)
    return material


material = settled_snow()
for name in ("woodsman-farmed-pine-a", "woodsman-farmed-pine-b"):
    record = json.loads((source / (name + ".provenance.json")).read_text())
    assert record["target_setup"] == "0x02000BC9" and record["spdx_license"] == "MIT"
    for extension, field in ((".glb", "export"), (".mesh.json", "promotion")):
        assert hashlib.sha256((source / (name + extension)).read_bytes()).hexdigest() == record[field]["sha256"]
    mesh = import_mesh(root, name, source / (name + ".glb"))
    for slot in range(len(mesh.static_materials)):
        mesh.set_material(slot, material)
    bound = record["geometry"]["maximum_wind_offset_cm"]
    for key in ("positive_bounds_extension", "negative_bounds_extension"):
        mesh.set_editor_property(key, unreal.Vector(bound, bound, bound))
    install(mesh)
    print("FARMED_PINE", name, [mesh.get_num_triangles(level) for level in range(4)])
