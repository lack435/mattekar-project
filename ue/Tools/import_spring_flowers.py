"""Import the approved art-lab ground cards. Run through editor Python outside PIE."""
import hashlib
import json
from pathlib import Path
import sys

import unreal as ue

sys.path.insert(0, str(Path(__file__).resolve().parent))
import section_preserving_lods

BASE = "/Game/Mattekar/Rendition/Biome/P2"
SOURCE = Path(__file__).resolve().parents[1] / "SourceArt" / BASE[6:] / "Spring"
ASSETS = ue.EditorAssetLibrary
EDIT = ue.MaterialEditingLibrary
PROP = ue.MaterialProperty
LIB = ue.AcHoltburgPreviewLibrary


def save(asset):
    if not ASSETS.save_loaded_asset(asset, only_if_is_dirty=False):
        raise RuntimeError("Could not save " + asset.get_path_name())


def flower_surface(material):
    """Retain the generated weather, grass motion and contact paths under the card finish."""
    def node(kind, y):
        return EDIT.create_material_expression(material, getattr(ue, "MaterialExpression" + kind), 2100, y)

    uv = node("TextureCoordinate", 0)
    tint = node("VertexColor", 120)
    depth = node("PixelDepth", 240)
    # Let scattered heads colour the upper leaves as the heads become subpixel.
    # Keep yellow off the stems, where it otherwise merges into bright stripes.
    for index, (prop, body) in enumerate([
        (PROP.MP_BASE_COLOR, """
float t = smoothstep(1150.,2230.,Depth);
float reach = Tint.b < .04 ? .46 : .77;
float3 ground = lerp(Surface.rgb,Tint.rgb,reach*t*smoothstep(.27,.87,Weight)*(1-Head));
float gain = Tint.b > .5 ? 1.28 : (Tint.b > .3 ? 1.43 : 1.04);
return ground*gain;"""),
        (PROP.MP_SUBSURFACE_COLOR, "return Surface.rgb*.105;"),
        (PROP.MP_ROUGHNESS, "return Cup ? Surface*.39 : Surface;"),
        (PROP.MP_SPECULAR, "return Cup ? min(Surface*2.,.37) : Surface;"),
    ]):
        source = EDIT.get_material_property_input_node(material, prop)
        output = EDIT.get_material_property_input_node_output_name(material, prop)
        finish = node("Custom", 500 + index * 260)
        finish.set_editor_property("description", "Spring flower " + str(prop))
        types = ue.CustomMaterialOutputType
        finish.set_editor_property("output_type", types.CMOT_FLOAT3 if index < 2 else types.CMOT_FLOAT1)
        bindings = [("Tex", uv, ""), ("Surface", source, output)]
        if prop == PROP.MP_BASE_COLOR:
            bindings.extend([("Tint", tint, ""), ("Weight", tint, "A"), ("Depth", depth, "")])
        pins = []
        for name, _, _ in bindings:
            pin = ue.CustomInput()
            pin.set_editor_property("input_name", name)
            pins.append(pin)
        finish.set_editor_property("inputs", pins)
        finish.set_editor_property("code", """
float Head = step(.75,Tex.y);
bool Cup = Head>0 && Tex.x<.25;
""" + body)
        for name, src, pin in bindings:
            if not src or not EDIT.connect_material_expressions(src, pin, finish, name):
                raise RuntimeError("Missing " + name + " on " + str(prop))
        if not EDIT.connect_material_property(finish, "", prop):
            raise RuntimeError(str(prop))
    EDIT.recompile_material(material)
    save(material)


def build_ground(path, material):
    data = json.loads(path.read_bytes())
    triangles = data["triangles"]
    if not 0 < len(triangles) <= 440:
        raise ValueError("Exceeds a fine-grass slot: " + path.name)
    mesh = LIB.create_prop_mesh(
        [ue.Vector(100*x, -100*y, 100*z) for x, y, z in data["vertices"]],
        [i for triangle in triangles for i in triangle],
        [ue.LinearColor(*rgba) for rgba in data["colors"]],
        [ue.Vector2D(*uv) for uv in data["uvs"]],
        [ue.Vector(x, -y, z) for x, y, z in data["normals"]],
        material, BASE + "/Spring/SM_" + path.stem)
    if not mesh:
        raise RuntimeError(path.name)
    section_preserving_lods.build(mesh, [(1., 1.), (.50, .024), (.19, .012), (.10, .006)])
    save(mesh)
    ue.log("SPRING_GROUND " + path.stem + " " + str([mesh.get_num_triangles(i) for i in range(4)]))


def main():
    if ue.get_editor_subsystem(ue.UnrealEditorSubsystem).get_game_world():
        raise RuntimeError("Stop PIE before building Spring cards")
    payloads = json.loads((SOURCE / "flowers.provenance.json").read_bytes())["payloads"]
    if "T_SpringFlowers.tga" not in payloads or len(payloads) != 14:
        raise ValueError("Expected 13 ground variants and their atlas")
    for name, digest in payloads.items():
        if hashlib.sha256((SOURCE / name).read_bytes()).hexdigest() != digest:
            raise ValueError("Promoted payload changed: " + name)
    task = ue.AssetImportTask()
    for key, value in dict(filename=str(SOURCE / "T_SpringFlowers.tga"), destination_path=BASE,
                           automated=True, replace_existing=True, save=True).items():
        task.set_editor_property(key, value)
    ue.AssetToolsHelpers.get_asset_tools().import_asset_tasks([task])
    atlas = ue.load_asset(BASE + "/T_SpringFlowers")
    atlas.set_editor_property("mip_gen_settings", ue.TextureMipGenSettings.TMGS_FROM_TEXTURE_GROUP)
    atlas.set_editor_property("never_stream", False)
    atlas.set_editor_property("do_scale_mips_for_alpha_coverage", True)
    atlas.set_editor_property("alpha_coverage_thresholds", ue.Vector4(0.0, 0.0, 0.0, 0.3333))
    save(atlas)
    material = ue.AcSurfaceMaterialGeneratorLibrary.build_spring_flowers(atlas)
    if not material:
        raise RuntimeError("Failed to build the masked foliage variant")
    flower_surface(material)
    for name in payloads:
        if name.endswith(".json"):
            build_ground(SOURCE / name, material)
    ue.log("SPRING_GROUND PASS " + str(LIB.verify_material_shader_maps(material)))


if __name__ == "__main__":
    main()
