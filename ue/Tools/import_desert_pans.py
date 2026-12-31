"""Import the low clay, cushion and succulent groups. Run with editor Python outside PIE."""

import hashlib
import json
import sys
from pathlib import Path

import unreal as u

TOOLS = Path(__file__).resolve().parent
sys.path.insert(0, str(TOOLS))
import authored_roof_weather
import material_weather_intent
import seasonal_vegetation_material as seasons
from desert_mesh_import import install_mesh, save
from material_graph_edit import (
    batch,
    clear_expressions,
    mesh_position,
    quiet,
    require_no_play_session,
    surface_node,
)

ROOT = "/Game/Mattekar/Rendition/WorldArt/DesertPans"
SOURCE = TOOLS.parent / "SourceArt" / ROOT[6:]
assets = u.EditorAssetLibrary


def finish(kind):
    clay = kind == "ClayPan"
    name = "M_Desert" + kind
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

        quiet(mat, "dithered_lod_transition", True)

        def node(t):
            return edit.create_material_expression(mat, t)

        pins = {
            "Position": node(u.MaterialExpressionWorldPosition),
            "Surf": node(u.MaterialExpressionVertexNormalWS),
            "Tint": node(u.MaterialExpressionVertexColor),
            "Flow": node(u.MaterialExpressionTextureCoordinate),
        }
        pins["Position"] = mesh_position(mat, pins["Position"])
        if not clay:
            quiet(mat, "blend_mode", u.BlendMode.BLEND_MASKED)
            quiet(mat, "shading_model", u.MaterialShadingModel.MSM_TWO_SIDED_FOLIAGE)
        for key in ["Winter"] if clay else ["Winter", "Spring"]:
            weight = node(u.MaterialExpressionCollectionParameter)
            weight.set_editor_property("collection", u.load_asset(seasons.WORLD_MPC))
            weight.set_editor_property("parameter_name", "Season" + key)
            pins[key] = weight
        # AcBiomeDressingCustomData::WinterCoverCustomData. Scenery has a different index.
        cover = node(u.MaterialExpressionPerInstanceCustomData)
        cover.set_editor_property("data_index", 4)
        cover.set_editor_property("const_default_value", 0.0)
        pins["Cover"] = cover
        # The dry-season albedo stays constant. Only exposed winter cover and
        # spring flowers vary, wind moves each rooted leaf from its mesh base.
        ports = surface_node(
            mat,
            (TOOLS / "desert_pans.hlsl")
            .read_text(encoding="ascii")
            .replace("CLAY_PAN", "1" if clay else "0"),
            {k: v for k, v in pins.items() if k != "Spring"},
            (("Pigment", 3), ("Normal", 3), ("Gloss", 1)),
        )
        links = [
            (ports["Pigment"], "BASE_COLOR"),
            (ports["Normal"], "NORMAL"),
            (ports["Gloss"], "ROUGHNESS"),
        ]
        if not clay:
            mask = surface_node(
                mat,
                (TOOLS / "desert_pans_mask.hlsl").read_text(encoding="ascii"),
                {"Flow": pins["Flow"], "Spring": pins["Spring"]},
                (("Cut", 1),),
            )
            leaf = surface_node(
                mat,
                "float3 Transmission=Pigment*.64; float Thickness=.78;",
                {"Pigment": ports["Pigment"]},
                (("Transmission", 3), ("Thickness", 1)),
            )
            links.extend(
                [
                    (mask["Cut"], "OPACITY_MASK"),
                    (leaf["Transmission"], "SUBSURFACE_COLOR"),
                    (leaf["Thickness"], "OPACITY"),
                ]
            )
        for port, prop in links:
            if not edit.connect_material_property(port, "", getattr(u.MaterialProperty, "MP_" + prop)):
                raise RuntimeError(prop)
        if not clay:
            motion = node(u.MaterialExpressionMaterialFunctionCall)
            motion.set_material_function(u.load_asset("/Game/Mattekar/RuntimeContent/MF_AcBiomeMotion"))
            for key, value in {
                "Archetype": 0.23,
                "CalmBreeze": 0.0,
                "Rooted": 1.0,
                "RootHeightCm": 8.0 if kind == "Cushion" else 19.0,
                "MaximumOffsetCm": 1.1,
                "SpringHz": 1.76,
                "MotionStrength": 0.18 if kind == "Cushion" else 0.1,
                "RawPush": 0.0,
                "ContactResponse": 1.0,
            }.items():
                c = node(u.MaterialExpressionConstant)
                quiet(c, "r", value)
                if not edit.connect_material_expressions(c, "", motion, key):
                    raise RuntimeError(key)
            if not edit.connect_material_property(
                motion, "WorldPositionOffset", u.MaterialProperty.MP_WORLD_POSITION_OFFSET
            ):
                raise RuntimeError("Cannot connect wind")
            specular = node(u.MaterialExpressionConstant)
            quiet(specular, "r", 0.28)
            if not edit.connect_material_property(specular, "", u.MaterialProperty.MP_SPECULAR):
                raise RuntimeError("Cannot connect dry specular")
            if not u.AcSurfaceMaterialGeneratorLibrary.compose_vegetation_weather(mat, False, True):
                raise RuntimeError("Cannot compose plant weather")
    if build.errors:
        raise RuntimeError(str(build.errors))
    if clay:
        material_weather_intent.exterior(mat, authored_roof_weather.STONE)
    material_weather_intent.require(mat, ROOT + "/" + name)
    errors = u.AcHoltburgPreviewLibrary.verify_material_shader_maps(mat)
    if errors:
        raise RuntimeError(str(errors))
    save(mat)
    return mat


def build():
    require_no_play_session("Import desert pans")
    record = json.loads((SOURCE / "pans.provenance.json").read_bytes())
    kinds = ("ClayPan", "Cushion", "Succulent")
    names = {f"SM_Desert{kind}_{i:02d}": kind for kind in kinds for i in range(3)}
    if record["payloads"].keys() != {f"{name}_LOD{k}.json" for name in names for k in range(4)}:
        raise ValueError("Incomplete desert pans")
    for name, digest in record["payloads"].items():
        if hashlib.sha256((SOURCE / name).read_bytes()).hexdigest() != digest:
            raise ValueError(name)
    surfaces = {kind: finish(kind) for kind in kinds}
    for name, kind in names.items():
        install_mesh(
            ROOT, SOURCE, name, surfaces[kind], (550, 1050, 2000), wind_cm=0 if kind == "ClayPan" else 1.1
        )


if __name__ == "__main__":
    build()
