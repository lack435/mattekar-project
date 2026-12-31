"""Import the interlocking desert pavement set. Run with editor Python outside PIE."""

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
from material_graph_edit import batch, clear_expressions, quiet, require_no_play_session, surface_node

ROOT = "/Game/Mattekar/Rendition/WorldArt/DesertPavement"
SOURCE = TOOLS.parent / "SourceArt" / ROOT[6:]
assets = u.EditorAssetLibrary
lib = u.AcHoltburgPreviewLibrary


def texture(tools, channel):
    name = "T_DesertPavement_" + channel
    task = u.AssetImportTask()
    task.filename = str(SOURCE / (name + ".png"))
    task.destination_path = ROOT
    task.replace_existing = True
    task.automated = True
    task.factory = u.TextureFactory()
    tools.import_asset_tasks([task])
    tex = u.load_asset(ROOT + "/" + name)
    tex.set_editor_property("srgb", channel == "Pigment")
    tex.set_editor_property("compression_settings", u.TextureCompressionSettings.TC_DEFAULT)
    tex.set_editor_property("mip_gen_settings", u.TextureMipGenSettings.TMGS_FROM_TEXTURE_GROUP)
    tex.set_editor_property("never_stream", False)
    if channel == "Pigment":
        tex.set_editor_property("do_scale_mips_for_alpha_coverage", True)
        tex.set_editor_property("alpha_coverage_thresholds", u.Vector4(0, 0, 0, 0.47))
    save(tex)
    return tex


def finish(tools, maps):
    name = "M_DesertPavement"
    mat = (
        assets.load_asset(ROOT + "/" + name)
        if assets.does_asset_exist(ROOT + "/" + name)
        else tools.create_asset(name, ROOT, u.Material, u.MaterialFactoryNew())
    )
    edit = u.MaterialEditingLibrary
    with batch(mat) as build:
        clear_expressions(mat)
        quiet(mat, "two_sided", False)
        quiet(mat, "tangent_space_normal", False)
        quiet(mat, "used_with_instanced_static_meshes", True)
        quiet(mat, "blend_mode", u.BlendMode.BLEND_MASKED)
        quiet(mat, "opacity_mask_clip_value", 0.47)

        def node(t):
            return edit.create_material_expression(mat, t)

        def sample(name, linear):
            tex = maps[name]
            obj = node(u.MaterialExpressionTextureSample)
            obj.set_editor_property("texture", tex)
            obj.set_editor_property(
                "sampler_type",
                u.MaterialSamplerType.SAMPLERTYPE_LINEAR_COLOR
                if linear
                else u.MaterialSamplerType.SAMPLERTYPE_COLOR,
            )
            return obj

        albedo = sample("Pigment", False)
        normal = sample("Facet", True)
        shelter = sample("Cavity", True)
        pins = dict(
            Place=node(u.MaterialExpressionWorldPosition),
            Slope=node(u.MaterialExpressionVertexNormalWS),
            Rock=albedo,
            Height=(normal, "A"),
            Cavity=(shelter, "R"),
            UV=node(u.MaterialExpressionTextureCoordinate),
            Facet=normal,
            Tint=node(u.MaterialExpressionVertexColor),
            Range=node(u.MaterialExpressionPixelDepth),
        )
        ports = surface_node(
            mat,
            (TOOLS / "desert_pavement.hlsl").read_text(encoding="ascii"),
            pins,
            (("Pigment", 3), ("Normal", 3), ("Gloss", 1)),
        )
        assert edit.connect_material_property(albedo, "A", u.MaterialProperty.MP_OPACITY_MASK)
        for name, prop in [("Pigment", "BASE_COLOR"), ("Normal", "NORMAL"), ("Gloss", "ROUGHNESS")]:
            assert edit.connect_material_property(
                ports[name], "", getattr(u.MaterialProperty, "MP_" + prop)
            )
    if build.errors:
        raise RuntimeError(str(build.errors))
    material_weather_intent.exterior(mat, authored_roof_weather.STONE)
    save(mat)
    return mat


def build():
    require_no_play_session("Import desert pavement")
    tools = u.AssetToolsHelpers.get_asset_tools()
    record = json.loads((SOURCE / "pavement.provenance.json").read_bytes())
    channels = ("Pigment", "Facet", "Cavity")
    expected = {f"SM_DesertPavement_{i:02d}_LOD{k}.json" for i in range(16) for k in range(3)}
    expected.update(f"T_DesertPavement_{channel}.png" for channel in channels)
    if record["payloads"].keys() != expected:
        raise ValueError("Incomplete desert pavement")
    for name, digest in record["payloads"].items():
        if hashlib.sha256((SOURCE / name).read_bytes()).hexdigest() != digest:
            raise ValueError(name)
    maps = {c: texture(tools, c) for c in channels}
    mat = finish(tools, maps)
    for i in range(16):
        install_mesh(ROOT, SOURCE, f"SM_DesertPavement_{i:02d}", mat, (375, 875))
    print("PAVEMENT SHADERS", lib.verify_material_shader_maps(mat))


if __name__ == "__main__":
    build()
