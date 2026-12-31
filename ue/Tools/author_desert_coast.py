"""Save the shared shoreline kit. Input is the art-lab kit's prepared export."""

import json
from pathlib import Path
import runpy
import sys

import unreal as u

sys.path.insert(0, str(Path(__file__).resolve().parent))
import authored_roof_weather as weather
from material_graph_edit import batch, clear_expressions, quiet, require_no_play_session
import material_weather_intent
from preview_desert_coast import material as terrain_graph
from terrain_splat_season import apply_settled_snow

ROOT = "/Game/Mattekar/Rendition/WorldArt/DesertCoast"
KIT = ROOT + "/Kit"
SHARED = ROOT + "/Shared"
ASSETS = u.EditorAssetLibrary
EDIT = u.MaterialEditingLibrary
TOOLS = u.AssetToolsHelpers.get_asset_tools()


def save(asset):
    if not asset or not ASSETS.save_loaded_asset(asset, only_if_is_dirty=False):
        raise RuntimeError("Could not save coastal asset " + str(asset))
    return asset


def asset(folder, name, cls=None, factory=None, source=None):
    path = folder + "/" + name
    if ASSETS.does_asset_exist(path):
        return u.load_asset(path)
    if source:
        return TOOLS.duplicate_asset(name, folder, source)
    return TOOLS.create_asset(name, folder, cls, factory)


def texture(folder, stem):
    name = "T_DesertCoast" + stem
    task = u.AssetImportTask()
    for key, value in dict(
        filename=str(folder / (stem + ".png")),
        destination_path=SHARED,
        destination_name=name,
        automated=True,
        replace_existing=True,
        save=False,
        factory=u.TextureFactory(),
    ).items():
        task.set_editor_property(key, value)
    TOOLS.import_asset_tasks([task])
    tex = u.load_asset(SHARED + "/" + name)
    tex.set_editor_property("srgb", False)
    tex.set_editor_property(
        "compression_settings", u.TextureCompressionSettings.TC_VECTOR_DISPLACEMENTMAP
    )
    return save(tex)


def terrain(folder):
    native = u.load_asset("/Game/Mattekar/RuntimeContent/M_AcTerrainSplat")
    beds = texture(folder, "Beds")
    ripples = texture(folder, "Ripples")
    straw = texture(folder, "Straw")
    master = asset(SHARED, "M_DesertCoast", source=native)
    terrain_graph(native, ripples, beds, ripples, master, straw)
    apply_settled_snow(master)
    save(master)
    for tier in ("Off", "Low", "High", "Ultra"):
        for family in ("Common", "NoVolcanic", "Volcanic"):
            suffix = family + "_" + tier
            parent_suffix = tier if family == "Volcanic" else suffix
            parent = u.load_asset(
                "/Game/Mattekar/RuntimeContent/SurfaceShaderVariants/MI_AcSurfaceTerrain_"
                + parent_suffix
            )
            variant = asset(SHARED, "MI_DesertCoast_" + suffix, source=parent)
            EDIT.set_material_instance_parent(variant, master)
            if family == "Volcanic":
                EDIT.set_material_instance_static_switch_parameter_value(
                    variant, "VolcanicLayerEnabled", True
                )
                EDIT.set_material_instance_static_switch_parameter_value(
                    variant, "TundraCompositionEnabled", False
                )
            EDIT.update_material_instance(variant)
            if errors := u.AcHoltburgPreviewLibrary.verify_material_shader_maps(
                variant
            ):
                raise RuntimeError(str(errors))
            save(variant)
    save_barren_overlap_materials(native, beds, ripples, straw)


