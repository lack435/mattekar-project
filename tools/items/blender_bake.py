# Bake a high-poly item's PBR maps onto its decimated copy, which gets fresh UVs (runs inside Blender).
# Decimating a Meshy mesh in place drags its UVs across the seams of a fragmented atlas, so faces pick up texels
# from a neighbouring island (brass specks on a blade). A clean unwrap plus a bake from the full mesh avoids that.
# The normal map is left flat: Meshy's own normal map mostly hides its faceted geometry, and baking it onto the
# smooth decimated mesh carried those facets back (tessellated reflections on blades), while the relief players
# see lives in the geometry and base colour.
import math
import os

import bpy

# (map name, Principled input baked through an emission shader, image colour space)
EMIT_MAPS = (('base_color', 'Base Color', 'sRGB'), ('roughness', 'Roughness', 'Non-Color'),
             ('metallic', 'Metallic', 'Non-Color'))


def _node(material, node_type):
    nodes = [n for n in material.node_tree.nodes if n.type == node_type]
    return next((n for n in nodes if getattr(n, 'is_active_output', False)), nodes[0] if nodes else None)


def _route_to_emission(high, input_name):
    """Show one Principled input of every high-poly material as emission (plain white when input_name is
    None); returns the undo."""
    undo = []
    for material in {slot.material for slot in high.material_slots if slot.material and slot.material.use_nodes}:
        tree = material.node_tree
        bsdf, output = _node(material, 'BSDF_PRINCIPLED'), _node(material, 'OUTPUT_MATERIAL')
        if not bsdf or not output:
            continue
        emission = tree.nodes.new('ShaderNodeEmission')
        source = bsdf.inputs[input_name] if input_name else None
        if source is None:
            emission.inputs['Color'].default_value = (1.0, 1.0, 1.0, 1.0)
        elif source.is_linked:
            tree.links.new(source.links[0].from_socket, emission.inputs['Color'])
        else:
            value = source.default_value
            emission.inputs['Color'].default_value = tuple(value) if hasattr(value, '__len__') else (value, value, value, 1.0)
        surface = output.inputs['Surface']
        previous = surface.links[0].from_socket if surface.is_linked else None
        tree.links.new(emission.outputs['Emission'], surface)
        undo.append((tree, emission, previous, surface))

    def restore():
        for tree, emission, previous, surface in undo:
            tree.nodes.remove(emission)
            if previous:
                tree.links.new(previous, surface)
    return restore


def _unwrap(low):
    for layer in list(low.data.uv_layers):
        low.data.uv_layers.remove(layer)
    low.data.uv_layers.new(name='UVMap')
    bpy.ops.object.select_all(action='DESELECT')
    low.select_set(True)
    bpy.context.view_layer.objects.active = low
    bpy.ops.object.mode_set(mode='EDIT')
    bpy.ops.mesh.select_all(action='SELECT')
    bpy.ops.uv.smart_project(angle_limit=math.radians(66), island_margin=0.004)
    # Long blade islands leave smart_project's own packing half empty; repack with rotation.
    bpy.ops.uv.select_all(action='SELECT')
    bpy.ops.uv.average_islands_scale()
    bpy.ops.uv.pack_islands(rotate=True, margin=0.004)
    bpy.ops.object.mode_set(mode='OBJECT')


def _fill_misses(images, mask, passes=256):
    """Fill texels the bake rays missed (mask 0) from their nearest hit neighbours, in place. A ray misses
    where decimation pulled the low surface away from the full mesh (a squashed blade tip) and the bake
    writes black there."""
    import numpy as np
    size = mask.size[0]
    hit = np.array(mask.pixels[:], dtype=np.float32).reshape(size, size, 4)[..., 0] > 0.5
    layers = [np.array(image.pixels[:], dtype=np.float32).reshape(size, size, 4) for image in images]
    known = hit.copy()
    for _ in range(passes):
        if known.all():
            break
        total = np.zeros((size, size), dtype=np.float32)
        sums = [np.zeros((size, size, 4), dtype=np.float32) for _ in layers]
        for dy, dx in ((0, 1), (0, -1), (1, 0), (-1, 0)):
            neighbour = np.roll(np.roll(known, dy, 0), dx, 1)
            total += neighbour
            for layer, acc in zip(layers, sums):
                acc += np.roll(np.roll(layer, dy, 0), dx, 1) * neighbour[..., None]
        grow = ~known & (total > 0)
        for layer, acc in zip(layers, sums):
            layer[grow] = acc[grow] / total[grow][..., None]
        known |= grow
    for image, layer in zip(images, layers):
        image.pixels[:] = layer.ravel()


