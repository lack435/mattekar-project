"""Import the baked library kit produced by library-cases-v1."""

import json
import sys
from pathlib import Path

import unreal as u

base = Path(u.Paths.convert_relative_path_to_full(u.Paths.project_dir())).parent
sys.path.insert(0, str(base / "ue/Tools"))
import authored_prop_materials as ap
import lod_audit_dump
import section_preserving_lods

shared = "/Game/Mattekar/Rendition/Holtburg/Fixtures/Props/Bookcase4174/"
root = "/Game/Mattekar/Rendition/Holtburg/Fixtures/Props/LibraryCases/"
kit = base / "out/library-production"
assets = u.EditorAssetLibrary
lib = u.AcHoltburgPreviewLibrary
assert not u.get_editor_subsystem(u.UnrealEditorSubsystem).get_game_world()


def finish():
    label = "LibraryTrim"
    prefix = "plate-"
    old = ap.ROOT
    ap.ROOT = root
    try:
        maps = {}
        compression = u.TextureCompressionSettings
        for ch, setting in [
            ("base", compression.TC_BC7),
            ("normal", compression.TC_NORMALMAP),
            ("mr", compression.TC_DEFAULT),
        ]:
            name = "T_" + label + "_" + ch
            tex = ap.import_texture(
                kit / (prefix + ch + ".png"),
                name,
                ch != "base",
                setting,
            )
            if ch == "normal":
                tex.set_editor_property("flip_green_channel", True)
            if ch == "base":
                tex.set_editor_property("compression_settings", setting)
            assets.save_loaded_asset(tex)
            maps[ch] = tex
        material = ap.weather_intent(ap.baked_material(maps), "oak", "oak")
        path = root + "M_" + label
        if assets.does_asset_exist(path):
            u.load_asset(path)
        saved = lib.promote_holtburg_material(material, path)
        assert saved, path
        assets.save_loaded_asset(saved)
        return saved
    finally:
        ap.ROOT = old


def combine(rows):
    # Share a single binding draw and distance switch across the three bays.
    contents = dict(vertices=[], normals=[], triangles=[], uvs=[], colors=[])
    for row in rows:
        offset = len(contents["vertices"])
        for key, values in row.items():
            contents[key].extend(
                [i + offset for i in values] if key == "triangles" else values
            )
    return contents


def configure_distance_field(mesh):
    # One field per case. Overlapping fields on trim and books make software
    # tracing expensive in libraries. All parts still cast triangle shadows.
    if not mesh.get_name().endswith("_Hewn"):
        editor = u.get_editor_subsystem(u.StaticMeshEditorSubsystem)
        settings = editor.get_lod_build_settings(mesh, 0)
        settings.distance_field_resolution_scale = 0.0
        editor.set_lod_build_settings(mesh, 0, settings)


def install(name, g, mat, levels):
    assert mat, name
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
    section_preserving_lods.build(mesh, levels)
    configure_distance_field(mesh)
    section_preserving_lods.save_refit(mesh)
    print(name, [mesh.get_num_triangles(i) for i in range(mesh.get_num_lods())])


def build():
    trim = finish()
    materials = {"Trim": trim, "Stone": trim, "Hewn": u.load_asset(shared + "M_Hewn")}
    binding = u.load_asset(shared + "M_Binding")
    for slug, design in [("096C", "History"), ("1205", "Wave")]:
        prefix = root + "SM_Library_" + design + "_"
        frame = json.loads((kit / f"frame{slug}.json").read_bytes())
        for key, geometry in frame.items():
            install(
                prefix + key,
                geometry,
                materials[key],
                [(1, 1), (0.53, 0.23), (0.27, 0.092), (0.135, 0.038)],
            )
        for index in range(5):
            suffix = f"-{index}" if index else ""
            rows = json.loads((kit / f"stock{slug}{suffix}.json").read_bytes())
            install(
                prefix + str(index),
                combine(rows),
                binding,
                [(1, 1), (0.48, 0.23), (0.23, 0.092), (0.12, 0.038)],
            )
    lod_audit_dump.dump(root, kit / "lod")
    print("LIBRARY_IMPORT_OK")


build()
