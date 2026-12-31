"""Import the desert herbs and litter. Run with editor Python outside PIE."""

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

ROOT = "/Game/Mattekar/Rendition/WorldArt/DesertHerbs"
SOURCE = TOOLS.parent / "SourceArt" / ROOT[6:]
assets = u.EditorAssetLibrary


# Mesh, species, surface, and actual instance switch distances in cm.
FAMILIES = (
    ("DesertWildflowers", "desert-wildflowers", "Wildflowers", (510, 1170, 1430)),
    ("DesertSpearRosette", "desert-spear-rosette", "SpearRosette", (525, 925, 1510)),
    ("HerbMyrrh", "herb-myrrh", "Myrrh", (560, 960, 1500)),
    ("DesertCurledLeafLitter", "desert-curled-leaf-litter", "Litter", (480, 790, 1200)),
    ("DesertPalmFrondLitter", "desert-palm-frond-litter", "Litter", (550, 925, 1490)),
)
# Match the existing species motion in AcBiomeAuthoredMotion.
MOTION = {
    "Wildflowers": (60, 4, 0.16),
    "SpearRosette": (65, 2, 0.08),
    "Myrrh": (65, 5, 0.18),
}


def material(kind):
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
                world_normal,
                source_space.TRANSFORMSOURCE_WORLD,
                target_space.TRANSFORM_INSTANCE,
            ),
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

        code = (TOOLS / "desert_herbs.hlsl").read_text(encoding="ascii")
        for flag, family in (
            ("FALLEN", "Litter"),
            ("MYRRH", "Myrrh"),
            ("BLOOMS", "Wildflowers"),
        ):
            code = code.replace(flag, "1" if kind == family else "0")
        ports = surface_node(
            mat,
            code,
            pins,
            (
                ("Pigment", 3),
                ("Normal", 3),
                ("Gloss", 1),
                ("Subsurface", 3),
                ("Thickness", 1),
            ),
        )
        ports["Normal"] = transform_vector(
            ports["Normal"],
            source_space.TRANSFORMSOURCE_INSTANCE,
            target_space.TRANSFORM_WORLD,
        )
        if kind == "Wildflowers":
            quiet(mat, "blend_mode", u.BlendMode.BLEND_MASKED)
            # Only the petal bands are seasonal. Round into the unused gap
            # between adjacent bands to avoid clipping individual vertices.
            mask = surface_node(
                mat,
                "float band=floor(Flow.x*.5+.25); float count=8.+3.*Spring-6.*Autumn-8.*Winter;"
                "float Cut=(band>=2. && band<16.) ? step(band-2.+.5,count) : 1.;",
                {k: pins[k] for k in ("Flow", "Spring", "Autumn", "Winter")},
                (("Cut", 1),),
            )
            ports.update(mask)
        links = {
            "Pigment": "BASE_COLOR",
            "Normal": "NORMAL",
            "Gloss": "ROUGHNESS",
            "Subsurface": "SUBSURFACE_COLOR",
            "Thickness": "OPACITY",
            "Cut": "OPACITY_MASK",
        }
        for key, port in ports.items():
            if not edit.connect_material_property(
                port, "", getattr(u.MaterialProperty, "MP_" + links[key])
            ):
                raise RuntimeError(key)
        if kind in MOTION:
            height, reach, strength = MOTION[kind]
            motion = node(u.MaterialExpressionMaterialFunctionCall)
            motion.set_material_function(
                u.load_asset("/Game/Mattekar/RuntimeContent/MF_AcBiomeMotion")
            )
            for key, value in {
                "Archetype": 0.23 if kind == "Myrrh" else 0.0,
                "CalmBreeze": 0.0,
                "Rooted": 1.0,
                "RootHeightCm": height,
                "MaximumOffsetCm": reach,
                "SpringHz": 1.4 if kind == "Myrrh" else 1.87,
                "MotionStrength": strength,
                "RawPush": 0.0,
                "ContactResponse": 1.0,
            }.items():
                c = node(u.MaterialExpressionConstant)
                quiet(c, "r", value)
                if not edit.connect_material_expressions(c, "", motion, key):
                    raise RuntimeError(key)
            if not edit.connect_material_property(
                motion,
                "WorldPositionOffset",
                u.MaterialProperty.MP_WORLD_POSITION_OFFSET,
            ):
                raise RuntimeError("Cannot connect wind")
        specular = node(u.MaterialExpressionConstant)
        quiet(specular, "r", 0.28)
        if not edit.connect_material_property(
            specular, "", u.MaterialProperty.MP_SPECULAR
        ):
            raise RuntimeError("Cannot connect dry specular")
        if not u.AcSurfaceMaterialGeneratorLibrary.compose_vegetation_weather(
            mat, False, True
        ):
            raise RuntimeError("Cannot compose herb weather")
    if build.errors:
        raise RuntimeError(str(build.errors))
    material_weather_intent.require(mat, ROOT + "/" + name)
    errors = u.AcHoltburgPreviewLibrary.verify_material_shader_maps(mat)
    if errors:
        raise RuntimeError(str(errors))
    save(mat)
    return mat


def install_fronds(litter):
    """Use the live litter surface for whole and torn white-bark palm fronds."""
    record = json.loads((SOURCE / "fronds.provenance.json").read_bytes())
    names = [f"SM_DesertDryFrond_{i:02d}" for i in range(6)]
    if record["payloads"].keys() != {f"{name}_LOD{k}.json" for name in names for k in range(4)}:
        raise ValueError("Incomplete dry palm fronds")
    for name, digest in record["payloads"].items():
        if hashlib.sha256((SOURCE / name).read_bytes()).hexdigest() != digest:
            raise ValueError(name)
    for name in names:
        install_mesh(ROOT, SOURCE, name, litter, (540, 1480, 2250))


def build():
    require_no_play_session("Import desert herbs and litter")
    record = json.loads((SOURCE / "herbs.provenance.json").read_bytes())
    rows = {
        "SM_" + name + suffix: (kind, distances)
        for name, _, kind, distances in FAMILIES
        for suffix in ("", "_B", "_C")
    }
    if record["payloads"].keys() != {
        f"{name}_LOD{k}.json" for name in rows for k in range(4)
    }:
        raise ValueError("Incomplete herb and litter family")
    for name, digest in record["payloads"].items():
        if hashlib.sha256((SOURCE / name).read_bytes()).hexdigest() != digest:
            raise ValueError(name)
    surfaces = {kind: material(kind) for kind in (*MOTION, "Litter")}
    install_fronds(surfaces["Litter"])
    for name, (kind, distances) in rows.items():
        install_mesh(
            "/Game/Mattekar/Rendition/Biome/P2",
            SOURCE,
            name,
            surfaces[kind],
            distances,
            wind_cm=MOTION[kind][1] if kind in MOTION else 0,
        )
    profile = u.load_asset("/Game/Mattekar/Rendition/Biome/P2/DA_TemperateRemastered")
    bindings = list(profile.get_editor_property("authored_species_bindings"))
    materials = {"species/" + slug: surfaces[kind] for _, slug, kind, _ in FAMILIES}
    for row in bindings:
        surface = materials.pop(row.get_editor_property("species_key"), None)
        if surface:
            row.set_editor_property("material", surface)
    if materials:
        raise RuntimeError(f"Missing herb or litter bindings: {list(materials)}")
    profile.set_editor_property("authored_species_bindings", bindings)
    save(profile)


if __name__ == "__main__":
    build()