def _triangle_texels(uv):
    """The texels (ys, xs) whose centres fall inside a triangle given in texel coordinates."""
    import numpy as np
    lo = np.floor(uv.min(0)).astype(int)
    hi = np.ceil(uv.max(0)).astype(int)
    ys, xs = np.mgrid[lo[1]:hi[1] + 1, lo[0]:hi[0] + 1]
    px, py = xs + 0.5, ys + 0.5
    (ax, ay), (bx, by), (cx, cy) = uv
    area = (bx - ax) * (cy - ay) - (cx - ax) * (by - ay)
    if abs(area) < 1e-9:
        return ys[:0, :0].ravel(), xs[:0, :0].ravel()
    w0 = ((bx - px) * (cy - py) - (cx - px) * (by - py)) / area
    w1 = ((cx - px) * (ay - py) - (ax - px) * (cy - py)) / area
    inside = (w0 >= -1e-3) & (w1 >= -1e-3) & (1 - w0 - w1 >= -1e-3)
    return ys[inside], xs[inside]


def _polygon_mask(mesh, polygons, size, grow=2):
    """Texels covered by the low mesh's polygons where polygons (one flag per polygon) is set, grown by a few texels
    into the bake margin."""
    import numpy as np
    mesh.calc_loop_triangles()
    uvs = mesh.uv_layers.active.data
    mask = np.zeros((size, size), dtype=bool)
    for tri in mesh.loop_triangles:
        if polygons[tri.polygon_index]:
            ys, xs = _triangle_texels(np.array([tuple(uvs[l].uv) for l in tri.loops], dtype=np.float64) * size)
            keep = (ys >= 0) & (ys < size) & (xs >= 0) & (xs < size)
            mask[ys[keep], xs[keep]] = True
    for _ in range(grow):
        mask = mask | np.roll(mask, 1, 0) | np.roll(mask, -1, 0) | np.roll(mask, 1, 1) | np.roll(mask, -1, 1)
    return mask


