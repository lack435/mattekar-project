"""Build the two Vault gill finishes with the gallery's shared wind graph."""

from pathlib import Path
import sys

import unreal

sys.path.insert(0, str(Path(unreal.Paths.project_dir()).resolve() / "Tools"))
from material_graph_edit import batch, quiet, require_no_play_session
from material_weather_intent import exempt
from olthoi_ceiling_material import add_wind


def build():
    require_no_play_session("Build the Vault gill wind finishes")
    donors = "/Game/Mattekar/Rendition/WorldArt/Dungeons/"
    folder = donors + "IncunabulaBridge"
    edit = unreal.MaterialEditingLibrary
    for name, source in [
        ("M_GillFace", "OlthoiLightOrgan/M_membrane"),
        ("M_GillBack", "OlthoiAcidBasin/M_chitin"),
    ]:
        destination = folder + "/" + name
        material = unreal.load_asset(destination)
        if not material:
            material = unreal.AssetToolsHelpers.get_asset_tools().duplicate_asset(
                name, folder, unreal.load_asset(donors + source)
            )
        if not isinstance(material, unreal.Material):
            raise RuntimeError("Expected a duplicated gill surface at " + destination)
        wpo = unreal.MaterialProperty.MP_WORLD_POSITION_OFFSET
        if not edit.get_material_property_input_node(material, wpo):
            with batch(material) as compiled:
                # Wind UV.y is the bend weight. Both halves carry the same
                # blue vertex channel along the blade; their finish UVs differ.
                fields = edit.create_material_expression(material, unreal.MaterialExpressionVertexColor)
                zero = edit.create_material_expression(material, unreal.MaterialExpressionConstant)
                uv = edit.create_material_expression(material, unreal.MaterialExpressionAppendVector)
                if not (
                    edit.connect_material_expressions(zero, "", uv, "A")
                    and edit.connect_material_expressions(fields, "B", uv, "B")
                ):
                    raise RuntimeError("Cannot connect the gill bend weight")
                add_wind(material, uv)
                quiet(material, "max_world_position_offset_displacement", 18.0)
            if compiled.errors:
                raise RuntimeError(str(compiled.errors))
        problems = unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(material)
        if problems or not edit.get_material_property_input_node(material, wpo):
            raise RuntimeError("Gill wind shader failed: " + str(problems))
        # The Vault is underground: its gills are never rained on. A duplicate does not keep its
        # donor's declared exemption, so declare it here.
        exempt(material, "interior")
        if not unreal.EditorAssetLibrary.save_loaded_asset(material, only_if_is_dirty=False):
            raise RuntimeError("Could not save " + destination)


if __name__ == "__main__":
    build()
