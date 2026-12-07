"""Author the reusable Golem Vent mesh kit and the bounded Plains atmosphere material."""
import math
import random

import unreal as u

import authored_roof_weather
import material_weather_intent
import precision_field
from material_graph_edit import batch, clear_expressions, quiet, surface_node
from obsidian_ground_surface import EDIT, PACKAGE, connect, source


def asset(name, cls, factory):
    path = PACKAGE + "/" + name
    obj = u.load_asset(path) if u.EditorAssetLibrary.does_asset_exist(path) else None
    return obj or u.AssetToolsHelpers.get_asset_tools().create_asset(name, PACKAGE, cls, factory)


def atmosphere():
    mat = asset("M_ObsidianVioletAsh", u.Material, u.MaterialFactoryNew())
    with batch(mat) as build:
        clear_expressions(mat)
        quiet(mat, "material_domain", u.MaterialDomain.MD_POST_PROCESS)
        quiet(mat, "blendable_location", u.BlendableLocation.BL_SCENE_COLOR_AFTER_TONEMAPPING)
        def camera(cls, x, y):
            if cls == u.MaterialExpressionWorldPosition:
                cls = u.MaterialExpressionCameraPositionWS
            return EDIT.create_material_expression(mat, cls, x, y)
        eye = precision_field.add_world_position_cm(camera, "/Game/Mattekar/RuntimeContent/MPC_AcWorld", -20, 320)
        scene = EDIT.create_material_expression(mat, u.MaterialExpressionSceneTexture)
        scene.set_editor_property("scene_texture_id", u.SceneTextureId.PPI_POST_PROCESS_INPUT0)
        node = EDIT.create_material_expression(mat, u.MaterialExpressionCustom)
        bindings = dict(Scene=scene, Eye=eye, Sight=EDIT.create_material_expression(mat, u.MaterialExpressionCameraVectorWS),
                        DepthCm=EDIT.create_material_expression(mat, u.MaterialExpressionSceneDepth))
        inputs = []
        for name in bindings:
            pin = u.CustomInput()
            pin.set_editor_property("input_name", name)
            inputs.append(pin)
        quiet(node, "inputs", inputs)
        quiet(node, "output_type", u.CustomMaterialOutputType.CMOT_FLOAT3)
        quiet(node, "code", source("violet_ash"))
        for name, expr in bindings.items():
            connect(expr, node, name)
        if not EDIT.connect_material_property(node, "", u.MaterialProperty.MP_EMISSIVE_COLOR):
            raise RuntimeError("Could not connect the Plains atmosphere")
    if build.errors:
        raise RuntimeError(str(build.errors))
    return mat


def chip_material():
    mat = asset("M_ObsidianFlakes", u.Material, u.MaterialFactoryNew())
    with batch(mat) as build:
        clear_expressions(mat)
        quiet(mat, "used_with_instanced_static_meshes", True)
        binds = dict(UV=EDIT.create_material_expression(mat, u.MaterialExpressionTextureCoordinate),
                     Pigment=EDIT.create_material_expression(mat, u.MaterialExpressionVertexColor))
        result = surface_node(mat, source("vent_flake"), binds, (("Color", 3), ("Normal", 3), ("Roughness", 1), ("Specular", 1)))
        for name, prop in (("Color", "BASE_COLOR"), ("Normal", "NORMAL"), ("Roughness", "ROUGHNESS"), ("Specular", "SPECULAR")):
            if not EDIT.connect_material_property(result[name], "", getattr(u.MaterialProperty, "MP_" + prop)):
                raise RuntimeError("Could not connect flake " + name)
    if build.errors:
        raise RuntimeError(str(build.errors))
    material_weather_intent.exterior(mat, authored_roof_weather.STONE)
    return mat


def fragment(slot, material):
    rng = random.Random(6131 + slot)
    count = rng.randrange(5, 8)
    tabular = slot >= 4
    height = rng.uniform(7, 12) if tabular else rng.uniform(16, 33)
    width = rng.uniform(.43, .75) if tabular else rng.uniform(.66, .95)
    foot, top = [], []
    for i in range(count):
        angle = 2 * math.pi * (i + rng.uniform(-.19, .19)) / count
        radius = rng.uniform(35, 56)
        x, y = radius * math.cos(angle), width * radius * math.sin(angle)
        foot.append(u.Vector(x, y, -4))
        top.append(u.Vector(x * .79 + 3, y * .79 - 2, height * (.80 + x * .007 + rng.uniform(-.09, .09))))
    crown = u.Vector(5, -1, height * 1.22)
    vertices, indices, colors, uv, normals = [], [], [], [], []
    def triangle(a, b, c, pigment):
        norm = (b - a).cross(c - a).normal()
        index = len(vertices)
        for point in (a, b, c):
            vertices.append(point)
            normals.append(norm)
            colors.append(u.LinearColor(*pigment, 1))
            uv.append(u.Vector2D((point.x + .35 * point.z) * .01, (point.y + .5 * point.z) * .01))
        indices.extend((index, index + 2, index + 1))
    tone = rng.uniform(.15, .87)
    for i in range(count):
        j = (i + 1) % count
        flank = (.79, rng.uniform(.28, .84), tone)
        triangle(foot[i], foot[j], top[j], flank)
        triangle(foot[i], top[j], top[i], flank)
        triangle(top[i], top[j], crown, (.28, rng.uniform(.09, .43), tone))
    mesh = u.AcHoltburgPreviewLibrary.create_prop_mesh(vertices, indices, colors, uv, normals, material,
                                                       PACKAGE + "/SM_ObsidianFlake_" + str(slot))
    if not mesh:
        raise RuntimeError("Could not bake vent flake " + str(slot))
    return mesh


def landmarks():
    from import_obsidian_plains import check, save
    grade, material = atmosphere(), chip_material()
    for mat in (grade, material):
        check(mat)
        save(mat)
    for slot in range(7):
        save(fragment(slot, material))