def bake(high, low, size, out_dir, length, part=None, fills=(), keep_uv=False):
    """Bake base colour, roughness and metallic from high onto low and write a flat normal map; write
    <out_dir>/<map>.png and give low a material that uses them. Texels the bake rays miss are filled from
    their neighbours. part = (source, polygons, cap) bakes low's polygons flagged in polygons from source alone
    (a rebuilt blade from Meshy's blade, so the hilt beside it cannot colour it); those flagged in cap (the
    blade's top cap, which faces up into the hilt and has nothing of Meshy's blade above it) take the blade's
    typical colour. fills = [(polygons, source, roughness, metallic)] bakes low's flagged polygons' colour from
    source alone and gives them a flat roughness and metallic (a gem the fit added, coloured from the retail
    crystal it replaces, with nothing of Meshy's under it). Return the baked base-colour image for brightness
    matching. keep_uv keeps low's own UV layout instead of a fresh unwrap: a model Meshy remeshed to the budget and
    textured itself has its map about 60% covered, where a fresh smart_project of its noisy surface breaks into
    thousands of slivers covering a quarter (#4194). Blender's pack_islands packs Meshy's islands worse than Meshy
    does, so they are kept as they are."""
    scene = bpy.context.scene
    scene.render.engine = 'CYCLES'
    scene.cycles.device = 'CPU'
    scene.cycles.samples = 1
    if not keep_uv:
        _unwrap(low)
    material = bpy.data.materials.new('baked')
    material.use_nodes = True
    tree = material.node_tree
    bsdf = _node(material, 'BSDF_PRINCIPLED')
    low.data.materials.clear()
    low.data.materials.append(material)
    targets = {}
    for name, colour_space in [(n, c) for n, _, c in EMIT_MAPS] + [('normal', 'Non-Color'), ('hit', 'Non-Color')]:
        image = bpy.data.images.new(name, size, size, alpha=False)
        image.colorspace_settings.name = colour_space
        node = tree.nodes.new('ShaderNodeTexImage')
        node.image = image
        targets[name] = node
    bpy.ops.object.select_all(action='DESELECT')
    high.select_set(True)
    low.select_set(True)
    bpy.context.view_layer.objects.active = low
    # Rays start just outside the low surface and look inward; short distances keep a thin blade from
    # sampling its far side or the guard beside it.
    settings = dict(use_selected_to_active=True, cage_extrusion=0.004 * length, max_ray_distance=0.02 * length,
                    margin=4)
    for name, input_name, _ in EMIT_MAPS:
        restore = _route_to_emission(high, input_name)
        tree.nodes.active = targets[name]
        bpy.ops.object.bake(type='EMIT', **settings)
        restore()
    restore = _route_to_emission(high, None)
    tree.nodes.active = targets['hit']
    bpy.ops.object.bake(type='EMIT', **dict(settings, margin=0))
    restore()
    if part:
        _bake_part(part, low, tree, targets, size, settings)
    import numpy as np
    for polygons, source, _, _ in fills:
        _bake_part((source, polygons, np.zeros_like(polygons)), low, tree, targets, size, settings)
    hit = targets.pop('hit')
    _fill_misses([targets[name].image for name, _, _ in EMIT_MAPS], hit.image)
    tree.nodes.remove(hit)
    for polygons, _, roughness, metallic in fills:
        _fill_flat(low.data, polygons, size, targets, {'roughness': (roughness,) * 3, 'metallic': (metallic,) * 3})
    flat = targets['normal'].image
    flat.pixels[:] = [0.5, 0.5, 1.0, 1.0] * (size * size)
    os.makedirs(out_dir, exist_ok=True)
    for name, node in targets.items():
        node.image.filepath_raw = os.path.join(out_dir, f'{name}.png')
        node.image.file_format = 'PNG'
        node.image.save()
    tree.links.new(targets['base_color'].outputs['Color'], bsdf.inputs['Base Color'])
    tree.links.new(targets['roughness'].outputs['Color'], bsdf.inputs['Roughness'])
    tree.links.new(targets['metallic'].outputs['Color'], bsdf.inputs['Metallic'])
    normal_map = tree.nodes.new('ShaderNodeNormalMap')
    tree.links.new(targets['normal'].outputs['Color'], normal_map.inputs['Color'])
    tree.links.new(normal_map.outputs['Normal'], bsdf.inputs['Normal'])
    return targets['base_color'].image


def scale_roughness(low, factor):
    """Multiply low's baked roughness map by factor, clamped to 0..1, and save it: below 1 is glossier (obsidian
    and polished stone, which Meshy paints matte). Returns the mean roughness after."""
    import numpy as np
    bsdf = _node(low.data.materials[0], 'BSDF_PRINCIPLED')
    image = bsdf.inputs['Roughness'].links[0].from_node.image
    pixels = np.array(image.pixels[:], dtype=np.float32).reshape(-1, 4)
    pixels[:, :3] = np.clip(pixels[:, :3] * factor, 0.0, 1.0)
    image.pixels[:] = pixels.ravel()
    image.save()
    return round(float(pixels[:, 0].mean()), 3)


