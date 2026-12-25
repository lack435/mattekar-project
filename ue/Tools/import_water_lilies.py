"""Save the two river lilies from their promoted World Art payloads."""
import hashlib
import json
from pathlib import Path
import sys

import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
from material_graph_edit import batch, clear_expressions, quiet
from temperate_conifer_authored_lods import install
from tree_mesh_import import import_mesh
from volcanic_conifer_material import custom

ROOT = "/Game/Mattekar/Rendition/WorldArt/TemperateCorner"
SOURCE = Path(unreal.Paths.project_dir()) / "SourceArt/Mattekar/Rendition/WorldArt/TemperateCorner"
EDIT = unreal.MaterialEditingLibrary
WORLD_MPC = "/Game/Mattekar/RuntimeContent/MPC_AcWorld"
# Set to 1 on a lily component outside protected climates (AcPrimitiveDataSlots::WaterLilyAutumn).
AUTUMN_INDEX = 17
AUTUMN_FADE = "Autumn lily pad fade"
# #8578: in Autumn the green pads fade to a straw olive, some further toward a brown edge, while the ivory
# petals keep their colour. Default and the protected climates read 0 and keep the summer pad.
AUTUMN_FADE_CODE = """
float A=saturate(Season)*Eligible;
[branch] if (A<=0.0) return Surface;
float Pad=saturate((Surface.g-max(Surface.r,Surface.b))*24.0);
float L=dot(Surface,float3(0.2126,0.7152,0.0722));
float3 Faded=L*lerp(float3(1.42,1.22,0.56),float3(1.62,0.98,0.48),Random);
return lerp(Surface,Faded,A*Pad*lerp(0.55,0.85,Random));
"""

# AcPrimitiveDataSlots::SeasonVanishAllowed. The lilies carry retail collision (a flat cylinder), so the
# guard leaves this 0 on them and Winter keeps every pad, dormant and frosted, instead of retiring it (#8621). Only a
# lily the guard finds collision-free (a DAT that drops the cylinder) still retracts and retires.
VANISH_PERMISSION_INDEX = 23
RETIRE = "Winter lily retire mask"
RETIRE_CODE = "return Allow > 0.5 && saturate(Winter) > 0.05 + 0.90 * Random ? 0.0 : 1.0;"
RETIRE_WEIGHT = "Winter lily retire weight"
RETIRE_WEIGHT_CODE = "return saturate(Winter) * step(0.5, Allow);"
DORMANCY = "Winter lily dormancy"
# A kept pad goes a dull olive-brown with a light frost, outside the protected climates (the Autumn eligibility).
DORMANCY_CODE = """
float W=saturate(Winter)*Eligible*(1.0-step(0.5,Allow));
[branch] if (W<=0.0) return Surface;
float L=dot(Surface,float3(0.2126,0.7152,0.0722));
float3 Dead=L*lerp(float3(1.10,0.86,0.52),float3(0.86,0.62,0.38),Random);
float3 Frosted=lerp(Dead,float3(0.64,0.68,0.74),0.30);
return lerp(Surface,Frosted,W*0.85);
"""


def checked(filename, digest):
    path = SOURCE / filename
    if hashlib.sha256(path.read_bytes()).hexdigest() != digest:
        raise ValueError("Water lily source hash mismatch: " + filename)
    return path


def vein_texture(form, surface):
    task = unreal.AssetImportTask()
    task.filename = str(checked(f"water-lily-{form}-veins.png", surface["veins_sha256"]))
    task.destination_path = ROOT
    task.destination_name = "T_WaterLilyVeins" + form.title()
    task.automated = True
    task.replace_existing = True
    unreal.AssetToolsHelpers.get_asset_tools().import_asset_tasks([task])
    texture = unreal.load_asset(task.imported_object_paths[0])
    texture.set_editor_property("srgb", False)
    texture.set_editor_property("compression_settings", unreal.TextureCompressionSettings.TC_MASKS)
    assert unreal.EditorAssetLibrary.save_loaded_asset(texture, only_if_is_dirty=False)
    return texture


def world_point(material, height_cm):
    point = EDIT.create_material_expression(material, unreal.MaterialExpressionConstant3Vector)
    quiet(point, "constant", unreal.LinearColor(0, 0, height_cm, 0))
    transform = EDIT.create_material_expression(material, unreal.MaterialExpressionTransformPosition)
    quiet(transform, "transform_source_type", unreal.MaterialPositionTransformSource.TRANSFORMPOSSOURCE_INSTANCE)
    quiet(transform, "transform_type", unreal.MaterialPositionTransformSource.TRANSFORMPOSSOURCE_WORLD)
    assert EDIT.connect_material_expressions(point, "", transform, "")
    return transform


