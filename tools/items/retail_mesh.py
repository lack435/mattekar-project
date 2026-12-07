"""Retail Setup geometry read from a datpipe glTF export, to tell whether two Setups draw the same mesh.

Elemental and named variants of a weapon (Flaming Tachi, Frost Spear) are separate Setups with the base's
exact geometry, and usually its surfaces; their look comes from palettes and particle emitters applied at run
time. Such a variant can reuse its base's Remastered payload. Some (the Weeping set) draw the same geometry with
a parallel family of surfaces instead; their registration carries the surface map. A mapped surface can show another
texture than the base's (an elemental sibling's crystal); AcItemReplacement then turns the payload's pixels of the
base texture's hue to the variant's, and tinted_pairs names those pairs.
"""
import colorsys
import json
import math
import struct
from pathlib import Path


_INDEX_FORMATS = {5121: '<B', 5123: '<H', 5125: '<I'}

# AcSurfaceTintHueShift in AcItemReplacement.cpp: mapped surfaces whose dominant hues lie farther apart (degrees) are
# shifted.
HUE_SHIFT = 15.0
# AcClearHueSaturation in AcItemReplacementSwap.cpp: a texture less saturated than this has no hue to shift.
CLEAR_HUE_SATURATION = 0.15
# UE_KINDA_SMALL_NUMBER, FindDominantHue's cutoff for no weight at all and for opposing hues that cancel out.
_NO_HUE_EPSILON = 1e-4


def _read(document, blob, accessor_index, fmt, width):
    accessor = document['accessors'][accessor_index]
    view = document['bufferViews'][accessor['bufferView']]
    offset = view.get('byteOffset', 0) + accessor.get('byteOffset', 0)
    stride = view.get('byteStride', width)
    return [struct.unpack_from(fmt, blob, offset + i * stride) for i in range(accessor['count'])]


def parts(gltf_path):
    """[(surface name, sorted vertex positions, sorted triangles)] for each primitive of a datpipe Setup
    export; a triangle is its three corner positions, sorted, so connectivity compares independent of
    vertex order."""
    path = Path(gltf_path)
    document = json.loads(path.read_text())
    if not document.get('buffers') or not document.get('meshes'):
        return []
    blob = (path.parent / document['buffers'][0]['uri']).read_bytes()
    out = []
    for mesh in document['meshes']:
        for primitive in mesh['primitives']:
            positions = _read(document, blob, primitive['attributes']['POSITION'], '<3f', 12)
            corners = list(range(len(positions)))
            if 'indices' in primitive:
                kind = document['accessors'][primitive['indices']]['componentType']
                fmt = _INDEX_FORMATS[kind]
                corners = [i for (i,) in _read(document, blob, primitive['indices'], fmt, struct.calcsize(fmt))]
            triangles = sorted(tuple(sorted(positions[i] for i in corners[k:k + 3]))
                               for k in range(0, len(corners) - 2, 3))
            material = document['materials'][primitive['material']]['name'] if 'material' in primitive else ''
            out.append((material, sorted(positions), triangles))
    return sorted(out, key=lambda part: (part[0], len(part[1]), part[2]))


def _surface_id(name):
    """The retail Surface id ("0x08000AA9") a datpipe material name ("surface_0x08000AA9") stands for."""
    return name.removeprefix('surface_')


