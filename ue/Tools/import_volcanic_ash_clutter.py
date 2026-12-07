"""Import the 6-mesh low-profile volcanic ash ground-clutter kit and its shared basalt/scoria material."""
import json
from pathlib import Path
import sys

import unreal as u

TOOLS_DIR = Path(__file__).resolve().parent
if str(TOOLS_DIR) not in sys.path:
    sys.path.insert(0, str(TOOLS_DIR))

import authored_roof_weather
from material_graph_edit import clear_expressions, require_no_play_session
import material_weather_intent

REPO_ROOT = TOOLS_DIR.parents[1]
SOURCE_DIR = REPO_ROOT / "ue/SourceArt/Mattekar/Rendition/WorldArt/VolcanicAshClutter"
DEST = "/Game/Mattekar/Rendition/WorldArt/VolcanicAshClutter"

MESH_MAP = (
    ("volcanic-ash-scree-0", "SM_VolcanicAshScree0"),
    ("volcanic-ash-scree-1", "SM_VolcanicAshScree1"),
    ("volcanic-ash-scoria-0", "SM_VolcanicAshScoria0"),
    ("volcanic-ash-scoria-1", "SM_VolcanicAshScoria1"),
    ("volcanic-ash-crust-0", "SM_VolcanicAshCrust0"),
    ("volcanic-ash-crust-1", "SM_VolcanicAshCrust1"),
)

EDIT = u.MaterialEditingLibrary
ASSETS = u.EditorAssetLibrary
TOOLS = u.AssetToolsHelpers.get_asset_tools()


def _save(asset):
    if not asset or not ASSETS.save_loaded_asset(asset, only_if_is_dirty=False):
        raise RuntimeError(f"Failed to save asset: {asset}")
    return asset


def _import_texture(filename: str, asset_name: str, role: str):
    task = u.AssetImportTask()
    task.filename = str(SOURCE_DIR / filename)
    task.destination_path = DEST
    task.destination_name = asset_name
    task.automated = True
    task.replace_existing = True
    task.save = False
    task.factory = u.TextureFactory()
    TOOLS.import_asset_tasks([task])
    tex = u.load_asset(f"{DEST}/{asset_name}")
    if not tex:
        raise RuntimeError(f"Texture import failed: {filename}")
    tex.set_editor_property("srgb", role == "basecolor")
    tex.set_editor_property(
        "compression_settings",
        u.TextureCompressionSettings.TC_NORMALMAP if role == "normal"
        else u.TextureCompressionSettings.TC_DEFAULT if role == "basecolor"
        else u.TextureCompressionSettings.TC_MASKS,
    )
    tex.set_editor_property("address_x", u.TextureAddress.TA_WRAP)
    tex.set_editor_property("address_y", u.TextureAddress.TA_WRAP)
    return _save(tex)


def _build_material(base_tex, normal_tex, surface_tex):
    mat_path = f"{DEST}/M_VolcanicAshClutter"
    mat = u.load_asset(mat_path) if ASSETS.does_asset_exist(mat_path) else None
    if mat is None:
        mat = TOOLS.create_asset("M_VolcanicAshClutter", DEST, u.Material, u.MaterialFactoryNew())
    for prop in (
        u.MaterialProperty.MP_BASE_COLOR,
        u.MaterialProperty.MP_NORMAL,
        u.MaterialProperty.MP_ROUGHNESS,
        u.MaterialProperty.MP_SPECULAR,
        u.MaterialProperty.MP_AMBIENT_OCCLUSION,
    ):
        EDIT.disconnect_material_property(mat, prop)
    clear_expressions(mat)

    def _tex_param(name, tex, sampler_type, y_pos):
        node = EDIT.create_material_expression(mat, u.MaterialExpressionTextureSampleParameter2D, -520, y_pos)
        node.set_editor_property("parameter_name", name)
        node.set_editor_property("texture", tex)
        node.set_editor_property("sampler_type", sampler_type)
        return node

    base_sample = _tex_param("BasaltBaseColor", base_tex, u.MaterialSamplerType.SAMPLERTYPE_COLOR, -320)
    normal_sample = _tex_param("BasaltNormal", normal_tex, u.MaterialSamplerType.SAMPLERTYPE_NORMAL, -80)
    surface_sample = _tex_param("BasaltSurface", surface_tex, u.MaterialSamplerType.SAMPLERTYPE_MASKS, 160)

    vcol = EDIT.create_material_expression(mat, u.MaterialExpressionVertexColor, -520, 400)
    inst_rand = EDIT.create_material_expression(mat, u.MaterialExpressionPerInstanceRandom, -520, 560)

    def _custom(desc, sources, code, out_type, x_pos, y_pos):
        node = EDIT.create_material_expression(mat, u.MaterialExpressionCustom, x_pos, y_pos)
        node.set_editor_property("description", desc)
        node.set_editor_property("output_type", out_type)
        inputs = []
        for key in sources:
            entry = u.CustomInput()
            entry.set_editor_property("input_name", key)
            inputs.append(entry)
        node.set_editor_property("inputs", inputs)
        node.set_editor_property("code", code)
        for key, (src, pin) in sources.items():
            if not EDIT.connect_material_expressions(src, pin, node, key):
                raise RuntimeError(f"Failed to wire {desc}: {key}")
        return node

    color_node = _custom(
        "Volcanic ash clutter basalt/scoria albedo and ash collar",
        {
            "Rock": (base_sample, "RGB"),
            "Surf": (surface_sample, "RGB"),
            "VCol": (vcol, ""),
            "Rand": (inst_rand, ""),
        },
        """
// Lift dark sRGB basalt map into weathered charcoal-grey basalt + rusty scoria contrast.
float3 BasaltBase = lerp(float3(0.038, 0.037, 0.040), float3(0.145, 0.142, 0.148), saturate(Rock * 3.6));
float3 ScoriaTint = float3(0.115, 0.056, 0.038);
float3 Basalt = lerp(BasaltBase, lerp(BasaltBase * 0.85, ScoriaTint, 0.58), saturate(VCol.g));
// Blend lower collar smoothly into the dusty tephra ash value so buried edges vanish into slopes.
float3 AshDust = float3(0.122, 0.120, 0.125);
float3 Body = lerp(Basalt, AshDust, saturate(VCol.r));
float Vary = lerp(0.84, 1.16, Rand);
float Ao = lerp(0.62, 1.0, saturate(VCol.b * Surf.b));
return Body * Vary * Ao;
""",
        u.CustomMaterialOutputType.CMOT_FLOAT3,
        -180,
        -240,
    )

    rough_node = _custom(
        "Volcanic ash clutter roughness",
        {"Surf": (surface_sample, "RGB"), "VCol": (vcol, "")},
        "return clamp(lerp(Surf.r, 0.96, saturate(VCol.r)), 0.72, 0.98);",
        u.CustomMaterialOutputType.CMOT_FLOAT1,
        -180,
        120,
    )

    spec_node = EDIT.create_material_expression(mat, u.MaterialExpressionConstant, -180, 260)
    spec_node.set_editor_property("r", 0.22)

    EDIT.connect_material_property(color_node, "", u.MaterialProperty.MP_BASE_COLOR)
    EDIT.connect_material_property(normal_sample, "RGB", u.MaterialProperty.MP_NORMAL)
    EDIT.connect_material_property(rough_node, "", u.MaterialProperty.MP_ROUGHNESS)
    EDIT.connect_material_property(spec_node, "", u.MaterialProperty.MP_SPECULAR)

    mat.set_editor_property("used_with_instanced_static_meshes", True)
    mat.set_editor_property("used_with_static_mesh", True)
    material_weather_intent.exterior(mat, authored_roof_weather.STONE)
    if errors := u.AcHoltburgPreviewLibrary.verify_material_shader_maps(mat):
        raise RuntimeError(f"M_VolcanicAshClutter shader error: {errors}")
    return _save(mat)