def autumn_fade(material):
    """Wrap the lily's base colour in AUTUMN_FADE_CODE, or refresh that code when it is already there."""
    node = next((n for n in EDIT.get_material_expressions(material)
                 if isinstance(n, unreal.MaterialExpressionCustom)
                 and n.get_editor_property("description") == AUTUMN_FADE), None)
    if node is not None:
        node.set_editor_property("code", AUTUMN_FADE_CODE)
        return
    surface = EDIT.get_material_property_input_node(material, unreal.MaterialProperty.MP_BASE_COLOR)
    output = EDIT.get_material_property_input_node_output_name(material, unreal.MaterialProperty.MP_BASE_COLOR)
    season = EDIT.create_material_expression(material, unreal.MaterialExpressionCollectionParameter)
    season.set_editor_property("collection", unreal.load_asset(WORLD_MPC))
    season.set_editor_property("parameter_name", "SeasonAutumn")
    eligible = EDIT.create_material_expression(material, unreal.MaterialExpressionScalarParameter)
    quiet(eligible, "parameter_name", "LilyAutumn")
    quiet(eligible, "default_value", 0.0)
    quiet(eligible, "use_custom_primitive_data", True)
    quiet(eligible, "primitive_data_index", AUTUMN_INDEX)
    random = EDIT.create_material_expression(material, unreal.MaterialExpressionPerInstanceRandom)
    fade = custom(material, AUTUMN_FADE, AUTUMN_FADE_CODE,
                  [("Surface", surface, output or ""), ("Season", season, ""), ("Eligible", eligible, ""),
                   ("Random", random, "")])
    assert EDIT.connect_material_property(fade, "", unreal.MaterialProperty.MP_BASE_COLOR)


def find_node(material, cls, test):
    return next((n for n in EDIT.get_material_expressions(material) if isinstance(n, cls) and test(n)), None)


def winter_guard(material):
    """Gate the Winter retire and collapse on the collision guard's permission and give a kept pad its dormancy.

    Idempotent: refreshes RETIRE's code and inputs, and adds or refreshes RETIRE_WEIGHT and DORMANCY by description.
    """
    custom_named = lambda label: find_node(material, unreal.MaterialExpressionCustom,
                                           lambda n: n.get_editor_property("description") == label)
    winter = find_node(material, unreal.MaterialExpressionCollectionParameter,
                       lambda n: str(n.get_editor_property("parameter_name")) == "SeasonWinter")
    random = find_node(material, unreal.MaterialExpressionPerInstanceRandom, lambda n: True)
    eligible = find_node(material, unreal.MaterialExpressionScalarParameter,
                         lambda n: str(n.get_editor_property("parameter_name")) == "LilyAutumn")
    retire = custom_named(RETIRE)
    if not (winter and random and eligible and retire):
        raise RuntimeError(material.get_name() + " lacks its Winter retire or Autumn eligibility; rebuild it")
    allow = find_node(material, unreal.MaterialExpressionScalarParameter,
                      lambda n: str(n.get_editor_property("parameter_name")) == "SeasonVanishAllowed")
    if allow is None:
        allow = EDIT.create_material_expression(material, unreal.MaterialExpressionScalarParameter)
        quiet(allow, "parameter_name", "SeasonVanishAllowed")
        quiet(allow, "default_value", 0.0)
        quiet(allow, "use_custom_primitive_data", True)
    quiet(allow, "primitive_data_index", VANISH_PERMISSION_INDEX)
    inputs = []
    for name in ("Winter", "Random", "Allow"):
        item = unreal.CustomInput()
        item.set_editor_property("input_name", name)
        inputs.append(item)
    quiet(retire, "inputs", inputs)
    quiet(retire, "code", RETIRE_CODE)
    for source, name in ((winter, "Winter"), (random, "Random"), (allow, "Allow")):
        assert EDIT.connect_material_expressions(source, "", retire, name)
    assert EDIT.connect_material_property(retire, "", unreal.MaterialProperty.MP_OPACITY_MASK)
    weight = custom_named(RETIRE_WEIGHT)
    if weight is None:
        weight = custom(material, RETIRE_WEIGHT, RETIRE_WEIGHT_CODE, [("Winter", winter, ""), ("Allow", allow, "")],
                        unreal.CustomMaterialOutputType.CMOT_FLOAT1)
    quiet(weight, "code", RETIRE_WEIGHT_CODE)
    response = EDIT.get_material_property_input_node(material, unreal.MaterialProperty.MP_WORLD_POSITION_OFFSET)
    if not isinstance(response, unreal.MaterialExpressionLinearInterpolate):
        raise RuntimeError(material.get_name() + " has no Winter collapse on its offset; rebuild it")
    assert EDIT.connect_material_expressions(weight, "", response, "Alpha")
    dormancy = custom_named(DORMANCY)
    if dormancy is None:
        surface = EDIT.get_material_property_input_node(material, unreal.MaterialProperty.MP_BASE_COLOR)
        output = EDIT.get_material_property_input_node_output_name(material, unreal.MaterialProperty.MP_BASE_COLOR)
        dormancy = custom(material, DORMANCY, DORMANCY_CODE,
                          [("Surface", surface, output or ""), ("Winter", winter, ""), ("Eligible", eligible, ""),
                           ("Allow", allow, ""), ("Random", random, "")])
        assert EDIT.connect_material_property(dormancy, "", unreal.MaterialProperty.MP_BASE_COLOR)
    quiet(dormancy, "code", DORMANCY_CODE)


