"""Promote the warm stone flights from the fitted-stairs art-lab bake with PIE stopped."""

import json
import sys
import unreal as u
from pathlib import Path

base = Path(u.Paths.convert_relative_path_to_full(u.Paths.project_dir())).parent
sys.path.insert(0, str(base / "ue/Tools"))
import authored_prop_materials as ap
import authored_roof_weather as weather
import lod_audit_dump

root = "/Game/Mattekar/Rendition/WorldArt/CragstoneStructures/FittedStairs/"
d = base / "out/stairs/game"
mel = u.MaterialEditingLibrary
lib = u.AcHoltburgPreviewLibrary
assets = u.EditorAssetLibrary
editor = u.get_editor_subsystem(u.StaticMeshEditorSubsystem)


def maps():
    old = ap.ROOT
    ap.ROOT = root
    try:
        ts = {}
        for label, comp in [
            ("Stone", "TC_BC7"),
            ("Breaks", "TC_NORMALMAP"),
            ("Detail", "TC_BC7"),
        ]:
            tex = ap.import_texture(
                d / (label + ".png"),
                "T_" + label,
                label != "Stone",
                getattr(u.TextureCompressionSettings, comp),
            )
            tex.set_editor_property(
                "compression_settings", getattr(u.TextureCompressionSettings, comp)
            )
            if label == "Breaks":
                tex.set_editor_property("flip_green_channel", True)
            assets.save_loaded_asset(tex)
            ts[label] = tex
        return ts
    finally:
        ap.ROOT = old


def finish(ts):
    mat = u.new_object(u.Material)
    mat.set_editor_property("used_with_instanced_static_meshes", True)

    def node(name):
        return mel.create_material_expression(
            mat, getattr(u, "MaterialExpression" + name)
        )

    def connect(src, out, dest, arg):
        assert mel.connect_material_expressions(src, out, dest, arg), arg

    def tex(name, kind):
        t = node("TextureSample")
        t.set_editor_property("texture", ts[name])
        t.set_editor_property(
            "sampler_type", getattr(u.MaterialSamplerType, "SAMPLERTYPE_" + kind)
        )
        return t

    stone = tex("Stone", "COLOR")
    normal = tex("Breaks", "NORMAL")
    detail = tex("Detail", "LINEAR_COLOR")
    coord = node("TextureCoordinate")
    for k in ("u_tiling", "v_tiling"):
        coord.set_editor_property(k, 5.76)
    connect(coord, "", detail, "UVs")
    vertex = node("VertexColor")

    def custom(code, inputs):
        c = node("Custom")
        params = []
        for key in inputs:
            item = u.CustomInput()
            item.set_editor_property("input_name", key)
            params.append(item)
        c.set_editor_property("inputs", params)
        c.set_editor_property("output_type", u.CustomMaterialOutputType.CMOT_FLOAT3)
        c.set_editor_property("code", code)
        for k, (n, s) in inputs.items():
            connect(n, s, c, k)
        return c

    albedo = custom(
        "return Pigment*Shade*(1+saturate(3.24*Rgh-1.38)*(1.46*Grit-.878));",
        dict(
            Pigment=(stone, "RGB"),
            Rgh=(stone, "A"),
            Grit=(detail, "B"),
            Shade=(vertex, "R"),
        ),
    )
    tangent = custom(
        "return normalize(Nrm+(Fine-float3(.5,.5,.607))*float3(2,-2,2)*saturate(3.24*Rgh-1.38));",
        dict(Nrm=(normal, "RGB"), Fine=(detail, "RGB"), Rgh=(stone, "A")),
    )
    for obj, pout, slot in [
        (tangent, "", "NORMAL"),
        (albedo, "", "BASE_COLOR"),
        (stone, "A", "ROUGHNESS"),
    ]:
        assert mel.connect_material_property(
            obj, pout, getattr(u.MaterialProperty, "MP_" + slot)
        )
    weather.compose_exterior(mat, dict(response=weather.STONE, allow_snow=True))
    mel.recompile_material(mat)
    out = lib.promote_holtburg_material(mat, root + "M_Quarry")
    assert out
    assets.save_loaded_asset(out)
    return out


def stepmesh(part, i, g, mat):
    path = root + ("SM_" + part if i == 0 else "Temp/" + part + "_" + str(i))
    mesh = lib.create_prop_mesh(
        # Rotate the study into the setup's local frame. The top contact
        # edge of the native flight is at Y = +337.5 cm.
        [u.Vector(-x, -y, z) for x, y, z in g["vertices"]],
        list(range(len(g["vertices"]))),
        [u.LinearColor(v, v, v, 1) for v in g["shade"]],
        [u.Vector2D(*v) for v in g["uv"]],
        [u.Vector(-x, -y, z) for x, y, z in g["normals"]],
        mat,
        path,
        vertex_color_encoding=u.AcPreviewVertexColorEncoding.AUTHORED,
    )
    assert mesh, path
    return mesh


def build(meshes_only=False):
    assert not u.get_editor_subsystem(u.UnrealEditorSubsystem).get_game_world()
    warm = u.load_asset(root + "M_Quarry") if meshes_only else finish(maps())
    assert warm
    for kind, lods in json.loads((d / "sections.json").read_text()).items():
        mesh = stepmesh(kind, 0, lods[0], warm)
        for i in range(1, 4):
            src = stepmesh(kind, i, lods[i], warm)
            assert editor.set_lod_from_static_mesh(mesh, i, src, 0, True) == i
        # The second switch also removes the buried undersides of the individual
        # flags. Keep the full surface measurement, including those faces.
        screens = {
            "Full": [1, 0.19, 0.0315, 0.025],
            "Run": [1, 0.181, 0.032, 0.0255],
            "End": [1, 0.055, 0.0112, 0.0089],
        }[kind]
        assert editor.set_lod_screen_sizes(mesh, screens)
        # Outdoor flights need a CPU copy for the winter layer to find each tread.
        if kind != "End":
            mesh.set_editor_property("allow_cpu_access", True)
        assert assets.save_loaded_asset(mesh, only_if_is_dirty=False)
    assets.delete_directory(root + "Temp")
    lod_audit_dump.dump(root, d / "lod")
    print("STAIRS_READY")


build("--meshes-only" in sys.argv[1:])
