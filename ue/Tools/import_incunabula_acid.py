"""Build the shared acid-pool material from the authored Incunabula liquid shader."""

import hashlib
import json
from pathlib import Path
import sys

import unreal

PROJECT = Path(unreal.Paths.project_dir()).resolve()
sys.path.insert(0, str(PROJECT / "Tools"))
from import_shared_town_art import save_material
from material_graph_edit import batch, interpolated, quiet, require_no_play_session, surface_node
from material_weather_intent import exempt
from precision_field import add_world_position_cm

SOURCE = PROJECT / "SourceArt/Mattekar/Rendition/WorldArt/Dungeons/IncunabulaAcid"
ASSET = "/Game/Mattekar/Rendition/WorldArt/Dungeons/IncunabulaBridge/M_AcidPool"
# Preserve the phase of the original Vault animation across placements and origin rebases.
ORIGIN_CM = (25200., -481200., -1150.)


def build():
    require_no_play_session("Build the Vault acid")
    shader = (SOURCE / "acid.hlsl").read_bytes()
    record = json.loads((SOURCE / "payload.json").read_bytes())
    if record["spdx_license"] != "MIT" or hashlib.sha256(shader).hexdigest() != record["files"]["acid.hlsl"]:
        raise ValueError("Invalid Vault acid shader payload")
    code = shader.decode("ascii").replace("SHORE_SEGMENTS", """float4 distances = abs(Local.xyxy - Banks.xzyw);
shore = min(min(distances.x, distances.y), min(distances.z, distances.w));""")
    edit = unreal.MaterialEditingLibrary
    material = unreal.new_object(unreal.Material)
    with batch(material) as result:
        quiet(material, "tangent_space_normal", False)

        def node(kind, x=0, y=0):
            return edit.create_material_expression(material, kind, x, y)

        absolute = add_world_position_cm(node, "/Game/Mattekar/RuntimeContent/MPC_AcWorld", 0, 0)
        anchor = node(unreal.MaterialExpressionConstant3Vector)
        quiet(anchor, "constant", unreal.LinearColor(*ORIGIN_CM, 0.))
        relative = node(unreal.MaterialExpressionSubtract)
        if not (edit.connect_material_expressions(absolute, "", relative, "A") and
                edit.connect_material_expressions(anchor, "", relative, "B")):
            raise RuntimeError("Cannot anchor the Vault acid")
        properties = [("Colour", 3, "BASE_COLOR"), ("Normal", 3, "NORMAL"), ("Emissive", 3, "EMISSIVE_COLOR"),
                      ("Roughness", 1, "ROUGHNESS"), ("Specular", 1, "SPECULAR")]
        # XY bounds in mesh space. The fixture owner moves shared edges out of range.
        banks = node(unreal.MaterialExpressionVectorParameter)
        quiet(banks, "parameter_name", "PoolBanks")
        quiet(banks, "default_value", unreal.LinearColor(-500., 500., -500., 500.))
        bounds = node(unreal.MaterialExpressionAppendVector)
        if not (edit.connect_material_expressions(banks, "RGB", bounds, "A") and
                edit.connect_material_expressions(banks, "A", bounds, "B")):
            raise RuntimeError("Cannot connect acid pool banks")
        inputs = {"P": interpolated(material, relative), "Clock": node(unreal.MaterialExpressionTime),
                  "Local": interpolated(material, node(unreal.MaterialExpressionPreSkinnedPosition)), "Banks": bounds}
        outputs = surface_node(material, code, inputs,
                               [(name, size) for name, size, _ in properties])
        for name, _, prop in properties:
            if not edit.connect_material_property(outputs[name], "", getattr(unreal.MaterialProperty, "MP_" + prop)):
                raise RuntimeError("Cannot connect Vault acid " + name)
    if result.errors:
        raise RuntimeError(str(result.errors))
    save_material(exempt(material, "liquid"), ASSET)


if __name__ == "__main__":
    build()