def refresh_winter():
    """Apply winter_guard to the saved lily masters without re-importing their sources."""
    if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world():
        raise RuntimeError("Stop PIE before editing the lily masters")
    for form in ("plain", "flowering"):
        material = unreal.load_asset(f"{ROOT}/M_WaterLily{form.title()}")
        with batch(material) as graph:
            winter_guard(material)
        if graph.errors:
            raise RuntimeError(str(graph.errors))
        assert unreal.EditorAssetLibrary.save_loaded_asset(material, only_if_is_dirty=False)
        print("LILY_WINTER", material.get_path_name())


def refresh_autumn():
    """Add or refresh the Autumn fade on the saved lily masters without re-importing their sources."""
    if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world():
        raise RuntimeError("Stop PIE before editing the lily masters")
    for form in ("plain", "flowering"):
        material = unreal.load_asset(f"{ROOT}/M_WaterLily{form.title()}")
        with batch(material) as graph:
            autumn_fade(material)
        if graph.errors:
            raise RuntimeError(str(graph.errors))
        assert unreal.EditorAssetLibrary.save_loaded_asset(material, only_if_is_dirty=False)
        print("LILY_AUTUMN", material.get_path_name())


def lily_material(form, surface, texture):
    pigment = checked("water-lily-pigment.hlsl", surface["pigment_sha256"]).read_text("ascii")
    name = "M_WaterLily" + form.title()
    material = unreal.load_asset(f"{ROOT}/{name}") or unreal.AssetToolsHelpers.get_asset_tools().create_asset(
        name, ROOT, unreal.Material, unreal.MaterialFactoryNew())
    with batch(material) as graph:
        clear_expressions(material)
        for flag in ("two_sided", "used_with_instanced_static_meshes", "dithered_lod_transition"):
            quiet(material, flag, True)
        quiet(material, "blend_mode", unreal.BlendMode.BLEND_MASKED)
        quiet(material, "opacity_mask_clip_value", 0.333)
        color = EDIT.create_material_expression(material, unreal.MaterialExpressionVertexColor)
        uv = EDIT.create_material_expression(material, unreal.MaterialExpressionTextureCoordinate)
        mask = EDIT.create_material_expression(material, unreal.MaterialExpressionTextureSample)
        mask.texture = texture
        mask.sampler_type = unreal.MaterialSamplerType.SAMPLERTYPE_MASKS
        assert EDIT.connect_material_expressions(uv, "", mask, "UVs")
        blade = custom(material, "Branching leaf veins", pigment,
                       [("Color", color, ""), ("UV", uv, ""), ("VeinMask", mask, "R"), ("Blade", color, "A")])
        assert EDIT.connect_material_property(blade, "", unreal.MaterialProperty.MP_BASE_COLOR)
        for value, prop in ((surface["roughness"], unreal.MaterialProperty.MP_ROUGHNESS),
                            (0.5, unreal.MaterialProperty.MP_SPECULAR)):
            constant = EDIT.create_material_expression(material, unreal.MaterialExpressionConstant)
            quiet(constant, "r", value)
            assert EDIT.connect_material_property(constant, "", prop)
        # Water plants have no soil affinity. Where the collision guard allows it (winter_guard), retire them in
        # the opacity mask so they vanish at every distance even beyond the ground-cover WPO cutoff (#8267),
        # while retracting nearby pads smoothly during the ease.
        winter = EDIT.create_material_expression(material, unreal.MaterialExpressionCollectionParameter)
        winter.set_editor_property("collection", unreal.load_asset("/Game/Mattekar/RuntimeContent/MPC_AcWorld"))
        winter.set_editor_property("parameter_name", "SeasonWinter")
        random = EDIT.create_material_expression(material, unreal.MaterialExpressionPerInstanceRandom)
        retire = custom(material, RETIRE, RETIRE_CODE,
                        [("Winter", winter, ""), ("Random", random, "")],
                        unreal.CustomMaterialOutputType.CMOT_FLOAT1)
        assert EDIT.connect_material_property(retire, "", unreal.MaterialProperty.MP_OPACITY_MASK)
        pivot = world_point(material, 0)
        position = EDIT.create_material_expression(material, unreal.MaterialExpressionWorldPosition)
        quiet(position, "world_position_shader_offset",
              unreal.WorldPositionIncludedOffsets.WPT_EXCLUDE_ALL_SHADER_OFFSETS)
        collapse = EDIT.create_material_expression(material, unreal.MaterialExpressionSubtract)
        assert EDIT.connect_material_expressions(pivot, "", collapse, "A")
        assert EDIT.connect_material_expressions(position, "", collapse, "B")
        response = EDIT.create_material_expression(material, unreal.MaterialExpressionLinearInterpolate)
        quiet(response, "const_a", 0.0)
        assert EDIT.connect_material_expressions(collapse, "", response, "B")
        assert EDIT.connect_material_expressions(winter, "", response, "Alpha")
        if form == "flowering":
            code = checked("water-lily-flowering-waterline.hlsl", surface["waterline_sha256"]).read_text("ascii")
            offset = custom(material, "Flowering blade water clearance", code,
                            [("Origin", pivot, ""), ("BladeCenter", world_point(material, 7.4), "")])
            assert EDIT.connect_material_expressions(offset, "", response, "A")
        assert EDIT.connect_material_property(response, "", unreal.MaterialProperty.MP_WORLD_POSITION_OFFSET)
        # A broad floating blade shows the crossed ripples in the tree film as a grid.
        # The foliage film uses scattered beads and also keeps ivory petals out of the bark response.
        if not unreal.AcSurfaceMaterialGeneratorLibrary.compose_vegetation_weather(
                material, tree=False, grass_foliage=True):
            raise RuntimeError("Could not compose the lily weather response")
        # Over the finished colour, the order refresh_autumn adds it to a saved master in.
        autumn_fade(material)
        # Then the guard's permission on the retire and collapse, and the kept pad's dormancy over the Autumn colour.
        winter_guard(material)
    if graph.errors:
        raise RuntimeError(str(graph.errors))
    assert unreal.EditorAssetLibrary.save_loaded_asset(material, only_if_is_dirty=False)
    return material


