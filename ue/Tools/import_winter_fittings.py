"""Import the MIT Winter host fittings and their shared finish, with PIE stopped."""
import hashlib
import json
from pathlib import Path
import sys

import unreal as u

sys.path.insert(0, str(Path(__file__).resolve().parent))
import authored_roof_weather
from import_cottage_props import set_reduced_lods
from import_shared_town_art import save_material
from material_graph_edit import batch, require_no_play_session
import material_weather_intent
import measured_lod_switches
import precision_field
from surface_weather_graph import build_dissolve_dither
from seasonal_vegetation_material import instance_position
from volcanic_conifer_material import custom
from winter_cap_graph import compose_winter_cap

SOURCE = Path(__file__).resolve().parents[1] / "SourceArt/Mattekar/Rendition/WinterHosts"
DEST = "/Game/Mattekar/Rendition/Holtburg/Fixtures/Winter/"
TOWN = "/Game/Mattekar/Rendition/Holtburg/Fixtures/TownDressing/"


def import_maps():
    source = SOURCE / "Finish"
    files = checked_files(source)
    textures = {}
    for role, compression in (
            ("Dye", u.TextureCompressionSettings.TC_DEFAULT),
            ("Normal", u.TextureCompressionSettings.TC_NORMALMAP),
            ("Masks", u.TextureCompressionSettings.TC_MASKS)):
        filename = "Winter" + role + ".png"
        task = u.AssetImportTask()
        task.filename = str(source / filename)
        if filename not in files:
            raise ValueError(filename)
        task.destination_path = DEST.rstrip("/")
        task.destination_name = "T_Winter" + role
        task.automated = task.replace_existing = True
        u.AssetToolsHelpers.get_asset_tools().import_asset_tasks([task])
        texture = u.load_asset(DEST + task.destination_name)
        if not texture or not task.imported_object_paths:
            raise RuntimeError("Cannot import " + filename)
        texture.set_editor_property("compression_settings", compression)
        texture.set_editor_property("srgb", role == "Dye")
        # Tiny UV islands on the needles skew the shared slot's streaming
        # estimate. Keep the three 1024 x 512 maps resident while in use.
        texture.set_editor_property("never_stream", True)
        if not u.EditorAssetLibrary.save_loaded_asset(texture, only_if_is_dirty=False):
            raise RuntimeError("Cannot save " + filename)
        textures[role] = texture
    return textures


FINISHES = ("M_WinterDetail", "M_WinterWick", "M_WinterSprigs", "M_WinterGlass")


