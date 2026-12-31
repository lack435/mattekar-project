"""Import four live desert stone groups. Run with editor Python outside PIE."""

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

ROOT = "/Game/Mattekar/Rendition/WorldArt/DesertStones"
SOURCE = TOOLS.parent / "SourceArt" / ROOT[6:]
assets = u.EditorAssetLibrary


def finish(kind):
    quartz = kind == "Quartz"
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

        def transform_vector(value, source, target):
            transform = node(u.MaterialExpressionTransform)
            quiet(transform, "transform_source_type", source)
            quiet(transform, "transform_type", target)
            if not edit.connect_material_expressions(value, "", transform, ""):
                raise RuntimeError("Cannot transform stone normal")
            return transform

        source_space = u.MaterialVectorCoordTransformSource
        target_space = u.MaterialVectorCoordTransform
        world_normal = node(u.MaterialExpressionVertexNormalWS)
        pins = {
            "Position": node(u.MaterialExpressionWorldPosition),
            "WorldSurf": world_normal,
            "Surf": transform_vector(
                world_normal, source_space.TRANSFORMSOURCE_WORLD, target_space.TRANSFORM_INSTANCE
            ),
            "Tint": node(u.MaterialExpressionVertexColor),
            "Flow": node(u.MaterialExpressionTextureCoordinate),
        }
        pins["Position"] = mesh_position(mat, pins["Position"])
        if quartz:
            quiet(mat, "shading_model", u.MaterialShadingModel.MSM_SUBSURFACE)
        weight = node(u.MaterialExpressionCollectionParameter)
        weight.set_editor_property("collection", u.load_asset(seasons.WORLD_MPC))
        weight.set_editor_property("parameter_name", "SeasonWinter")
        pins["Winter"] = weight
        # AcBiomeDressingCustomData::WinterCoverCustomData. Scenery has a different index.
        cover = node(u.MaterialExpressionPerInstanceCustomData)
        cover.set_editor_property("data_index", 4)
        cover.set_editor_property("const_default_value", 0.0)
        pins["Cover"] = cover
        ports = surface_node(
            mat,
            (TOOLS / "desert_stones.hlsl")
            .read_text(encoding="ascii")
            .replace("FRAGMENTS", "1" if kind == "Fragments" else "0"),
            pins,
            (("Pigment", 3), ("Normal", 3), ("Gloss", 1)),
        )
        normal = transform_vector(
            ports["Normal"], source_space.TRANSFORMSOURCE_INSTANCE, target_space.TRANSFORM_WORLD
        )
        links = [
            (ports["Pigment"], "BASE_COLOR"),
            (normal, "NORMAL"),
            (ports["Gloss"], "ROUGHNESS"),
        ]
        if quartz:
            transmission = surface_node(
                mat,
                "float q=step(.91,Tint.r);float3 Light=Pigment*.19*q;float Thickness=1.-q*(.37+.20*Tint.b);",
                {"Pigment": ports["Pigment"], "Tint": pins["Tint"]},
                (("Light", 3), ("Thickness", 1)),
            )
            links.extend(
                [(transmission["Light"], "SUBSURFACE_COLOR"), (transmission["Thickness"], "OPACITY")]
            )
        for port, prop in links:
            if not edit.connect_material_property(port, "", getattr(u.MaterialProperty, "MP_" + prop)):
                raise RuntimeError(prop)
    if build.errors:
        raise RuntimeError(str(build.errors))
    material_weather_intent.exterior(mat, authored_roof_weather.STONE)
    material_weather_intent.require(mat, ROOT + "/" + name)
    errors = u.AcHoltburgPreviewLibrary.verify_material_shader_maps(mat)
    if errors:
        raise RuntimeError(str(errors))
    save(mat)
    return mat


FAMILIES = {
    "IronstoneChips": ("ironstone-chips", "Fragments", (385, 1060, 1380)),
    "MineralFragments": ("mineral-fragments", "Fragments", (385, 1380, 1780)),
    "WeatheredSlab": ("weathered-slab", "Beds", (440, 880, 1780)),
    "QuartzCluster": ("quartz-cluster", "Quartz", (440, 880, 1780)),
}


def build():
    require_no_play_session("Import desert stones")
    record = json.loads((SOURCE / "stones.provenance.json").read_bytes())
    names = {
        "SM_Desert" + name + suffix: family
        for name, family in FAMILIES.items()
        for suffix in ("", "_B", "_C")
    }
    if record["payloads"].keys() != {f"{name}_LOD{k}.json" for name in names for k in range(4)}:
        raise ValueError("Incomplete desert stones")
    for name, digest in record["payloads"].items():
        if hashlib.sha256((SOURCE / name).read_bytes()).hexdigest() != digest:
            raise ValueError(name)
    surfaces = {kind: finish(kind) for kind in ("Fragments", "Beds", "Quartz")}
    folder = "/Game/Mattekar/Rendition/Biome/P2"
    for name, (_, kind, distances) in names.items():
        install_mesh(folder, SOURCE, name, surfaces[kind], distances)
    profile = u.load_asset(folder + "/DA_TemperateRemastered")
    rows = list(profile.get_editor_property("authored_species_bindings"))
    materials = {"species/desert-" + slug: surfaces[kind] for slug, kind, _ in FAMILIES.values()}
    for row in rows:
        material = materials.pop(row.get_editor_property("species_key"), None)
        if material:
            row.set_editor_property("material", material)
    if materials:
        raise RuntimeError(f"Missing stone bindings: {list(materials)}")
    profile.set_editor_property("authored_species_bindings", rows)
    save(profile)


if __name__ == "__main__":
    build()