def build():
    if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world():
        raise RuntimeError("Stop PIE before importing the lily family")
    editor = unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
    for form, setup in (("plain", "0x020003D1"), ("flowering", "0x020003D2")):
        asset = "water-lily-" + form
        counts = []
        for level in range(4):
            name = asset + (f"-lod{level}" if level else "")
            record = json.loads((SOURCE / (name + ".provenance.json")).read_bytes())
            if (record["target_setup"], record["status"], record["provenance"], record["spdx_license"]) != (
                    setup, "accepted", "ProjectAuthored", "MIT"):
                raise ValueError("Unexpected lily provenance for " + name)
            checked(name + ".glb", record["export"]["sha256"])
            checked(name + ".mesh.json", record["promotion"]["sha256"])
            counts.append(record["geometry"]["triangles"])
            if level == 0:
                surface = record["surface"]
        material = lily_material(form, surface, vein_texture(form, surface))
        mesh = import_mesh(ROOT, asset, SOURCE / (asset + ".glb"))
        mesh.set_material(0, material)
        install(mesh)
        for level, count in enumerate(counts):
            if (mesh.get_num_triangles(level) != count or mesh.get_num_sections(level) != 1
                    or editor.get_num_uv_channels(mesh, level) != 1):
                raise RuntimeError(f"{asset} geometry changed at LOD{level}: {mesh.get_num_triangles(level)} of {count}")
        editor.remove_collisions(mesh)
        body = mesh.get_editor_property("body_setup")
        body.set_editor_property("agg_geom", unreal.KAggregateGeom())
        body.set_editor_property("collision_trace_flag", unreal.CollisionTraceFlag.CTF_USE_COMPLEX_AS_SIMPLE)
        mesh.set_editor_property("lod_for_collision", 3)
        if form == "flowering":
            # At native scales 0.6-2.5, the shader moves the blade by up to 6.3 local cm.
            for key in ("positive_bounds_extension", "negative_bounds_extension"):
                mesh.set_editor_property(key, unreal.Vector(0, 0, 7))
        assert unreal.EditorAssetLibrary.save_loaded_asset(mesh, only_if_is_dirty=False)
        unused = f"{ROOT}/{asset}/Materials"
        if unreal.EditorAssetLibrary.does_directory_exist(unused):
            assert unreal.EditorAssetLibrary.delete_directory(unused)
        print(asset, counts)


if __name__ == "__main__":
    if "--autumn" in sys.argv:
        refresh_autumn()
    elif "--winter" in sys.argv:
        refresh_winter()
    else:
        build()
