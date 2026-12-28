"""Author the two wetland pilot materials and cookable plant kit from the art-lab source."""

import hashlib
import json
from pathlib import Path
import runpy
import sys

import unreal as u

sys.path.insert(0, str(Path(__file__).resolve().parent))
import authored_roof_weather
from material_graph_edit import batch, quiet, require_no_play_session
import material_weather_intent
import precision_field
from obsidian_plains_material import DESCRIPTION, connect
import section_preserving_lods
from terrain_splat_season import WORLD_MPC, apply_settled_snow

ROOT = "/Game/Mattekar/Rendition/WorldArt/Wetland"
SHARED = ROOT + "/Shared"
LIB = u.EditorAssetLibrary
EDIT = u.MaterialEditingLibrary


def save(asset):
    if not LIB.save_loaded_asset(asset, only_if_is_dirty=False):
        raise RuntimeError("Could not save " + asset.get_path_name())
    return asset


def create(name, kind, factory):
    path = SHARED + "/" + name
    return (
        u.load_asset(path)
        if LIB.does_asset_exist(path)
        else u.AssetToolsHelpers.get_asset_tools().create_asset(name, SHARED, kind, factory)
    )


def duplicate(source, name):
    path = SHARED + "/" + name
    return (
        u.load_asset(path)
        if LIB.does_asset_exist(path)
        else u.AssetToolsHelpers.get_asset_tools().duplicate_asset(name, SHARED, source)
    )


def texture(folder, stem):
    name = "T_" + stem
    path = SHARED + "/" + name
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
    u.AssetToolsHelpers.get_asset_tools().import_asset_tasks([task])
    tex = u.load_asset(path)
    color = stem.endswith("_albedo")
    tex.set_editor_property("srgb", color)
    tex.set_editor_property(
        "compression_settings",
        u.TextureCompressionSettings.TC_DEFAULT
        if color
        else u.TextureCompressionSettings.TC_VECTOR_DISPLACEMENTMAP,
    )
    return save(tex)


def terrain(folder, site, maps, images):
    native = u.load_asset("/Game/Mattekar/RuntimeContent/M_AcTerrainSplat")
    master = duplicate(native, "M_Wetland" + site)

    def node_for(mat):
        return next(
            n
            for n in EDIT.get_material_expressions(mat)
            if isinstance(n, u.MaterialExpressionCustom)
            and n.get_editor_property("description") == DESCRIPTION
        )

    node = node_for(master)
    with batch(master) as build:
        for switch in EDIT.get_material_expressions(master):
            if isinstance(switch, u.MaterialExpressionStaticSwitchParameter) and str(
                switch.get_editor_property("parameter_name")
            ) in ("VolcanicLayerEnabled", "TundraCompositionEnabled"):
                quiet(switch, "default_value", False)
        vectors = {"WetlandPage", "WetlandChartOrigin"}
        names = list(maps) + sorted(vectors)
        pins = list(node.get_editor_property("inputs"))
        existing = {str(p.get_editor_property("input_name")) for p in pins}
        for name in names:
            if name not in existing:
                p = u.CustomInput()
                p.set_editor_property("input_name", name)
                pins.append(p)
        quiet(node, "inputs", pins)
        for name in names:
            kind = (
                u.MaterialExpressionVectorParameter
                if name in vectors
                else u.MaterialExpressionTextureObjectParameter
            )
            source = next(
                (
                    n
                    for n in EDIT.get_material_expressions(master)
                    if isinstance(n, kind) and str(n.get_editor_property("parameter_name")) == name
                ),
                None,
            )
            if not source:
                source = EDIT.create_material_expression(master, kind)
                source.set_editor_property("parameter_name", name)
            if name in vectors:
                scale = 1 / 204 if name == "WetlandPage" else 0
                source.set_editor_property("default_value", u.LinearColor(0, 0, scale, 1))
            else:
                stem = maps[name]
                tex = images[stem] if stem else images["bank_wrack_relief"]
                source.set_editor_property("texture", tex)
                source.set_editor_property(
                    "sampler_type",
                    u.MaterialSamplerType.SAMPLERTYPE_COLOR
                    if stem.endswith("_albedo")
                    else u.MaterialSamplerType.SAMPLERTYPE_LINEAR_COLOR,
                )
            connect(source, "RGB" if name in vectors else "", node, name)
        shader = (folder / "flood_grass.hlsl").read_text(encoding="ascii")
        if site == "Marsh":
            shader = ((folder / "marsh_floor.hlsl").read_text(encoding="ascii")
                      + "\n#define MIXED_WETLAND_BANK\n#define BankField FloodField\n"
                      + "#define Broad FloodBroad\n#define Detail FloodDetail\n" + shader
                      + "\n#undef Detail\n#undef Broad\n#undef BankField\n#undef MIXED_WETLAND_BANK\n"
                      + "if(inlandWeight>.001) return IncomingColor;\n")
        quiet(node, "code", shader + "\n" + node_for(native).get_editor_property("code"))
    if build.errors:
        raise RuntimeError(str(build.errors))
    apply_settled_snow(master)
    save(master)
    for tier in ("Off", "Low", "High", "Ultra"):
        for family in ("Common", "NoVolcanic", "Volcanic"):
            suffix = family + "_" + tier
            parent_suffix = tier if family == "Volcanic" else suffix
            parent = u.load_asset(
                "/Game/Mattekar/RuntimeContent/SurfaceShaderVariants/MI_AcSurfaceTerrain_" + parent_suffix
            )
            variant = duplicate(parent, "MI_Wetland" + site + "_" + suffix)
            EDIT.set_material_instance_parent(variant, master)
            if family == "Volcanic":
                EDIT.set_material_instance_static_switch_parameter_value(
                    variant, "VolcanicLayerEnabled", True
                )
                EDIT.set_material_instance_static_switch_parameter_value(
                    variant, "TundraCompositionEnabled", False
                )
            EDIT.update_material_instance(variant)
            if errors := u.AcHoltburgPreviewLibrary.verify_material_shader_maps(variant):
                raise RuntimeError(str(errors))
            save(variant)


