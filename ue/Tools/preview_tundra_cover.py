"""Show a tundra cover bake in PIE. Pass restore to remove the audition."""
from collections import defaultdict
import json
import math
from pathlib import Path
import random
import runpy
import sys

import unreal


TAG = "MattekarTundraCoverPreview"
ROOT = "/Game/Mattekar/Rendition/"
WILLOWS = {3: ROOT + "Biome/P2/SM_TundraDwarfWillow", 4: ROOT + "Biome/P2/SM_TundraWillowThicket"}
TRAILING_WILLOW = 6
# Archetype, mesh-space height for full bend (cm), and maximum displacement (cm).
# The grass tips bend farther than the woody crowns. The low mats stay still.
WIND_RESPONSE = {
    3: (.87, 24., 9.),
    4: (.88, 31., 13.),
    TRAILING_WILLOW: (.90, 27., 10.),
    7: (1., 21., 17.),
    8: (1., 33., 26.),
}


def colony_material(atlas_path, texture_directory=None):
    tools = Path(__file__).parent
    ground = runpy.run_path(str(tools / "preview_tundra_contact_ground.py"))
    if not atlas_path.is_file():
        raise FileNotFoundError(atlas_path)
    # Import with editor mip generation so the fine antlers settle at distance.
    task = unreal.AssetImportTask()
    task.filename = str(atlas_path.resolve())
    task.destination_path = texture_directory or ground["DIRECTORY"]
    task.destination_name = "T_" + atlas_path.stem
    task.automated = True
    task.replace_existing = True
    task.save = False
    unreal.AssetToolsHelpers.get_asset_tools().import_asset_tasks([task])
    texture, = task.get_objects()
    texture.set_editor_property("compression_settings", unreal.TextureCompressionSettings.TC_BC7)
    texture.set_editor_property("power_of_two_mode", unreal.TexturePowerOfTwoSetting.STRETCH_TO_POWER_OF_TWO)
    texture.set_editor_property("mip_gen_settings", unreal.TextureMipGenSettings.TMGS_SIMPLE_AVERAGE)
    if texture_directory and not unreal.EditorAssetLibrary.save_loaded_asset(texture):
        raise RuntimeError("Could not save the lichen atlas")
    source = unreal.load_asset(ROOT + "WorldArt/NorthernDirelands/Kit/M_lichen_2_0")
    material = ground["audition_copy"](source, "M_TundraForkedLichen")
    edit = unreal.MaterialEditingLibrary
    prop = unreal.MaterialProperty
    sample = edit.get_material_property_input_node(material, prop.MP_OPACITY_MASK)
    batch = runpy.run_path(str(tools / "material_graph_edit.py"))["batch"]
    with batch(material) as build:
        if not sample:
            material.set_editor_property("blend_mode", unreal.BlendMode.BLEND_MASKED)
            sample = edit.create_material_expression(material, unreal.MaterialExpressionTextureSample)
        sample.set_editor_property("texture", texture)
        # Feed the colony's albedo into the source material's existing weather response.
        base = edit.get_material_property_input_node(material, prop.MP_BASE_COLOR)
        albedo = edit.get_inputs_for_material_expression(material, base)[0]
        ground["connect"](sample, "RGB", albedo, "A")
        if not edit.connect_material_property(sample, "A", prop.MP_OPACITY_MASK):
            raise RuntimeError("Could not bind tundra cover opacity")
    if build.errors:
        raise RuntimeError(str(build.errors))
    return material