def save_barren_overlap_materials(native=None, beds=None, ripples=None, straw=None):
    """Author M_DesertCoastBarren and its variants for coastal mountain overlap."""
    from author_barren_mountains import mountain_shadow_offset

    require_no_play_session("Authoring desert coast barren overlap materials")
    native = native or u.load_asset("/Game/Mattekar/RuntimeContent/M_AcTerrainSplat")
    beds = beds or u.load_asset(SHARED + "/T_DesertCoastBeds")
    ripples = ripples or u.load_asset(SHARED + "/T_DesertCoastRipples")
    straw = straw or u.load_asset(SHARED + "/T_DesertCoastStraw")
    master = asset(SHARED, "M_DesertCoastBarren", source=native)
    with batch(master) as build:
        mountain_shadow_offset(master)
    if build.errors:
        raise RuntimeError(str(build.errors))
    terrain_graph(native, ripples, beds, ripples, master, straw, with_barren=True)
    apply_settled_snow(master)
    save(master)
    for tier in ("Off", "Low", "High", "Ultra"):
        for family in ("Common", "NoVolcanic", "Volcanic"):
            suffix = family + "_" + tier
            parent_suffix = tier if family == "Volcanic" else suffix
            parent = u.load_asset(
                "/Game/Mattekar/RuntimeContent/SurfaceShaderVariants/MI_AcSurfaceTerrain_"
                + parent_suffix
            )
            variant = asset(SHARED, "MI_DesertCoastBarren_" + suffix, source=parent)
            EDIT.set_material_instance_parent(variant, master)
            if family == "Volcanic":
                EDIT.set_material_instance_static_switch_parameter_value(
                    variant, "VolcanicLayerEnabled", True
                )
                EDIT.set_material_instance_static_switch_parameter_value(
                    variant, "TundraCompositionEnabled", False
                )
            EDIT.update_material_instance(variant)
            if errors := u.AcHoltburgPreviewLibrary.verify_material_shader_maps(
                variant
            ):
                raise RuntimeError(str(errors))
            save(variant)
    print("DESERT_COAST_BARREN_SAVED")


def finish(folder, wood):
    name = "M_CoastDriftwood" if wood else "M_CoastPebble"
    mat = asset(SHARED, name, u.Material, u.MaterialFactoryNew())
    clear_expressions(mat)
    if wood:
        runpy.run_path(str(folder / "shore_wood_finish.py"))["build"](mat)
    else:
        with batch(mat) as build:
            quiet(mat, "used_with_instanced_static_meshes", True)
            tint = EDIT.create_material_expression(mat, u.MaterialExpressionVertexColor)
            EDIT.connect_material_property(tint, "", u.MaterialProperty.MP_BASE_COLOR)
            for prop, value in (
                (u.MaterialProperty.MP_SPECULAR, 0.29),
                (u.MaterialProperty.MP_ROUGHNESS, 0.53),
            ):
                node = EDIT.create_material_expression(
                    mat, u.MaterialExpressionConstant
                )
                quiet(node, "r", value)
                EDIT.connect_material_property(node, "", prop)
        if build.errors:
            raise RuntimeError(str(build.errors))
    material_weather_intent.exterior(mat, weather.OAK if wood else weather.STONE)
    material_weather_intent.require(mat, SHARED + "/" + name)
    return save(mat)


def foliage(bush):
    name = "MI_CoastSaltbush" if bush else "MI_CoastWindGrass"
    mat = asset(
        SHARED, name, u.MaterialInstanceConstant, u.MaterialInstanceConstantFactoryNew()
    )
    EDIT.set_material_instance_parent(
        mat, u.load_asset("/Game/Mattekar/Rendition/Biome/P2/M_BiomeFoliage")
    )
    for key, value in dict(
        BiomeRooted=1.0,
        BiomeRootHeightCm=60.0 if bush else 50.0,
        BiomeMaximumOffsetCm=4.0 if bush else 6.0,
        BiomeMotionArchetype=0.25,
        BiomeMotionStrength=(41 if bush else 56) / 255.0,
    ).items():
        EDIT.set_material_instance_scalar_parameter_value(mat, key, value)
    tint = (0.91, 1.08, 1.09) if bush else (1.0, 1.0, 1.0)
    EDIT.set_material_instance_vector_parameter_value(
        mat, "BiomeColorTint", u.LinearColor(*tint, 1.0)
    )
    EDIT.update_material_instance(mat)
    return save(mat)


def mesh(folder, stem, mat, screens, destination=None):
    rows = json.loads((folder / (stem + ".json")).read_bytes())
    directory, name = destination or (KIT, "SM_Coast" + stem)
    m = asset(directory, name, u.StaticMesh)
    editor = u.get_editor_subsystem(u.StaticMeshEditorSubsystem)
    for i, (row, screen) in enumerate(zip(rows, screens, strict=True)):
        level = u.AcPreviewMeshLod()
        level.set_editor_property("vertices", [u.Vector(*v) for v in row["v"]])
        level.set_editor_property("triangles", [n for tri in row["t"] for n in tri])
        level.set_editor_property("colors", [u.LinearColor(*v, 1.0) for v in row["c"]])
        level.set_editor_property("u_vs", [u.Vector2D(*v) for v in row["uv"]])
        level.set_editor_property("screen_size", 1.0)
        source = u.AcHoltburgPreviewLibrary.create_preview_mesh_lods([level], mat)
        if not source:
            raise RuntimeError(f"Invalid {stem} LOD {i}")
        if i == 0:
            m.set_editor_property(
                "static_materials", source.get_editor_property("static_materials")
            )
        if editor.set_lod_from_static_mesh(m, i, source, 0, True) != i:
            raise RuntimeError(f"Could not copy {stem} LOD {i}")
        settings = editor.get_lod_build_settings(m, i)
        settings.recompute_normals = False
        settings.recompute_tangents = False
        editor.set_lod_build_settings(m, i, settings)
        reduction = editor.get_lod_reduction_settings(m, i)
        reduction.base_lod_model = i
        reduction.percent_triangles = reduction.percent_vertices = 1.0
        editor.set_lod_reduction_settings(m, i, reduction)
    if not editor.set_lod_screen_sizes(m, screens):
        raise RuntimeError("Could not set coverage for " + stem)
    if [m.get_num_triangles(i) for i in range(m.get_num_lods())] != [
        len(r["t"]) for r in rows
    ]:
        raise RuntimeError("Coastal mesh changed detail: " + stem)
    save(m)