def surface_map(variant_path, base_path):
    """How a variant Setup draws its base's mesh: {variant surface: base surface} for each surface the variant
    renames, empty when it uses the base's own surfaces, or None when the geometry differs. The parts pair up by
    vertex positions and triangles, exactly (a variant reuses its base's mesh data, so its export is
    bit-identical rather than merely close), and the renaming must be one-to-one: the payload's gem tags and
    recolour ranges are keyed by the base's surfaces, so each variant surface must stand for exactly one."""
    variant, base = parts(variant_path), parts(base_path)
    if not variant or len(variant) != len(base):
        return None
    by_shape = {}
    for surface, positions, triangles in base:
        by_shape.setdefault((tuple(positions), tuple(triangles)), []).append(surface)
    pairs = {}
    for surface, positions, triangles in variant:
        candidates = by_shape.get((tuple(positions), tuple(triangles)))
        if not candidates:
            return None
        # Two base parts of one shape pair only with the variant surfaces of the same names: which one a renamed
        # part stands for would be a guess.
        if len(candidates) > 1 and surface not in candidates:
            return None
        paired = surface if surface in candidates else candidates[0]
        candidates.remove(paired)
        if pairs.setdefault(surface, paired) != paired:
            return None
    if len(set(pairs.values())) != len(pairs):
        return None
    return {_surface_id(v): _surface_id(b) for v, b in sorted(pairs.items()) if v != b}


def dominant_hue(texels):
    """The dominant hue (degrees, 0..360) of sRGB (r, g, b, a) texels, or None when they have no clear hue, as
    AcItemReplacement::FindDominantHue computes it: HSV over the sRGB values, hues averaged round the circle, each
    texel weighted by its saturation, value and alpha."""
    weights = saturation = x = y = 0.0
    for r, g, b, a in texels:
        h, s, v = colorsys.rgb_to_hsv(r / 255.0, g / 255.0, b / 255.0)
        weight = a / 255.0 * v
        weights += weight
        saturation += weight * s
        x += weight * s * math.cos(2 * math.pi * h)
        y += weight * s * math.sin(2 * math.pi * h)
    if (weights <= _NO_HUE_EPSILON or saturation / weights < CLEAR_HUE_SATURATION
            or math.hypot(x, y) <= _NO_HUE_EPSILON):
        return None
    return math.degrees(math.atan2(y, x)) % 360.0


def _texels(image_path):
    from PIL import Image
    with Image.open(image_path) as image:
        data = image.convert('RGBA').tobytes()
    return [tuple(data[i:i + 4]) for i in range(0, len(data), 4)]


def surface_hues(gltf_path):
    """{surface id: dominant hue or None} of each material of a datpipe Setup export: its base colour texture's, or its
    base colour factor's when it has no texture (datpipe writes the surface's colour bytes / 255 there, which the
    runtime reads as sRGB levels, so they are taken back as levels)."""
    path = Path(gltf_path)
    document = json.loads(path.read_text())
    textures, images = document.get('textures', []), document.get('images', [])
    hues = {}
    for material in document.get('materials', []):
        pbr = material.get('pbrMetallicRoughness', {})
        if 'baseColorTexture' in pbr:
            uri = images[textures[pbr['baseColorTexture']['index']]['source']]['uri']
            hues[_surface_id(material['name'])] = dominant_hue(_texels(path.parent / uri))
        elif 'baseColorFactor' in pbr:
            hues[_surface_id(material['name'])] = dominant_hue(
                [tuple(round(255.0 * c) for c in pbr['baseColorFactor'][:3]) + (255,)])
    return hues


def tinted_pairs(variant_path, base_path, surfaces):
    """[(variant surface, base surface, variant hue, base hue, shift)] for each pair of a surface map whose surfaces
    both have a clear hue and whose hues lie more than HUE_SHIFT apart: the alias turns the payload's pixels of the
    base's hue to the variant's. A pair missing a colour, or a hue, on either side is left out."""
    variant, base = surface_hues(variant_path), surface_hues(base_path)
    tinted = []
    for variant_surface, base_surface in sorted(surfaces.items()):
        variant_hue, base_hue = variant.get(variant_surface), base.get(base_surface)
        if variant_hue is None or base_hue is None:
            continue
        shift = abs((variant_hue - base_hue + 180.0) % 360.0 - 180.0)
        if shift > HUE_SHIFT:
            tinted.append((variant_surface, base_surface, variant_hue, base_hue, shift))
    return tinted
