import unreal as u, json, os, sys
from pathlib import Path

base = Path(u.Paths.convert_relative_path_to_full(u.Paths.project_dir())).parent
sys.path.insert(0, str(base / "ue/Tools"))
import authored_prop_materials as ap, section_preserving_lods, lod_audit_dump

root = "/Game/Mattekar/Rendition/Holtburg/Fixtures/Props/Bookcase4174/"
kit = base / "out/books/kit"
assets = u.EditorAssetLibrary
lib = u.AcHoltburgPreviewLibrary
assert not u.get_editor_subsystem(u.UnrealEditorSubsystem).get_game_world()


def finish(oak):
    label = "Hewn" if oak else "Binding"
    prefix = "frame-" if oak else "binding-"
    old = ap.ROOT
    ap.ROOT = root
    try:
        maps = {}
        for ch in ["base", "normal", "mr"]:
            name = "T_" + label + "_" + ch
            tex = ap.import_texture(
                kit / (prefix + ch + ".png"),
                name,
                ch != "base",
                u.TextureCompressionSettings.TC_BC7,
            )
            if ch == "normal":
                tex.set_editor_property(
                    "compression_settings", u.TextureCompressionSettings.TC_NORMALMAP
                )
                tex.set_editor_property("flip_green_channel", True)
            if ch == "base":
                tex.set_editor_property(
                    "compression_settings", u.TextureCompressionSettings.TC_BC7
                )
            if ch == "mr":
                tex.set_editor_property(
                    "compression_settings", u.TextureCompressionSettings.TC_DEFAULT
                )
            assets.save_loaded_asset(tex)
            maps[ch] = tex
        if oak:
            mel = u.MaterialEditingLibrary
            m = ap.baked_material(maps, specular=0.28)
            src = next(
                node
                for node in mel.get_material_expressions(m)
                if isinstance(node, u.MaterialExpressionTextureSample)
                and node.texture == maps["base"]
            )
            vertex = mel.create_material_expression(m, u.MaterialExpressionVertexColor)
            tint = mel.create_material_expression(m, u.MaterialExpressionMultiply)
            assert mel.connect_material_expressions(src, "RGB", tint, "A")
            assert mel.connect_material_expressions(vertex, "", tint, "B")
            assert mel.connect_material_property(
                tint, "", u.MaterialProperty.MP_BASE_COLOR
            )
            m = ap.weather_intent(m, "oak", "oak")
        else:
            m = ap.weather_intent(ap.baked_material(maps), "store", "shelf-leather")
        path = root + "M_" + label
        if assets.does_asset_exist(path):
            u.load_asset(path)
        saved = lib.promote_holtburg_material(m, path)
        assert saved, path
        assets.save_loaded_asset(saved)
        return saved
    finally:
        ap.ROOT = old


def build():
    frame = finish(True)
    binding = finish(False)
    for variant in range(4):
        pieces = json.loads((kit / f"case-{variant}.json").read_text())
        assert set(pieces) == {"0", "1", "2", "3", "Frame"}
        for k, g in pieces.items():
            name = root + f"SM_Handmade_{variant}_" + k
            mat = frame if k == "Frame" else binding
            if assets.does_asset_exist(name):
                u.load_asset(name)
            mesh = lib.create_prop_mesh(
                [u.Vector(*v) for v in g["vertices"]],
                g["triangles"],
                [u.LinearColor(*v) for v in g["colors"]],
                [u.Vector2D(*v) for v in g["uvs"]],
                [u.Vector(*v) for v in g["normals"]],
                mat,
                name,
                vertex_color_encoding=u.AcPreviewVertexColorEncoding.AUTHORED,
            )
            assert mesh, name
            section_preserving_lods.build(
                mesh,
                [
                    (1, 1),
                    (0.60, 0.28),
                    (0.32, 0.105),
                    (0.24 if k == "Frame" else 0.16, 0.044),
                ],
            )
            section_preserving_lods.save_refit(mesh)
            print(name, mesh.get_num_lods())
    lod_audit_dump.dump(root, kit / "lod")
    print("BOUND_OK")


def build_toppled(binding=None):
    toppled_path = kit / "toppled-cases.json"
    if not toppled_path.exists():
        return
    if binding is None:
        binding = u.load_asset(root + "M_Binding")
    assert binding, root + "M_Binding"
    pieces = json.loads(toppled_path.read_text())
    for k, g in pieces.items():
        name = root + f"SM_Handmade_{k}"
        if assets.does_asset_exist(name):
            u.load_asset(name)
        mesh = lib.create_prop_mesh(
            [u.Vector(*v) for v in g["vertices"]],
            g["triangles"],
            [u.LinearColor(*v) for v in g["colors"]],
            [u.Vector2D(*v) for v in g["uvs"]],
            [u.Vector(*v) for v in g["normals"]],
            binding,
            name,
            vertex_color_encoding=u.AcPreviewVertexColorEncoding.AUTHORED,
        )
        assert mesh, name
        section_preserving_lods.build(
            mesh,
            [
                (1, 1),
                (0.60, 0.28),
                (0.32, 0.105),
                (0.16, 0.044),
            ],
        )
        section_preserving_lods.save_refit(mesh)
        print(name, mesh.get_num_lods())
    lod_audit_dump.dump(root, kit / "lod")
    print("TOPPLED_OK")


if os.environ.get("MATTEKAR_TOPPLED_ONLY") == "1":
    build_toppled()
else:
    build()
    build_toppled()
