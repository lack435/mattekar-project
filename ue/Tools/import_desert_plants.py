"""Import the four desert plants. Run with editor Python outside PIE."""

import hashlib
import json
import sys
from pathlib import Path

import unreal as u

TOOLS = Path(__file__).resolve().parent
sys.path.insert(0, str(TOOLS))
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

ROOT = "/Game/Mattekar/Rendition/WorldArt/DesertPlants"
SOURCE = TOOLS.parent / "SourceArt" / ROOT[6:]
assets = u.EditorAssetLibrary


def plant_material(woody):
    name = "M_DesertTwigs" if woody else "M_DesertBlades"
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
        quiet(mat, "shading_model", u.MaterialShadingModel.MSM_TWO_SIDED_FOLIAGE)
        for key in ("Spring", "Autumn", "Winter"):
            weight = node(u.MaterialExpressionCollectionParameter)
            weight.set_editor_property("collection", u.load_asset(seasons.WORLD_MPC))
            weight.set_editor_property("parameter_name", "Season" + key)
            pins[key] = weight
        # AcBiomeDressingCustomData::WinterCoverCustomData. Scenery has a different index.
        cover = node(u.MaterialExpressionPerInstanceCustomData)
        cover.set_editor_property("data_index", 4)
        cover.set_editor_property("const_default_value", 0.0)
        pins["Cover"] = cover
        ports = surface_node(
            mat,
            (TOOLS / "desert_plants.hlsl")
            .read_text(encoding="ascii")
            .replace("WOODY_FAMILY", "1" if woody else "0"),
            pins,
            (("Pigment", 3), ("Normal", 3), ("Gloss", 1), ("Subsurface", 3), ("Thickness", 1)),
        )
        for key, prop in [
            ("Pigment", "BASE_COLOR"),
            ("Normal", "NORMAL"),
            ("Gloss", "ROUGHNESS"),
            ("Subsurface", "SUBSURFACE_COLOR"),
            ("Thickness", "OPACITY"),
        ]:
            if not edit.connect_material_property(
                ports[key], "", getattr(u.MaterialProperty, "MP_" + prop)
            ):
                raise RuntimeError(key)
        motion = node(u.MaterialExpressionMaterialFunctionCall)
        motion.set_material_function(u.load_asset("/Game/Mattekar/RuntimeContent/MF_AcBiomeMotion"))
        for key, value in {
            "Archetype": 0.23 if woody else 0.0,
            "CalmBreeze": 0.0,
            "Rooted": 1.0,
            "RootHeightCm": 53.0 if woody else 41.0,
            "MaximumOffsetCm": 4 if woody else 9,
            "SpringHz": 1.4 if woody else 1.87,
            "MotionStrength": 0.28 if woody else 0.71,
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
            raise RuntimeError("Cannot compose blade weather")
    if build.errors:
        raise RuntimeError(str(build.errors))
    material_weather_intent.require(mat, ROOT + "/" + name)
    errors = u.AcHoltburgPreviewLibrary.verify_material_shader_maps(mat)
    if errors:
        raise RuntimeError(str(errors))
    save(mat)
    return mat


def bind_plants(blades, twigs):
    profile = u.load_asset("/Game/Mattekar/Rendition/Biome/P2/DA_TemperateRemastered")
    rows = list(profile.get_editor_property("authored_species_bindings"))
    materials = {
        "species/desert-wind-grass": blades,
        "species/dry-tuft": blades,
        "species/desert-shrub": twigs,
        "species/desert-dead-scrub": twigs,
    }
    for row in rows:
        material = materials.pop(row.get_editor_property("species_key"), None)
        if material:
            row.set_editor_property("material", material)
    if materials:
        raise RuntimeError(f"Missing plant bindings: {list(materials)}")
    profile.set_editor_property("authored_species_bindings", rows)
    save(profile)


def build():
    require_no_play_session("Import desert plants")
    record = json.loads((SOURCE / "plants.provenance.json").read_bytes())
    families = ["WindGrass", "DryTuftClump", "DryShrubCluster", "DeadScrub"]
    rows = {"SM_Desert" + family + suffix: family for family in families for suffix in ("", "_B", "_C")}
    if record["payloads"].keys() != {f"{name}_LOD{k}.json" for name in rows for k in range(4)}:
        raise ValueError("Incomplete desert plant family")
    for name, digest in record["payloads"].items():
        if hashlib.sha256((SOURCE / name).read_bytes()).hexdigest() != digest:
            raise ValueError(name)
    surfaces = [plant_material(woody) for woody in (False, True)]
    for name, family in rows.items():
        woody = family in ("DryShrubCluster", "DeadScrub")
        distances = (695 if family == "DryTuftClump" else 540, 1020, 1450)
        install_mesh(
            "/Game/Mattekar/Rendition/Biome/P2",
            SOURCE,
            name,
            surfaces[woody],
            distances,
            wind_cm=4 if woody else 9,
        )
    bind_plants(*surfaces)


if __name__ == "__main__":
    build()