def save_mesh(source, name, far_screen=0.032):
    path = ROOT + "/Kit/" + name
    mesh = (
        u.load_asset(path)
        if LIB.does_asset_exist(path)
        else u.AssetToolsHelpers.get_asset_tools().create_asset(name, ROOT + "/Kit", u.StaticMesh, None)
    )
    mesh.set_editor_property("static_materials", source.get_editor_property("static_materials"))
    editor = u.get_editor_subsystem(u.StaticMeshEditorSubsystem)
    if editor.set_lod_from_static_mesh(mesh, 0, source, 0, True) != 0:
        raise RuntimeError("Could not build " + path)
    section_preserving_lods.build(mesh, [(1.0, 1.0), (0.47, 0.11), (0.18, far_screen)], weighted=True)
    save(mesh)


def author(folder):
    require_no_play_session("Authoring the wetland kit")
    manifest = json.loads((folder / "kit.provenance.json").read_bytes())
    for name, expected in manifest["sha256"].items():
        path = folder / name
        data = path.read_bytes()
        if path.suffix != ".png":
            data = data.replace(b"\r\n", b"\n")
        if hashlib.sha256(data).hexdigest() != expected:
            raise ValueError("Wetland source checksum mismatch: " + name)
    maps, flood = terrain_maps()
    stems = (set(maps.values()) | set(flood.values()) | {"creeping_bank_blades_albedo"}) - {""}
    images = {stem: texture(folder, stem) for stem in sorted(stems)}
    author_kit(folder, maps, flood, images)


def terrain_maps():
    maps = dict(
        BankField="",
        Broad="creeping_woven_runner_albedo",
        Duff="creeping_wet_wrack_albedo",
        Peat="bank_peat_albedo",
        Detail="creeping_woven_slopes",
        WoodedField="",
        InlandBroad="bank_duff_albedo",
        InlandDuff="bank_wrack_albedo",
        InlandRelief="bank_wrack_relief",
        FloodField="",
        FloodBroad="sawato_flood_grass_albedo",
        FloodDetail="sawato_flood_slopes",
    )
    flood = dict(
        BankField="",
        Broad="sawato_flood_grass_albedo",
        Duff=maps["Duff"],
        Peat=maps["Peat"],
        Detail="sawato_flood_slopes",
    )
    return maps, flood