def set_surface_metallic(low, retail, surface_metallic, skip_surfaces=(), keep=None):
    """Set the baked metallic of the parts nearest some retail surfaces to a fixed value and save the map. Meshy
    often paints stone metallic, and a metallic surface takes almost no diffuse light, so it reads near-black in
    game (the Weeping set's red and charcoal stone). surface_metallic is {retail surface name: metallic}; parts are
    found as match_brightness finds them, and low polygons flagged in keep (the gems) keep theirs. Returns
    {retail surface name: value} for the surfaces that had parts."""
    import numpy as np
    bsdf = _node(low.data.materials[0], 'BSDF_PRINCIPLED')
    image = bsdf.inputs['Metallic'].links[0].from_node.image
    size = image.size[0]
    groups, _, _, triangles = _retail_parts(low, retail, size, skip_surfaces, keep)
    values = _named_part_values(retail, groups, surface_metallic)
    if not values:
        return {}
    painted = _paint_parts(groups, triangles, values, size, np.nan)
    pixels = np.array(image.pixels[:], dtype=np.float32).reshape(size, size, 4)
    chosen = ~np.isnan(painted)
    pixels[chosen, :3] = painted[chosen][:, None]
    image.pixels[:] = pixels.ravel()
    image.save()
    return {retail.material_slots[i].material.name.split('.')[0]: v for i, v in values.items()}


def darken_surfaces(low, retail, image, surface_factor, skip_surfaces=(), keep=None):
    """Multiply the baked base colour (linear) of the parts nearest some retail surfaces by a factor and save it.
    match_brightness only darkens a part brighter than retail, so it cannot darken stone whose Meshy albedo is near
    the retail texture's but reads near white once its metallic is set low (batch 10's stone blades: Meshy's pale
    mortar lines under 0.9 metallic). surface_factor is {retail surface name: factor}; parts are found as
    match_brightness finds them, and low polygons flagged in keep (the gems) keep their colour. Returns
    {retail surface name: factor} for the surfaces that had parts."""
    import numpy as np
    size = image.size[0]
    groups, _, _, triangles = _retail_parts(low, retail, size, skip_surfaces, keep)
    factors = _named_part_values(retail, groups, surface_factor)
    if not factors:
        return {}
    scale = _paint_parts(groups, triangles, factors, size, 1.0)
    scale[np.isnan(scale)] = 1.0
    pixels = np.array(image.pixels[:], dtype=np.float32).reshape(size, size, 4)
    linear = _linear(pixels[..., :3]) * scale[..., None]
    pixels[..., :3] = np.where(linear <= 0.0031308, linear * 12.92, 1.055 * np.power(linear, 1 / 2.4) - 0.055)
    image.pixels[:] = pixels.ravel()
    image.save()
    return {retail.material_slots[i].material.name.split('.')[0]: f for i, f in factors.items()}


def _named_part_values(retail, groups, by_surface):
    """{retail material index: value} for the parts whose retail surface by_surface names."""
    values = {}
    for index in set(groups.tolist()) - {-1, -2}:
        material = retail.material_slots[index].material
        name = material.name.split('.')[0] if material else ''
        if name in by_surface:
            values[index] = by_surface[name]
    return values


def _fill_flat(mesh, polygons, size, targets, values):
    """Set the texels under the flagged polygons to one value per map."""
    import numpy as np
    mask = _polygon_mask(mesh, polygons, size, grow=1)
    for name, value in values.items():
        image = targets[name].image
        pixels = np.array(image.pixels[:], dtype=np.float32).reshape(size, size, 4)
        pixels[mask, :3] = value
        image.pixels[:] = pixels.ravel()


def _fill_region(layers, known, region, passes=256):
    """Fill the region's unknown texels in place from known texels inside it only, nearest first: a missed texel of
    the rebuilt blade must never borrow the colour of a hilt island beside it in the atlas. Returns the texels
    now known."""
    import numpy as np
    known = known & region
    for _ in range(passes):
        todo = region & ~known
        if not todo.any():
            break
        total = np.zeros(known.shape, dtype=np.float32)
        sums = [np.zeros_like(layer) for layer in layers]
        for dy, dx in ((0, 1), (0, -1), (1, 0), (-1, 0)):
            neighbour = np.roll(np.roll(known, dy, 0), dx, 1)
            total += neighbour
            for layer, acc in zip(layers, sums):
                acc += np.roll(np.roll(layer, dy, 0), dx, 1) * neighbour[..., None]
        grow = todo & (total > 0)
        for layer, acc in zip(layers, sums):
            layer[grow] = acc[grow] / total[grow][..., None]
        known = known | grow
    return known