def finish(textures, name):
    dressing = name == "M_TownDressing"
    glass = name == "M_WinterGlass"
    luminous = glass or name == "M_WinterWick"
    foliage = name == "M_WinterSprigs"
    mat = u.new_object(u.Material)
    edit = u.MaterialEditingLibrary
    prop = u.MaterialProperty

    def node(cls, x=0, y=0):
        return edit.create_material_expression(mat, cls, x, y)

    def output(expr, channel, pin=""):
        if not edit.connect_material_property(expr, pin, channel):
            raise RuntimeError(f"Cannot wire {channel}")

    def parameter(collection, name):
        expr = node(u.MaterialExpressionCollectionParameter)
        expr.set_editor_property("collection", u.load_asset(collection))
        expr.set_editor_property("parameter_name", name)
        return expr

    with batch(mat) as graph:
        mat.set_editor_property("two_sided", True)
        if foliage:
            mat.set_editor_property("shading_model", u.MaterialShadingModel.MSM_TWO_SIDED_FOLIAGE)
        color = node(u.MaterialExpressionVertexColor)
        uv = node(u.MaterialExpressionTextureCoordinate)
        runtime = "/Game/Mattekar/RuntimeContent/MPC_Ac"
        weather = runtime + "Weather"
        xy = node(u.MaterialExpressionTextureCoordinate)
        xy.set_editor_property("coordinate_index", 1)
        drop = node(u.MaterialExpressionTextureCoordinate)
        drop.set_editor_property("coordinate_index", 2)
        pivot = custom(mat, "Suspension point", "return float3(XY,ZT.x);",
                       [("XY", xy, ""), ("ZT", drop, "")])
        hook = instance_position(mat, pivot, True, -630, 1000)
        phase = node(u.MaterialExpressionScalarParameter)
        phase.set_editor_property("parameter_name", "DressingFade" if dressing else "WinterSwingPhase")
        phase.set_editor_property("use_custom_primitive_data", True)
        phase.set_editor_property("primitive_data_index", 0)
        if dressing:
            # Spring and Autumn use the flex range only. Slot 0 is their fade, never a pendulum phase.
            mat.set_editor_property("blend_mode", u.BlendMode.BLEND_MASKED)
            coverage = node(u.MaterialExpressionOneMinus)
            if not edit.connect_material_expressions(phase, "", coverage, ""):
                raise RuntimeError("Cannot wire dressing fade")
            output(build_dissolve_dither(mat, coverage), prop.MP_OPACITY_MASK)
        bindings = [("Hook", hook, ""), ("Swing", drop, ""),
                    ("MountPhase", phase, ""), ("PivotXY", xy, ""),
                    ("Vertex", node(u.MaterialExpressionWorldPosition), ""),
                    ("Time", node(u.MaterialExpressionTime), ""),
                    ("Wind", parameter(weather, "BiomeWind"), ""),
                    ("Reduced", parameter(weather, "BiomeReducedMotion"), "")]
        code = Path(__file__).with_name("winter_fitting_wind.hlsl").read_text(encoding="ascii")
        if luminous:
            # Supply zero for the unused flex inputs; glowing faces only swing as pendulums.
            code = ("float3 Position=0, PhaseOffset=0; float SnowWind=0;\n"
                    "float Weight = Swing.y > 0 ? 1 : 0;\n" + code)
        else:
            absolute = precision_field.add_world_position_cm(node, runtime + "World", -820, 860)
            bindings.extend([("Weight", color, "A"), ("Position", absolute, ""),
                             ("PhaseOffset", parameter(weather, "WindPhaseOffset"), ""),
                             ("SnowWind", parameter(weather, "SnowWindBlend"), "")])
        motion = custom(mat, "Festive wind", code, bindings)
        motion.set_editor_property("include_file_paths", ["/Plugin/AcBridge/Private/AcWindField.ush"])
        output(motion, prop.MP_WORLD_POSITION_OFFSET)
        if glass:
            # The court lantern has polished amber panes. Keep the soft
            # transmitted tint and dusk falloff, with a clean reflection.
            dye = color
            polish = node(u.MaterialExpressionConstant)
            polish.set_editor_property("r", .17)
            output(polish, prop.MP_ROUGHNESS)
        else:
            samples = {}
            for role, texture in textures.items():
                sample = node(u.MaterialExpressionTextureSample)
                sample.set_editor_property("texture", texture)
                samples[role] = sample
            dye = custom(mat, "Winter dye", "return Tint*Dye*1.32;",
                         [("Tint", color, ""), ("Dye", samples["Dye"], "")])
            output(samples["Normal"], prop.MP_NORMAL)
            for pin, channel in zip("RGB", (prop.MP_AMBIENT_OCCLUSION, prop.MP_ROUGHNESS, prop.MP_METALLIC)):
                output(samples["Masks"], channel, pin)
        output(dye, prop.MP_BASE_COLOR)
        if luminous:
            glow_drive = node(u.MaterialExpressionScalarParameter)
            glow_drive.set_editor_property("parameter_name", "WinterLanternGlow")
            glow_drive.set_editor_property("default_value", 0.0)
            glow_drive.set_editor_property("use_custom_primitive_data", True)
            glow_drive.set_editor_property("primitive_data_index", 1)  # UAcWinterFestiveDomain::ApplyHostedWeight
            glow = custom(mat, "Paper light", "return Dye*(8*Gain)*Dusk;",
                          [("Dye", dye, ""), ("Gain", color, "A"), ("Dusk", glow_drive, "")])
            output(glow, prop.MP_EMISSIVE_COLOR)
            material_weather_intent.exempt(mat, "emissive")
        else:
            if foliage:
                transmit = custom(mat, "Needle transmission",
                                  "return UV.y<.5 && UV.x>.5 && UV.x<.75 ? Dye*.43 : 0;",
                                  [("Dye", dye, ""), ("UV", uv, "")])
                output(transmit, prop.MP_SUBSURFACE_COLOR)
            material_weather_intent.exterior(mat, authored_roof_weather.OAK)
            if not dressing:
                compose_winter_cap(mat, "ledge")
    if graph.errors:
        raise RuntimeError(str(graph.errors))
    return save_material(mat, (TOWN if dressing else DEST) + name, two_sided=True)


