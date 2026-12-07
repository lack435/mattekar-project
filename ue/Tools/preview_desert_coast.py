"""Audition developer-baked desert coast pages in PIE. Pass the archive, landblock
centres, nine strand mesh variants in slot order, and the packed sandstone face.
For upper-beach archives, supply the four wood variants, frond, saltbush and
grass as (mesh, source component) pairs to retain their authored materials.
The assets and terrain overrides live only in the current editor play world.
"""

import math
from pathlib import Path
import sys
import zlib
from tempfile import TemporaryDirectory
import struct
from zipfile import ZipFile
import unreal as u

TOOLS = Path(__file__).resolve().parent
sys.path.insert(0, str(TOOLS))
from material_graph_edit import batch, quiet
from obsidian_plains_material import DESCRIPTION

ED = u.MaterialEditingLibrary
LIB = u.AcHoltburgPreviewLibrary
GS = u.GameplayStatics
valid = u.SystemLibrary.is_valid
record = struct.Struct("<BHHfHHHH")
catch_record = struct.Struct("<BHHfhhHHHH")


def chart(directory, name, data):
    fingerprint = zlib.crc32(data)
    asset_name = f"T_CoastStudy_{name}_{fingerprint:08x}"
    folder = "/Game/_LocalArtAuditions/DesertCoast"
    tex = u.find_object(None, f"{folder}/{asset_name}.{asset_name}")
    if tex:
        return tex
    source = directory / (asset_name + ".png")
    source.write_bytes(data)
    task = u.AssetImportTask()
    for key, value in dict(
        filename=str(source),
        destination_path=folder,
        destination_name=asset_name,
        automated=True,
        save=False,
        replace_existing=False,
        factory=u.TextureFactory(),
    ).items():
        task.set_editor_property(key, value)
    u.AssetToolsHelpers.get_asset_tools().import_asset_tasks([task])
    tex = u.load_asset(folder + "/" + asset_name)
    if not tex:
        raise RuntimeError("Failed to import " + name)
    tex.set_editor_property("srgb", False)
    tex.set_editor_property(
        "compression_settings", u.TextureCompressionSettings.TC_VECTOR_DISPLACEMENTMAP
    )
    tex.set_editor_property("never_stream", True)
    return tex


def _barren_overlap_hlsl():
    code = (TOOLS / "barren_mountains.hlsl").read_text()
    tail = "return lerp(IncomingColor,pigment,weight);"
    if code.count(tail) != 1:
        raise RuntimeError("Unexpected barren_mountains.hlsl return statement")
    # Reuse the coastal clamp and wrap samplers so the overlap shader stays
    # within the hardware sampler limit.
    for clamp_sampler in ("RidgeContextSampler", "RidgeBankSampler"):
        code = code.replace(clamp_sampler, "BluffSiteSampler")
    for wrap_sampler in (
        "RidgeBedsSampler",
        "RidgeBrecciaSampler",
        "RidgeTalusSampler",
        "RidgeTurfSampler",
    ):
        code = code.replace(wrap_sampler, "BluffBedsSampler")
    return code.replace(
        tail,
        "IncomingColor=lerp(IncomingColor,pigment,weight);\n"
        "        IncomingNormal=MkOutNormal;\n"
        "        IncomingNormalCoverage=MkOutNormalCoverage;\n"
        "        IncomingCoverage=MkOutCoverage;\n"
        "        IncomingRoughness=MkOutRoughness;\n"
        "        MountainReflectance=MkOutReflectance;\n"
        "        MountainWeight=weight;",
    )