def _import_mesh(slug: str, asset_name: str, material):
    data = json.loads((SOURCE_DIR / f"{slug}.mesh.json").read_text(encoding="ascii"))
    # Convert right-handed Blender metres -> left-handed UE centimetres.
    # Negating Y mirrors handedness into UE's left-handed FMeshDescription; keep triangle order
    # (tri[0], tri[1], tri[2]) so outward top faces remain front-facing with +Z normals.
    verts = [u.Vector(v[0] * 100.0, -v[1] * 100.0, v[2] * 100.0) for v in data["vertices"]]
    tris = [idx for tri in data["triangles"] for idx in (tri[0], tri[1], tri[2])]
    colors = [u.LinearColor(c[0], c[1], c[2], c[3]) for c in data["colors"]]
    uvs = [u.Vector2D(uv[0], uv[1]) for uv in data["uvs"]]

    level = u.AcPreviewMeshLod()
    level.set_editor_property("vertices", verts)
    level.set_editor_property("triangles", tris)
    level.set_editor_property("colors", colors)
    level.set_editor_property("u_vs", uvs)
    level.set_editor_property("screen_size", 1.0)
    source = u.AcHoltburgPreviewLibrary.create_preview_mesh_lods([level], material)
    if not source:
        raise RuntimeError(f"Failed to build preview mesh for {slug}")

    mesh_path = f"{DEST}/{asset_name}"
    mesh = u.load_asset(mesh_path) if ASSETS.does_asset_exist(mesh_path) else None
    if mesh is None:
        mesh = TOOLS.create_asset(asset_name, DEST, u.StaticMesh, None)
    mesh.set_editor_property("static_materials", source.get_editor_property("static_materials"))
    editor = u.get_editor_subsystem(u.StaticMeshEditorSubsystem)
    if editor.set_lod_from_static_mesh(mesh, 0, source, 0, True) != 0:
        raise RuntimeError(f"Could not copy LOD 0 for {asset_name}")
    settings = editor.get_lod_build_settings(mesh, 0)
    settings.recompute_normals = True
    settings.recompute_tangents = True
    editor.set_lod_build_settings(mesh, 0, settings)
    editor.remove_collisions(mesh)
    _save(mesh)
    u.log(f"[volcanic-ash-clutter] saved {asset_name}: {mesh.get_num_triangles(0)} tris, bounds={mesh.get_bounds()}")
    return mesh


def main():
    require_no_play_session("Importing volcanic ash clutter kit")
    base_tex = _import_texture("volcanic-basalt-basecolor.png", "T_VolcanicBasaltBaseColor", "basecolor")
    normal_tex = _import_texture("volcanic-basalt-normal.png", "T_VolcanicBasaltNormal", "normal")
    surface_tex = _import_texture("volcanic-basalt-surface.png", "T_VolcanicBasaltSurface", "surface")
    mat = _build_material(base_tex, normal_tex, surface_tex)
    for slug, asset_name in MESH_MAP:
        _import_mesh(slug, asset_name, mat)
    u.log("VOLCANIC_ASH_CLUTTER_IMPORT_OK")


if __name__ == "__main__":
    main()