def _bake_part(part, low, tree, targets, size, settings):
    """Bake the maps and hit mask again from part's source alone and keep them where part's polygons lie. Texels
    the part's rays miss are filled from the part's own; its cap takes the median of the rest of the part."""
    import numpy as np
    source, polygons, cap_polygons = part
    mask = _polygon_mask(low.data, polygons, size)
    cap = _polygon_mask(low.data, cap_polygons, size)
    side = mask & ~cap
    bpy.ops.object.select_all(action='DESELECT')
    source.select_set(True)
    low.select_set(True)
    bpy.context.view_layer.objects.active = low
    baked = {}
    for name, input_name in [('hit', None)] + [(n, i) for n, i, _ in EMIT_MAPS]:
        image = bpy.data.images.new(name + '_part', size, size, alpha=False)
        image.colorspace_settings.name = targets[name].image.colorspace_settings.name
        node = tree.nodes.new('ShaderNodeTexImage')
        node.image = image
        restore = _route_to_emission(source, input_name)
        tree.nodes.active = node
        bpy.ops.object.bake(type='EMIT', **dict(settings, margin=0) if name == 'hit' else settings)
        restore()
        baked[name] = np.array(image.pixels[:], dtype=np.float32).reshape(size, size, 4)
        tree.nodes.remove(node)
        bpy.data.images.remove(image)
    known = side & (baked.pop('hit')[..., 0] > 0.5)
    if not known.any():
        return
    layers = [baked[name] for name, _, _ in EMIT_MAPS]
    resolved = _fill_region(layers, known, side)
    for layer in layers:
        layer[cap] = np.median(layer[known], axis=0)
    resolved = resolved | cap
    # Only what the part resolved overrides the whole bake; anything else keeps it and its later miss fill.
    for name, _, _ in EMIT_MAPS:
        whole = np.array(targets[name].image.pixels[:], dtype=np.float32).reshape(size, size, 4)
        whole[resolved] = baked[name][resolved]
        targets[name].image.pixels[:] = whole.ravel()
    hit = np.array(targets['hit'].image.pixels[:], dtype=np.float32).reshape(size, size, 4)
    hit[resolved] = 1.0
    targets['hit'].image.pixels[:] = hit.ravel()


def _linear(srgb):
    import numpy as np
    return np.where(srgb <= 0.04045, srgb / 12.92, ((srgb + 0.055) / 1.055) ** 2.4)


def _luminance(rgb):
    return rgb[..., 0] * 0.2126 + rgb[..., 1] * 0.7152 + rgb[..., 2] * 0.0722


def _retail_luminance(material):
    """Mean linear luminance of a retail material's base colour texture, or None."""
    import numpy as np
    node = next((n for n in material.node_tree.nodes if n.type == 'TEX_IMAGE' and n.image), None) if material else None
    if not node:
        return None
    image = node.image
    pixels = np.array(image.pixels[:], dtype=np.float32).reshape(-1, image.channels)
    opaque = pixels[pixels[:, 3] > 0.5] if image.channels == 4 else pixels
    return float(_luminance(_linear(opaque[:, :3])).mean()) if len(opaque) else None


def _retail_parts(low, retail, size, skip_surfaces=(), keep=None):
    """Each low triangle's part: the index of the retail material nearest it (-2 for polygons flagged in keep,
    -1 when nothing is near), with its area, its centre's texel (y, x) and its UVs in texel coordinates. Retail
    surfaces in skip_surfaces are left out, so a triangle beside one takes the next nearest surface."""
    import numpy as np
    from mathutils.bvhtree import BVHTree
    rmesh = retail.data
    names = [slot.material.name.split('.')[0] if slot.material else '' for slot in retail.material_slots]
    kept = [p for p in rmesh.polygons if names[p.material_index] not in skip_surfaces] if names else list(rmesh.polygons)
    tree = BVHTree.FromPolygons([v.co for v in rmesh.vertices], [tuple(p.vertices) for p in kept])
    mesh = low.data
    mesh.calc_loop_triangles()
    uvs = mesh.uv_layers.active.data
    groups, areas, centres, triangles = [], [], [], []
    for tri in mesh.loop_triangles:
        hit = tree.find_nearest(tri.center)
        index = kept[hit[2]].material_index if hit[2] is not None else -1
        if keep is not None and keep[tri.polygon_index]:
            index = -2
        uv = np.array([tuple(uvs[l].uv) for l in tri.loops], dtype=np.float64)
        centre = np.clip((uv.mean(0) * size).astype(int), 0, size - 1)
        groups.append(index)
        areas.append(tri.area)
        centres.append((centre[1], centre[0]))
        triangles.append(uv * size)
    return np.array(groups), np.array(areas), centres, triangles