def material(base, texture, beds, ripples, target=None, straw=None, with_barren=False):
    m = target or u.AcRegionalScenerySubsystem.duplicate_study_material(base)
    exprs = ED.get_material_expressions(m)
    node = next(
        n
        for n in exprs
        if isinstance(n, u.MaterialExpressionCustom)
        and n.get_editor_property("description") == DESCRIPTION
    )
    with batch(m) as build:
        for switch in exprs:
            if isinstance(switch, u.MaterialExpressionStaticSwitchParameter) and str(
                switch.get_editor_property("parameter_name")
            ) in ("VolcanicLayerEnabled", "TundraCompositionEnabled"):
                quiet(switch, "default_value", False)
        rockpath = "/Game/Mattekar/Rendition/WorldArt/DesertSandstone/T_Sandstone_"
        samplers = u.MaterialSamplerType
        maps = {
            "DuneContact": (texture, samplers.SAMPLERTYPE_LINEAR_COLOR),
            "DuneBlade": (
                straw
                or u.load_asset(
                    "/Game/Mattekar/Rendition/WorldArt/DesertCoast/Shared/T_DesertCoastStraw"
                )
                or beds,
                samplers.SAMPLERTYPE_LINEAR_COLOR,
            ),
            "CoastField": (texture, samplers.SAMPLERTYPE_LINEAR_COLOR),
            "BluffSite": (texture, samplers.SAMPLERTYPE_LINEAR_COLOR),
            "UpperBeach": (texture, samplers.SAMPLERTYPE_LINEAR_COLOR),
            "WindRipples": (ripples or beds, samplers.SAMPLERTYPE_LINEAR_COLOR),
            "BluffBeds": (beds, samplers.SAMPLERTYPE_LINEAR_COLOR),
            "BluffBase": (u.load_asset(rockpath + "base"), samplers.SAMPLERTYPE_COLOR),
            "BluffRelief": (
                u.load_asset(rockpath + "relief"),
                samplers.SAMPLERTYPE_LINEAR_COLOR,
            ),
        }
        if with_barren:
            bm_source = "/Game/Mattekar/Rendition/WorldArt/NorthernDirelands/Textures/"
            bm_turf = u.load_asset(
                "/Game/Mattekar/Rendition/WorldArt/BarrenMountains/Shared/T_RidgeTurf"
            )
            for bm_name, bm_tex in (
                ("RidgeBeds", u.load_asset(bm_source + "T_BedFace")),
                ("RidgeBreccia", u.load_asset(bm_source + "T_BenchBrecciaTile")),
                ("RidgeTalus", u.load_asset(bm_source + "T_WashGravel")),
                ("RidgeContext", bm_turf),
                ("RidgeBank", bm_turf),
                ("RidgeTurf", bm_turf),
            ):
                if not bm_tex:
                    raise RuntimeError("Missing texture for " + bm_name)
                bm_sampler = (
                    samplers.SAMPLERTYPE_COLOR
                    if bm_tex.get_editor_property("srgb")
                    else samplers.SAMPLERTYPE_LINEAR_COLOR
                )
                maps[bm_name] = (bm_tex, bm_sampler)
        for name in (*maps, "CoastPhase", "CoastPage", "CoastLayers"):
            cls = (
                u.MaterialExpressionTextureObjectParameter
                if name in maps
                else u.MaterialExpressionVectorParameter
            )
            obj = next(
                (
                    n
                    for n in exprs
                    if isinstance(n, cls)
                    and str(n.get_editor_property("parameter_name")) == name
                ),
                None,
            )
            if not obj:
                obj = ED.create_material_expression(m, cls)
            quiet(obj, "parameter_name", name)
            if name in maps:
                obj.set_editor_property("texture", maps[name][0])
                quiet(obj, "sampler_type", maps[name][1])
            pins = list(node.get_editor_property("inputs"))
            if not any(
                str(pin.get_editor_property("input_name")) == name for pin in pins
            ):
                pin = u.CustomInput()
                pin.set_editor_property("input_name", name)
                quiet(node, "inputs", [*pins, pin])
            if not ED.connect_material_expressions(obj, "", node, name):
                raise RuntimeError(name)
        array = next(
            n
            for n in exprs
            if isinstance(n, u.MaterialExpressionTextureSampleParameter2DArray)
            and str(n.get_editor_property("parameter_name")) == "TerrainArray"
        )
        coords = ED.get_inputs_for_material_expression(m, array)[0]
        xy = ED.get_inputs_for_material_expression(m, coords)[0]
        for name, index in (("DuneNativeSand", 10.0), ("DuneNativeGrass", 1.0)):
            pins = list(node.get_editor_property("inputs"))
            if any(str(pin.get_editor_property("input_name")) == name for pin in pins):
                continue
            pin = u.CustomInput()
            pin.set_editor_property("input_name", name)
            quiet(node, "inputs", [*pins, pin])
            layer = ED.create_material_expression(m, u.MaterialExpressionConstant)
            quiet(layer, "r", index)
            uv = ED.create_material_expression(m, u.MaterialExpressionAppendVector)
            sample = ED.create_material_expression(
                m, u.MaterialExpressionTextureSampleParameter2DArray
            )
            for prop in ("parameter_name", "texture", "sampler_type", "sampler_source"):
                quiet(sample, prop, array.get_editor_property(prop))
            for src, out, dest, name_in in (
                (xy, "", uv, "A"),
                (layer, "", uv, "B"),
                (uv, "", sample, "UVs"),
                (sample, "RGB", node, name),
            ):
                if not ED.connect_material_expressions(src, out, dest, name_in):
                    raise RuntimeError(name + " " + name_in)
        original = next(
            n
            for n in ED.get_material_expressions(base)
            if isinstance(n, u.MaterialExpressionCustom)
            and n.get_editor_property("description") == DESCRIPTION
        ).get_editor_property("code")
        # The damp strip must blend over the authored gravel underneath it.
        # Returning directly from either partial layer exposes the old terrain.
        if with_barren:
            prelude = (
                "{\n"
                "float MountainWeight=0.;\n"
                "float MountainReflectance=0.;\n"
                + _barren_overlap_hlsl()
                + "\n"
                "float3 CoastalColor=IncomingColor;\n"
                "float CoastalWeight=MountainWeight;\n"
                "MkOutNormal=IncomingNormal;\n"
                "MkOutCoverage=IncomingCoverage;\n"
                "MkOutNormalCoverage=IncomingNormalCoverage;\n"
                "MkOutRoughness=IncomingRoughness;\n"
                "MkOutReflectance=MountainReflectance;\n"
            )
        else:
            prelude = """{
float3 CoastalColor=IncomingColor;
float CoastalWeight=0.;
MkOutNormal=IncomingNormal;
MkOutCoverage=IncomingCoverage;
MkOutNormalCoverage=IncomingNormalCoverage;
MkOutRoughness=IncomingRoughness;
MkOutReflectance=0.;
"""
        substrate = """
float3 CoastalNormal=MkOutNormal;
float CoastalCoverage=MkOutCoverage;
float CoastalNormalCoverage=MkOutNormalCoverage;
float CoastalRoughness=MkOutRoughness;
float CoastalReflectance=MkOutReflectance;
"""
        quiet(
            node,
            "code",
            "\n".join(
                (
                    prelude,
                    (TOOLS / "desert_coast_bluff.hlsl").read_text(),
                    (TOOLS / "desert_coast_upper.hlsl").read_text(),
                    (TOOLS / "desert_coast_dune.hlsl").read_text(),
                    substrate,
                    (TOOLS / "desert_coast_swash.hlsl").read_text(),
                    "if(CoastalWeight>.001){return CoastalColor;} }",
                    original,
                )
            ),
        )
    if build.errors:
        raise RuntimeError(str(build.errors))
    return m


