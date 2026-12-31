"""Import the fallen limbs and low slabs. Run with editor Python outside PIE."""

import hashlib
import json
from pathlib import Path
import sys
import unreal as u

TOOLS = Path(__file__).resolve().parent
sys.path.insert(0, str(TOOLS))
import authored_roof_weather
from desert_mesh_import import install_mesh, save
import material_weather_intent
from material_graph_edit import (
    mesh_position,
    batch,
    clear_expressions,
    quiet,
    require_no_play_session,
    surface_node,
)

ROOT = "/Game/Mattekar/Rendition/WorldArt/DesertWindfall"
SOURCE = TOOLS.parent / "SourceArt" / ROOT[6:]
assets = u.EditorAssetLibrary


def slab_material():
    name = "M_DesertLayeredSlab"
    tools = u.AssetToolsHelpers.get_asset_tools()
    mat = (
        assets.load_asset(ROOT + "/" + name)
        if assets.does_asset_exist(ROOT + "/" + name)
        else tools.create_asset(name, ROOT, u.Material, u.MaterialFactoryNew())
    )
    edit = u.MaterialEditingLibrary
    with batch(mat) as build:
        clear_expressions(mat)
        quiet(mat, "two_sided", True)
        quiet(mat, "tangent_space_normal", False)
        quiet(mat, "used_with_instanced_static_meshes", True)

        def node(t):
            return edit.create_material_expression(mat, t)

        pins = dict(
            Position=mesh_position(mat, node(u.MaterialExpressionWorldPosition)),
            Surf=node(u.MaterialExpressionVertexNormalWS),
            Tint=node(u.MaterialExpressionVertexColor),

        )
        ports = surface_node(
            mat,
            (TOOLS / "desert_slab.hlsl").read_text(encoding="ascii"),
            pins,
            (("Pigment", 3), ("Normal", 3), ("Gloss", 1)),
        )
        for key, prop in [("Pigment", "BASE_COLOR"), ("Normal", "NORMAL"), ("Gloss", "ROUGHNESS")]:
            if not edit.connect_material_property(
                ports[key], "", getattr(u.MaterialProperty, "MP_" + prop)
            ):
                raise RuntimeError(key)
    if build.errors:
        raise RuntimeError(str(build.errors))
    material_weather_intent.exterior(mat, authored_roof_weather.STONE)
    save(mat)
    return mat


def build():
    require_no_play_session("Import desert windfall")
    record = json.loads((SOURCE / "windfall.provenance.json").read_bytes())
    wood = ["SM_DesertFallenLimb", "SM_DesertBrokenBranch"]
    stone = [f"SM_DesertLayeredSlab_{i:02d}" for i in range(3)]
    if record["payloads"].keys() != {f"{name}_LOD{k}.json" for name in wood + stone for k in range(4)}:
        raise ValueError("Incomplete windfall")
    for name, digest in record["payloads"].items():
        if hashlib.sha256((SOURCE / name).read_bytes()).hexdigest() != digest:
            raise ValueError(name)
    wood_finish = u.load_asset("/Game/Mattekar/Rendition/WorldArt/NaturalDeadwood/M_DeadwoodWindfall")
    if not wood_finish:
        raise RuntimeError("Missing deadwood surface")
    stone_finish = slab_material()
    for name in wood + stone:
        install_mesh(ROOT, SOURCE, name, wood_finish if name in wood else stone_finish, (550, 1625, 2850))
    print("WINDFALL SHADERS", u.AcHoltburgPreviewLibrary.verify_material_shader_maps(stone_finish))


if __name__ == "__main__":
    build()