def _paint_parts(groups, triangles, values, size, default):
    """A UV-space map of each part's value (default for parts values does not name), grown six texels into the
    bake margin; texels no triangle covers are NaN."""
    import numpy as np
    painted = np.full((size, size), np.nan, dtype=np.float32)
    covered = np.zeros((size, size), dtype=bool)
    for group, uv in zip(groups, triangles):
        ys, xs = _triangle_texels(uv)
        inside = (ys >= 0) & (ys < size) & (xs >= 0) & (xs < size)
        painted[ys[inside], xs[inside]] = values.get(int(group), default)
        covered[ys[inside], xs[inside]] = True
    for _ in range(6):
        grown = covered.copy()
        for dy, dx in ((0, 1), (0, -1), (1, 0), (-1, 0)):
            shifted = np.roll(np.roll(covered, dy, 0), dx, 1)
            take = shifted & ~grown
            painted[take] = np.roll(np.roll(painted, dy, 0), dx, 1)[take]
            grown |= take
        covered = grown
    return painted


def match_brightness(low, retail, image, tolerance=1.15, strength=0.5, skip_surfaces=(), keep=None,
                     surface_strength=None):
    """Darken each part of the baked base colour that is brighter than the retail surface it replaces (Meshy
    lifts wood and leather well above the retail look). Parts are the retail materials nearest each low
    triangle; a part within `tolerance` of retail, or darker, is left alone. In game the recolour scales the
    authored texture by the same live/default palette brightness that lifts Classic's dark default texture, so
    matching the retail texture in full gives Classic's brightness; `strength` < 1 keeps some of Meshy's extra
    brightness (ratio ** strength). Retail surfaces in skip_surfaces (crystals the fit replaced with gems) are left
    out, so a part beside one matches the next nearest surface, and low polygons flagged in keep (the gems) keep
    their colour. surface_strength ({retail surface name: strength}) overrides strength for one part, so one
    material (a stone head) can go darker without the cord beside it. Returns {material: factor}."""
    import numpy as np
    size = image.size[0]
    pixels = np.array(image.pixels[:], dtype=np.float32).reshape(size, size, 4)
    groups, areas, centres, triangles = _retail_parts(low, retail, size, skip_surfaces, keep)
    samples = np.array([_luminance(_linear(pixels[y, x, :3])) for y, x in centres])
    factors = {}
    for index in set(groups.tolist()) - {-2}:
        material = retail.material_slots[index].material if 0 <= index < len(retail.material_slots) else None
        target = _retail_luminance(material)
        chosen = groups == index
        baked = float((samples[chosen] * areas[chosen]).sum() / max(areas[chosen].sum(), 1e-12))
        if target and baked > target * tolerance:
            own = (surface_strength or {}).get(material.name.split('.')[0], strength)
            factors[index] = (target / baked) ** own
    if not factors:
        return {}
    # Paint each triangle's factor into a UV-space map, grown into the bake margin, then scale the colour.
    scale = _paint_parts(groups, triangles, factors, size, 1.0)
    scale[np.isnan(scale)] = 1.0
    linear = _linear(pixels[..., :3]) * scale[..., None]
    pixels[..., :3] = np.where(linear <= 0.0031308, linear * 12.92, 1.055 * np.power(linear, 1 / 2.4) - 0.055)
    image.pixels[:] = pixels.ravel()
    image.save()
    return {retail.material_slots[i].material.name: round(f, 3) for i, f in factors.items()}