def toggle(on):
    pages, actors = getattr(u, "_desert_coast_pilot", ([], []))
    for c, old, mid in pages:
        if valid(c) and c.get_material(0) in (old, mid):
            c.set_material(0, mid if on else old)
    for a in actors:
        if valid(a):
            a.set_actor_hidden_in_game(not on)


def apply(archive_path, centers, meshes, beds, upper_kit=None):
    if len(meshes) != 9 or not all(meshes) or not beds:
        raise ValueError("Expected nine pebble meshes and a packed bluff texture")
    w = u.get_editor_subsystem(u.UnrealEditorSubsystem).get_game_world()
    if not w:
        raise RuntimeError("PIE world required")
    origin = GS.get_world_origin_location(w)
    prev, oldactors = getattr(u, "_desert_coast_pilot", ([], []))
    oldmap = {
        c: old for c, old, mid in prev if valid(c) and c.get_material(0) in (mid, old)
    }
    pages = []
    actors = []
    textures = {}
    batches = {}
    targets = set()
    bases = getattr(u, "_desert_coast_study_materials", {})
    variants = getattr(u, "_desert_coast_study_variants", {})
    shader_key = tuple(
        zlib.crc32((TOOLS / n).read_bytes())
        for n in (
            "desert_coast_dune.hlsl",
            "desert_coast_swash.hlsl",
            "desert_coast_bluff.hlsl",
            "desert_coast_upper.hlsl",
        )
    )
    try:
        with ZipFile(archive_path) as archive, TemporaryDirectory() as scratch:
            entries = set(archive.namelist())
            ripples = (
                chart(
                    Path(scratch),
                    "wind_ripples",
                    archive.read("surfaces/wind-ripples.png"),
                )
                if "surfaces/wind-ripples.png" in entries
                else None
            )
            for a in GS.get_all_actors_with_tag(w, "AcTerrainSurface"):
                c = a.get_component_by_class(u.StaticMeshComponent)
                if not c:
                    continue
                p, ext, _ = u.SystemLibrary.get_component_bounds(c)
                bx = int((p.x + origin.x) // 19200)
                by = int(-(p.y + origin.y) // 19200)
                word = bx * 256 + by
                if not any(
                    abs(bx - (center >> 8)) <= 1 and abs(by - (center & 255)) <= 1
                    for center in centers
                ):
                    continue
                stem = f"{word:04x}"
                if stem + "/pebbles.bin" not in entries:
                    continue
                targets.add(word)
                old = oldmap.get(c, c.get_material(0))
                if not isinstance(old, u.MaterialInstanceDynamic):
                    raise RuntimeError("Missing terrain MID " + stem)
                if word not in textures:
                    textures[word] = {}
                    for pin, key in (
                        ("CoastField", "swash"),
                        ("BluffSite", "bluff"),
                        ("UpperBeach", "upper"),
                        ("DuneContact", "dune"),
                    ):
                        fname = stem + "/" + key + ".png"
                        textures[word][pin] = (
                            chart(Path(scratch), key, archive.read(fname))
                            if fname in entries
                            else None
                        )
                    for slot, x, n, z, yaw, sx, sy, sz in record.iter_unpack(
                        archive.read(stem + "/pebbles.bin")
                    ):
                        k = sx / 256
                        tr = u.Transform(
                            location=u.Vector(
                                bx * 19200 + x * 0.5 - origin.x,
                                -by * 19200 - n * 0.5 - origin.y,
                                z + 0.09 * k - origin.z,
                            ),
                            rotation=u.Rotator(yaw=yaw * 360 / 65536),
                            scale=u.Vector(k, sy / 256, sz / 256),
                        )
                        batches.setdefault(slot, []).append(tr)
                    catch_file = stem + "/catches.bin"
                    if catch_file in entries:
                        if upper_kit is None or len(upper_kit) != 7:
                            raise ValueError(
                                "Upper beach requires four wood variants, a frond, saltbush and grass"
                            )
                        for (
                            slot,
                            x,
                            n,
                            z,
                            dx,
                            dy,
                            yaw,
                            sx,
                            sy,
                            sz,
                        ) in catch_record.iter_unpack(archive.read(catch_file)):
                            theta = yaw * math.tau / 65536
                            ca, sa = math.cos(theta), math.sin(theta)
                            dx, dy = dx / 4096, dy / 4096
                            rotation = u.MathLibrary.make_rot_from_xz(
                                u.Vector(ca, sa, dx * ca + dy * sa),
                                u.Vector(-dx, -dy, 1),
                            )
                            tr = u.Transform(
                                location=u.Vector(
                                    bx * 19200 + x * 0.5 - origin.x,
                                    -by * 19200 - n * 0.5 - origin.y,
                                    z - origin.z,
                                ),
                                rotation=rotation,
                                scale=u.Vector(sx / 256, sy / 256, sz / 256),
                            )
                            # The lag pockets share their stones and draw calls with the strandline.
                            batch = (
                                slot
                                if slot >= 16
                                else slot - 7
                                if slot >= 7
                                else 9 + slot
                            )
                            batches.setdefault(batch, []).append(tr)
                b = old.get_base_material()
                parent = old.get_editor_property("parent")
                master_key = (b, beds, ripples, shader_key)
                variant_key = (parent, master_key)
                if master_key not in bases:
                    bases[master_key] = material(
                        b, textures[word]["CoastField"] or beds, beds, ripples
                    )
                if variant_key not in variants:
                    var = u.AcRegionalScenerySubsystem.duplicate_study_material(parent)
                    ED.set_material_instance_parent(var, bases[master_key])
                    ED.update_material_instance(var)
                    errors = LIB.verify_material_shader_maps(var)
                    if errors:
                        raise RuntimeError(str(errors))
                    variants[variant_key] = var
                mid = u.MaterialLibrary.create_dynamic_material_instance(
                    w, variants[variant_key]
                )
                mid.copy_parameter_overrides(old)
                x, y = bx * 192, -(by + 1) * 192
                mid.set_vector_parameter_value(
                    "CoastPage",
                    u.LinearColor(
                        x * 100, y * 100, float(bool(textures[word]["DuneContact"])), 0
                    ),
                )
                ph = [
                    (x * a + y * b) % math.tau
                    for a, b in ((0.41, 0.28), (-0.22, 0.67), (0.90, 2.2))
                ]
                mid.set_vector_parameter_value("CoastPhase", u.LinearColor(*ph, 0))
                layers = textures[word]
                mid.set_vector_parameter_value(
                    "CoastLayers",
                    u.LinearColor(
                        float(bool(layers["CoastField"])),
                        float(bool(layers["BluffSite"])),
                        float(bool(layers["UpperBeach"])),
                        0,
                    ),
                )
                for pin, t in layers.items():
                    if t:
                        mid.set_texture_parameter_value(pin, t)
                pages.append((c, old, mid))
        for slot, trs in batches.items():
            if slot < 9:
                mesh = meshes[slot]
            elif slot < 16:
                mesh = upper_kit[slot - 9][0]
            elif slot < 20:
                name = ("Fan", "Straw0", "Straw1", "Shelf")[slot - 16]
                mesh = u.load_asset(
                    "/Game/Mattekar/Rendition/WorldArt/DesertCoast/Kit/SM_Coast" + name
                )
            else:
                name = (
                    "sandstone-"
                    + ("020005ca", "020005cc", "020005ce", "020005cf")[slot - 20]
                )
                mesh = u.load_asset(
                    f"/Game/Mattekar/Rendition/WorldArt/DesertSandstone/{name}/StaticMeshes/{name}"
                )
            c = LIB.create_grass_preview(w, mesh, trs, False, -1)
            if not c:
                raise RuntimeError("Missing coastal mesh " + str(slot))
            a = c.get_owner()
            actors.append(a)
            a.tags = ["DesertCoastBakePilot"]
            a.set_actor_hidden_in_game(True)
            a.set_actor_enable_collision(False)
            c.set_collision_enabled(u.CollisionEnabled.NO_COLLISION)
            if slot in (17, 18):
                c.set_evaluate_world_position_offset(False)
                c.set_cast_shadow(True)
            if 9 <= slot < 16:
                source = upper_kit[slot - 9][1]
                c.set_material(0, source.get_material(0))
                LIB.copy_custom_primitive_data(source, c)
                c.set_evaluate_world_position_offset(slot in (14, 15))
                if slot in (14, 15):
                    c.set_bounds_scale(1.5)
    except Exception:
        for a in actors:
            a.destroy_actor()
        raise
    toggle(False)
    for a in oldactors:
        if valid(a):
            a.destroy_actor()
    u._desert_coast_pilot = (pages, actors)
    u._desert_coast_study_materials = bases
    u._desert_coast_study_variants = variants
    toggle(True)
    print(
        "COAST_BAKE_LIVE",
        [f"{word:04X}" for word in sorted(targets)],
        len(pages),
        "pages",
        sum(map(len, batches.values())),
        "instances",
    )