def import_part(name, geo, luminous, material, destination=DEST):
    indices = geo["triangles"]
    gains = {int(index): gain for index, gain in geo["gains"].items()}
    if any(not 0 < gain <= 8 for gain in gains.values()):
        raise ValueError(f"Invalid light gain on {name}")
    remap = {}
    faces = []
    for i in range(0, len(indices), 3):
        face = indices[i:i+3]
        if any(v in gains for v in face) == luminous:
            faces.extend(remap.setdefault(v, len(remap)) for v in face)
    if not faces:
        return
    if luminous:
        name += "_Glow"
    path = destination + "SM_" + name
    if u.EditorAssetLibrary.does_asset_exist(path):
        u.load_asset(path)

    vertices = [u.Vector(*geo["vertices"][v]) for v in remap]
    colors = [u.LinearColor(*geo["colors"][v]) for v in remap]
    coords = [u.Vector2D(*geo["uvs"][v]) for v in remap]
    if luminous:
        # Alpha on emitting faces stores dusk gain. Only a positive period
        # identifies a swinging wick, so stationary lights also need UV2.
        for vertex, index in remap.items():
            colors[index].a = gains.get(vertex, 0) / 8
    if luminous or geo["suspensions"]:
        pivots = [u.Vector4(0, 0, 0, 0)] * len(vertices)
        for start, end, x, y, z, period in geo["suspensions"]:
            if not 0 <= start < end <= len(geo["vertices"]) or period <= 0:
                raise ValueError(f"Invalid suspension on {name}")
            pivot = u.Vector4(x, y, z, period)
            for index in range(start, end):
                if index in remap:
                    pivots[remap[index]] = pivot
        level = u.AcPreviewMeshLod()
        for attr, data in (("vertices", vertices), ("colors", colors), ("u_vs", coords),
                           ("triangles", faces), ("pivot_phase", pivots)):
            level.set_editor_property(attr, data)
        mesh = u.AcHoltburgPreviewLibrary.create_suspended_mesh(level, material, path)
    else:
        mesh = u.AcHoltburgPreviewLibrary.create_grass_mesh(
            vertices, faces, colors, coords, material, path,
            vertex_color_encoding=u.AcPreviewVertexColorEncoding.AUTHORED)
    if not mesh or mesh.get_material(0) != material:
        raise RuntimeError(f"Cannot import {name}")
    counts = set_reduced_lods(mesh, ((1, 1), (.5, .10), (.2, .032)), preserve_surfaces=True)
    measured_lod_switches.fit(mesh)
    if not u.EditorAssetLibrary.save_loaded_asset(mesh, only_if_is_dirty=False):
        raise RuntimeError(f"Cannot save {name}")
    print(name, "triangles", counts)


def checked_files(source):
    payload = json.loads((source / "payload.json").read_text(encoding="ascii"))
    if payload["spdx_license"] != "MIT" or not payload["files"]:
        raise ValueError("Invalid Winter host payload")
    for filename, digest in payload["files"].items():
        if Path(filename).name != filename or not filename.isascii():
            raise ValueError(filename)
        if hashlib.sha256((source / filename).read_bytes()).hexdigest() != digest:
            raise ValueError(f"Stale Winter host payload for {filename}")
    return payload["files"]


def import_collection(source, finishes):
    for filename in checked_files(source):
        name = filename.removesuffix(".mesh.json")
        if not name.isalnum() or filename != name + ".mesh.json":
            raise ValueError(filename)
        geo = json.loads((source / filename).read_bytes())
        leafy = any(.5 < u < .75 and v < .5 for u, v in geo["uvs"])
        import_part(name, geo, False, finishes["M_WinterSprigs" if leafy else "M_WinterDetail"])
        import_part(name, geo, True, finishes["M_WinterGlass" if geo.get("glass") else "M_WinterWick"])


KITS = ("Desert", "Sho", "Aluvian", "Viamont")


def build_kit(name):
    require_no_play_session("Importing Winter fittings")
    if name not in KITS:
        raise ValueError(f"Unknown Winter kit: {name}")
    finishes = {asset: u.load_asset(DEST + asset) for asset in FINISHES}
    if not all(finishes.values()):
        raise RuntimeError("Missing Winter fitting finishes")
    import_collection(SOURCE / name, finishes)


def saved_textures():
    textures = {
        role: u.load_asset(DEST + "T_Winter" + role)
        for role in ("Dye", "Normal", "Masks")
    }
    if not all(textures.values()):
        raise RuntimeError("Missing Winter finish textures")
    return textures


def build_town_dressing(season="Spring", rebuild_material=False):
    """Import one seasonal kit. Reuse the town finish and the authored fitting atlas."""
    require_no_play_session("Importing town dressing")
    if season not in ("Spring", "Autumn"):
        raise ValueError(season)
    source = SOURCE.with_name(season + "Dressing")
    files = checked_files(source)
    path = TOWN + "M_TownDressing"
    if rebuild_material or not u.EditorAssetLibrary.does_asset_exist(path):
        material = finish(saved_textures(), "M_TownDressing")
    else:
        material = u.load_asset(path)
    if not material:
        raise RuntimeError("Missing town finish")
    for filename in files:
        name = filename.removesuffix(".mesh.json")
        if not name.isalnum() or filename != name + ".mesh.json":
            raise ValueError(filename)
        geo = json.loads((source / filename).read_bytes())
        if geo["gains"] or geo["suspensions"] or any(c[3] >= .5 for c in geo["colors"]):
            raise ValueError(f"{name} needs non-emissive flex paint")
        import_part(name, geo, False, material, TOWN + season + "/")


def build_luminous_finishes():
    require_no_play_session("Rebuilding luminous Winter fitting finishes")
    textures = saved_textures()
    for asset in ("M_WinterWick", "M_WinterGlass"):
        finish(textures, asset)


def build():
    require_no_play_session("Importing Winter host fittings")
    textures = import_maps()
    finishes = {asset: finish(textures, asset) for asset in FINISHES}
    import_collection(SOURCE, finishes)
    for name in KITS:
        import_collection(SOURCE / name, finishes)


if __name__ == "__main__":
    build()