def colony_levels(quadrant):
    # A shallow cushion follows the terrain plane. The atlas supplies its ragged perimeter.
    vertices, triangles, colors, uvs = [], [], [], []
    side = 5
    for row in range(side):
        for col in range(side):
            u, v = col/(side-1), row/(side-1)
            middle = math.sin(math.pi*u) * math.sin(math.pi*v)
            height = 1.2 + middle*(2.6 + 1.3*math.sin(8*u + 5*v + quadrant))
            vertices.append(unreal.Vector((u-.5)*100, (v-.5)*68, height))
            uvs.append(unreal.Vector2D((quadrant%2 + u)*.5, (quadrant//2 + v)*.5))
            colors.append(unreal.LinearColor(.28, .39, .46, 1) if quadrant == 3
                          else unreal.LinearColor(.40, .44, .48, 1))
            if col and row:
                end = row*side + col
                triangles.extend((end-side-1, end-1, end, end-side-1, end, end-side))
    ground = unreal.AcPreviewMeshLod(vertices=vertices, triangles=triangles, colors=colors,
                                     u_vs=uvs, screen_size=.085)
    # Raise forked tips out of the photo at arm's length. Each sprig reads its
    # root texel, so a transparent gap stays a gap through the entire cushion.
    rng = random.Random(541 + quadrant)
    for _ in range(42 if quadrant < 3 else 12):
        u, v = rng.uniform(.06, .94), rng.uniform(.08, .92)
        height = 1.2 + math.sin(math.pi*u)*math.sin(math.pi*v)*(2.6 + 1.3*math.sin(8*u+5*v+quadrant))
        uv = unreal.Vector2D((quadrant%2 + u)*.5, (quadrant//2 + v)*.5)
        for _ in range(4):
            x, y = (u-.5)*100+rng.uniform(-1.2, 1.2), (v-.5)*68+rng.uniform(-1.2, 1.2)
            forks = [(x, y, height-.8, rng.uniform(-math.pi, math.pi), rng.uniform(1.9, 3.3))]
            for depth in range(3):
                ends = []
                for x, y, z, direction, length in forks:
                    tx, ty = math.cos(direction), math.sin(direction)
                    tip = (x+tx*length*.8, y+ty*length*.8, z+length)
                    width = length * .13
                    start = len(vertices)
                    vertices.extend((unreal.Vector(x+ty*width, y-tx*width, z),
                                     unreal.Vector(x-ty*width, y+tx*width, z), unreal.Vector(*tip)))
                    triangles.extend((start, start+1, start+2))
                    colors.extend([unreal.LinearColor(.50, .55, .51, 1)]*3)
                    uvs.extend((uv, unreal.Vector2D(uv.x+.0006, uv.y),
                                unreal.Vector2D(uv.x, uv.y+.0006)))
                    if depth < 2:
                        for branch in (-1, 1):
                            ends.append((*tip, direction+branch*rng.uniform(.54, 1.2), .62*length))
                forks = ends
    detail = unreal.AcPreviewMeshLod(vertices=vertices, triangles=triangles, colors=colors,
                                     u_vs=uvs, screen_size=1.)
    return [detail, ground]


def transform(row, origin, kind):
    x, y, z, dx, dy, angle, scale = row
    tx, ty = math.cos(angle), math.sin(angle)
    rotation = unreal.MathLibrary.make_rot_from_xz(
        unreal.Vector(tx, -ty, dx*tx+dy*ty), unreal.Vector(-dx, dy, 1))
    location = unreal.Vector(x*100-origin.x, -y*100-origin.y, z*100-origin.z)
    height = (.68 if kind in WILLOWS or kind == TRAILING_WILLOW else .85) * scale
    return unreal.Transform(location=location, rotation=rotation, scale=unreal.Vector(scale, scale, height))


def cover_levels(payload, kinds):
    kit = json.loads(payload.read_text(encoding="ascii"))
    result = {}
    for kind in kinds:
        levels = []
        for screen, source in zip((1., .14, .045), kit[str(kind)], strict=True):
            vertices = [unreal.Vector(*p) for p in source["vertices"]]
            uvs = [unreal.Vector2D(p.x*.02, max(0., p.z)*.025) for p in vertices]
            colors = [unreal.LinearColor(*rgb, 1.) for rgb in source["colors"]]
            levels.append(unreal.AcPreviewMeshLod(vertices=vertices, triangles=source["triangles"],
                                                  colors=colors, u_vs=uvs, screen_size=screen))
        result[kind] = levels
    return result


def cover_meshes(payload, originals):
    result = {}
    for kind, levels in cover_levels(payload, originals).items():
        mesh = unreal.AcHoltburgPreviewLibrary.create_preview_mesh_lods(levels, originals[kind].get_material(0), 100)
        if not mesh or mesh.get_num_lods() != len(levels):
            raise RuntimeError(f"Incomplete tundra cover mesh {kind}")
        result[kind] = mesh
    return result


def preview(source, atlas_path=None):
    world = unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world()
    if not world:
        raise RuntimeError("Start PIE before previewing tundra cover")
    previous = unreal.GameplayStatics.get_all_actors_with_tag(world, TAG)
    created = []
    if source != "restore":
        manifest = Path(source)
        blocks = json.loads(manifest.read_text(encoding="ascii"))["blocks"]
        lichen = colony_material(Path(atlas_path) if atlas_path else manifest.with_name("tundra_lichen_moss.png"))
        meshes = {kind: unreal.load_asset(path) for kind, path in WILLOWS.items()}
        if not all(meshes.values()):
            raise ValueError("Missing tundra willow source mesh")
        shrubs = manifest.with_name("tundra_pocket_shrubs.json")
        custom_shrubs = shrubs.is_file()
        if any(str(TRAILING_WILLOW) in groups for groups in blocks.values()):
            if not custom_shrubs:
                raise FileNotFoundError(shrubs)
            meshes[TRAILING_WILLOW] = meshes[4]  # Reuse the willow's weather material.
        if custom_shrubs:
            meshes = cover_meshes(shrubs, meshes)
        if any("7" in groups or "8" in groups for groups in blocks.values()):
            sedge = unreal.load_asset(ROOT + "Biome/P2/SM_TundraSeedSedge")
            meshes.update(cover_meshes(manifest.with_name("tundra_hollow_sedge.json"), {7: sedge, 8: sedge}))
        meshes.update({kind: unreal.AcHoltburgPreviewLibrary.create_preview_mesh_lods(colony_levels(q), lichen, 200)
                       for q, kind in enumerate((0, 1, 2, 5))})
        if not all(meshes.values()):
            raise ValueError("Missing tundra cover mesh")
        origin = unreal.GameplayStatics.get_world_origin_location(world)
        batches = defaultdict(list)
        for groups in blocks.values():
            for key, rows in groups.items():
                kind = int(key)
                batches[kind].extend(transform(row, origin, kind) for row in rows)
        try:
            for kind, transforms in batches.items():
                batch = unreal.AcHoltburgPreviewLibrary.create_grass_preview(
                    world, meshes[kind], transforms, False, -1)
                if not batch:
                    raise RuntimeError(f"Could not place tundra cover kind {kind}")
                actor = batch.get_owner()
                created.append(actor)
                actor.tags = [TAG]
                if kind in WIND_RESPONSE:
                    archetype, height, offset = WIND_RESPONSE[kind]
                    material = batch.create_dynamic_material_instance(0)
                    material.set_scalar_parameter_value("BiomeRooted", 1.)
                    material.set_scalar_parameter_value("BiomeRootHeightCm", height)
                    material.set_scalar_parameter_value("BiomeMaximumOffsetCm", offset)
                    material.set_scalar_parameter_value("BiomeMotionArchetype", archetype)
                    material.set_scalar_parameter_value("BiomeMotionStrength", 1.)
                if kind not in WILLOWS and kind != TRAILING_WILLOW:
                    batch.set_cast_shadow(False)
                elif custom_shrubs:
                    # Sub-centimetre sprigs already cast fine geometric shadows.
                    batch.set_cast_contact_shadow(False)
                batch.set_cull_distances(18000, 24000)
                if batch.get_instance_count() != len(transforms):
                    raise RuntimeError("Incomplete tundra cover batch")
        except Exception:
            for actor in created:
                actor.destroy_actor()
            raise
        print(f"Tundra cover placed {sum(map(len, batches.values()))} instances in {len(created)} batches")
    for actor in previous:
        actor.destroy_actor()


if __name__ == "__main__":
    preview(*sys.argv[1:])