def winter_litter(litter):
    """Apply the same settled cover as the creeping plants to the masked leaf and reed debris."""
    require_no_play_session("Updating winter wetland litter")
    prop = u.MaterialProperty.MP_OPACITY_MASK
    mask = EDIT.get_material_property_input_node(litter, prop)
    description = "Wetland litter under settled snow"
    if not mask:
        raise RuntimeError("Wetland litter requires a cutout mask")
    with batch(litter) as build:
        if isinstance(mask, u.MaterialExpressionCustom) and mask.get_editor_property("description") == description:
            node = mask
        else:
            def make(cls, x, y):
                return EDIT.create_material_expression(litter, cls, x, y)

            season = make(u.MaterialExpressionCollectionParameter, 300, 1050)
            season.set_editor_property("collection", u.load_asset(WORLD_MPC))
            season.set_editor_property("parameter_name", "SeasonWinter")
            load = make(u.MaterialExpressionPerInstanceCustomData, 300, 1150)
            quiet(load, "data_index", 4)  # WinterCoverCustomData
            bindings = dict(Cutout=mask, Season=season, Load=load,
                            AbsoluteCm=precision_field.add_world_position_cm(make, WORLD_MPC, 300, 920),
                            Depth=make(u.MaterialExpressionPixelDepth, 300, 1250))
            node = make(u.MaterialExpressionCustom, 650, 920)
            quiet(node, "description", description)
            quiet(node, "output_type", u.CustomMaterialOutputType.CMOT_FLOAT1)
            inputs = []
            for name in bindings:
                pin = u.CustomInput()
                pin.set_editor_property("input_name", name)
                inputs.append(pin)
            quiet(node, "inputs", inputs)
            for name, source in bindings.items():
                connect(source, "", node, name)
            if not EDIT.connect_material_property(node, "", prop):
                raise RuntimeError("Cannot connect wetland litter mask")
        quiet(node, "include_file_paths", ["/Plugin/AcBridge/Private/AcSeasonGroundPlants.ush"])
        quiet(node, "code", "return Cutout * (1.0 - AcGroundPlantBurial(LWCAbsoluteCm, Load, Season, Depth));")
    if build.errors:
        raise RuntimeError(str(build.errors))


def author_kit(folder, maps, flood, images):
    kit = runpy.run_path(str(folder / "wetland_plants.py"))
    litter = create("M_WetlandLitter", u.Material, u.MaterialFactoryNew())
    EDIT.delete_all_material_expressions(litter)
    kit["material"](images["creeping_bank_blades_albedo"], master=litter)
    litter.set_editor_property("dithered_lod_transition", True)
    material_weather_intent.exterior(litter, authored_roof_weather.OAK)
    winter_litter(litter)
    material_weather_intent.require(litter, litter.get_path_name())
    save(litter)
    foliage = u.load_asset("/Game/Mattekar/Rendition/Biome/P2/M_BiomeFoliage")
    settings = {
        "sedge": (1.0, 40.0, 25.0, 1.60),
        "runner": (0.94, 8.0, 2.8, 1.65),
        "swath": (1.0, 7.0, 3.0, 4.55),
    }
    for kind, count in (("sedge", 4), ("runner", 8), ("reed", 4), ("leaf", 4), ("branch", 1), ("swath", 4)):
        material = litter
        if kind in settings:
            archetype, height, offset, tint = settings[kind]
            material = create(
                "MI_Wetland" + kind.title(),
                u.MaterialInstanceConstant,
                u.MaterialInstanceConstantFactoryNew(),
            )
            EDIT.set_material_instance_parent(material, foliage)
            for param, val in dict(
                BiomeRooted=1.0,
                BiomeRootHeightCm=height,
                BiomeMaximumOffsetCm=offset,
                BiomeMotionArchetype=archetype,
                BiomeMotionStrength=1.0,
                BiomeShortGrass=float(kind == "swath"),
            ).items():
                EDIT.set_material_instance_scalar_parameter_value(material, param, val)
            EDIT.set_material_instance_vector_parameter_value(
                material, "BiomeColorTint", u.LinearColor(tint, tint, tint, 1)
            )
            EDIT.update_material_instance(material)
            save(material)
        for style in range(count):
            if kind == "swath":
                source = kit["swath_mesh"](style, material, kit["Geometry"])
            elif kind == "branch":
                source = kit["wood"]()
            else:
                source = kit["cast_leaf" if kind == "leaf" else kind](style, material)
            # The tall sedge thins visibly at its last level, so it swaps farther out (docs/lod-audit.md).
            save_mesh(source, f"SM_Wetland{kind.title()}{style}", 0.0175 if kind == "sedge" else 0.032)
    terrain(folder, "Marsh", maps, images)
    terrain(folder, "Grass", flood, images)
    print("Wetland kit saved")


if __name__ == "__main__":
    author(Path(sys.argv[1]).resolve())
