"""Import the approved Woodsman flower wreath and its weather-aware finish outside PIE."""
import hashlib
import json
from pathlib import Path
import sys

import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
import collision_lod
import section_preserving_lods
import surface_weather_graph as weather
from authored_surface_tiers import refresh_after_import
from material_graph_edit import batch, quiet

ASSETS = "/Game/Mattekar/Rendition/Holtburg/Fixtures/Props"
SOURCE = Path(unreal.Paths.project_dir()) / "SourceArt/Mattekar/Rendition/Holtburg/Props"
PREVIEW = unreal.AcHoltburgPreviewLibrary


def save(asset):
    if not asset or not unreal.EditorAssetLibrary.save_loaded_asset(asset, only_if_is_dirty=False):
        raise RuntimeError(f"Failed to save flower wreath asset {asset}")
    return asset


def flower_material():
    material = unreal.new_object(unreal.Material)
    edit = unreal.MaterialEditingLibrary

    def constant(value):
        node = edit.create_material_expression(material, unreal.MaterialExpressionConstant)
        node.set_editor_property("r", value)
        return node

    with batch(material) as build:
        quiet(material, "two_sided", True)
        quiet(material, "used_with_instanced_static_meshes", True)
        colour = edit.create_material_expression(material, unreal.MaterialExpressionVertexColor)
        runtime = "/Game/Mattekar/RuntimeContent"
        weather.compose_wet_only(material, colour, "", runtime + "/MF_AcSurfaceWeather",
                                 runtime + "/MPC_AcWorld", runtime + "/T_AcCoverageDefault",
                                 dry_roughness_source=constant(.85), dry_specular_source=constant(.19))
    if build.errors:
        raise RuntimeError(str(build.errors))
    saved = save(PREVIEW.promote_holtburg_material(material, ASSETS + "/M_FlowerWreath"))
    errors = PREVIEW.verify_material_shader_maps(saved)
    if errors:
        raise RuntimeError(str(errors))
    return saved


def build():
    if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world():
        raise RuntimeError("Stop PIE before importing the flower wreath")
    manifest = json.loads((SOURCE / "flower-wreath.provenance.json").read_bytes())
    data = (SOURCE / "flower-wreath.mesh.json").read_bytes()
    if hashlib.sha256(data).hexdigest() != manifest["promotion"]["sha256"]:
        raise ValueError("Flower wreath payload checksum mismatch")
    part = json.loads(data)
    material = flower_material()
    positions = part["vertices"]
    mesh = PREVIEW.create_prop_mesh(
        [unreal.Vector(*p) for p in positions], part["triangles"],
        [unreal.LinearColor(*c, 1) for c in part["colors"]],
        [unreal.Vector2D(p[0] / 60, p[1] / 60) for p in positions],
        [unreal.Vector(*n) for n in part["normals"]], material, ASSETS + "/SM_flower_wreath_body")
    if not mesh:
        raise RuntimeError("Failed to create the flower wreath mesh")
    section_preserving_lods.build(mesh, [(1., 1.), (.46, .26), (.14, .11), (.035, .04)], weighted=True)
    collision_lod.apply(mesh)
    save(mesh)
    refresh_after_import([ASSETS + "/M_FlowerWreath"])
    print("FLOWER_WREATH", [mesh.get_num_triangles(level) for level in range(mesh.get_num_lods())])


if __name__ == "__main__":
    build()