def edge_kit(folder):
    require_no_play_session("Authoring the windblown dune kit")
    grass = u.load_asset(SHARED + "/MI_CoastWindGrass")
    for name in ("Fan", "Straw0", "Straw1"):
        mesh(folder, name, grass, [1.0, 0.030])
    mesh(folder, "Shelf", u.load_asset(SHARED + "/M_CoastPebble"), [1.0, 0.055])
    native = u.load_asset("/Game/Mattekar/Rendition/Biome/P2/M_BiomeFoliage")
    master = asset(SHARED, "M_DesertDebris", source=native)
    # The shared foliage finish supplies the species tint, normals and weather.
    pigment = next(
        n
        for n in EDIT.get_material_expressions(master)
        if isinstance(n, u.MaterialExpressionCustom)
        and "AcBiomeGrassSurface(" in n.get_editor_property("code")
    )
    minerals = texture(folder, "Minerals")
    with batch(master) as build:
        pins = list(pigment.get_editor_property("inputs"))
        if not any(
            str(pin.get_editor_property("input_name")) == "MicroAtlas" for pin in pins
        ):
            obj = EDIT.create_material_expression(
                master, u.MaterialExpressionTextureObject
            )
            obj.set_editor_property("texture", minerals)
            quiet(obj, "sampler_type", u.MaterialSamplerType.SAMPLERTYPE_LINEAR_COLOR)
            pin = u.CustomInput()
            pin.set_editor_property("input_name", "MicroAtlas")
            quiet(pigment, "inputs", [*pins, pin])
            if not EDIT.connect_material_expressions(obj, "", pigment, "MicroAtlas"):
                raise RuntimeError("Could not connect the mineral atlas")
        quiet(
            pigment,
            "code",
            Path(__file__).with_name("desert_coast_debris.hlsl").read_text(),
        )
    if build.errors:
        raise RuntimeError(str(build.errors))
    save(master)
    mesh(
        folder,
        "Micro",
        master,
        [1.0, 0.145, 0.042],
        ("/Game/Mattekar/Rendition/Biome/P2", "SM_DesertMicroComposite"),
    )

    bind_debris_profile(master)


def bind_debris_profile(master):
    profile = u.load_asset("/Game/Mattekar/Rendition/Biome/P2/DA_TemperateRemastered")
    bindings = list(profile.get_editor_property("authored_species_bindings"))
    mineral_species = {
        "species/desert-pebble",
        "species/sandstone-shard",
    }
    for row in bindings:
        if row.get_editor_property("species_key") in mineral_species:
            row.set_editor_property("material", master)
    profile.set_editor_property("authored_species_bindings", bindings)
    save(profile)


def author(folder):
    require_no_play_session("Authoring the desert coast")
    wood, stone = finish(folder, True), finish(folder, False)
    for i in range(4):
        mesh(folder, f"Wood{i}", wood, [1.0, 0.058, 0.024])
    for i in range(9):
        mesh(folder, f"Stone{i}", stone, [1.0, 0.006])
    frond = u.load_asset("/Game/Mattekar/Rendition/Biome/P2/SM_DesertPalmFrondLitter")
    mesh(folder, "Frond", frond.static_materials[0].material_interface, [1.0, 0.027])
    mesh(folder, "Bush", foliage(True), [1.0, 0.028])
    mesh(folder, "Grass", foliage(False), [1.0, 0.0165])
    edge_kit(folder)
    terrain(folder)
    print("DESERT_COAST_KIT_SAVED")


if __name__ == "__main__":
    author(Path(sys.argv[1]).resolve())
