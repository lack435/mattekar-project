"""Hemi-octahedral impostor geometry shared by the bake, the card mesh and the material.

Pure Python, importable without the editor. The HLSL in `tree_impostor_material.py`
repeats the same three mappings (decode, encode, basis); keep them in step.
"""
import json
import math
import struct

FRAMES = 8           # frames per atlas side; the grid samples k/(FRAMES-1) so it includes
                     # the horizon (atlas border) and brackets the zenith.
ATLAS_PX = 1024      # atlas side; FRAMES must divide it (128 px per frame)
SUPERSAMPLE = 4      # capture resolution per atlas texel; coverage is the covered fraction
SCREEN_SIZE = 0.06   # switch size for a card appended after the chain (--append); by
                     # default the card replaces the last crown LOD at that LOD's size


def normalize(v):
    length = math.sqrt(sum(c * c for c in v))
    return tuple(c / length for c in v)


def cross(a, b):
    return (a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0])


def dot(a, b):
    return sum(x * y for x, y in zip(a, b))


def decode(u, v):
    """Atlas cell coordinates in [0, 1] to a unit direction on the upper hemisphere."""
    px, py = u * 2 - 1, v * 2 - 1
    x, y = (px + py) * 0.5, (px - py) * 0.5
    return normalize((x, y, 1 - abs(x) - abs(y)))


def encode(d):
    """Unit direction to atlas cell coordinates; below-horizon directions clamp up."""
    x, y, z = d[0], d[1], max(d[2], 0.0)
    scale = abs(x) + abs(y) + abs(z)
    x, y = x / scale, y / scale
    return ((x + y) * 0.5 + 0.5, (x - y) * 0.5 + 0.5)


def frame_direction(i, j, frames=FRAMES):
    return decode(i / (frames - 1), j / (frames - 1))


def basis(d):
    """Image right and up axes of a view along -d: right = d x hint, up = right x d.

    In Unreal's left-handed frame a rotator built from forward -d and up `up` has
    right vector `right`; the bake asserts that before it captures anything.
    """
    hint = (0.0, 1.0, 0.0) if abs(d[2]) > 0.999 else (0.0, 0.0, 1.0)
    right = normalize(cross(d, hint))
    return right, cross(right, d)


def project(p, d):
    """Image-plane offset (right, down) of a local point `p`, relative to the impostor
    centre, in the frame captured along -d. Callers divide by the sphere diameter and
    add 0.5 to get that frame's UV."""
    right, up = basis(d)
    return dot(p, right), -dot(p, up)


def quad_glb(center_m, half_size_m=0.01):
    """A two-triangle card as a binary glTF, authored tiny at the sphere centre.

    The material turns and stretches it to the bounding sphere in the vertex shader,
    so the authored quad must not widen the mesh bounds: it is 2 cm across. glTF is
    Y-up and metres; Interchange maps glTF (x, y, z) to Unreal (x, z, y) cm. UV0 is
    the card corner: u right, v down.
    """
    cx, cy, cz = center_m
    h = half_size_m
    corners = [(-h, h, 0.0, 0.0), (h, h, 1.0, 0.0), (h, -h, 1.0, 1.0), (-h, -h, 0.0, 1.0)]
    positions = b''.join(struct.pack('<fff', cx + x, cz + z, cy) for x, z, _, _ in corners)
    normals = b''.join(struct.pack('<fff', 0.0, 0.0, 1.0) for _ in corners)
    uvs = b''.join(struct.pack('<ff', u, v) for _, _, u, v in corners)
    indices = struct.pack('<6H', 0, 1, 2, 0, 2, 3)
    blobs = [positions, normals, uvs, indices]
    views, offset = [], 0
    for blob in blobs:
        views.append({'buffer': 0, 'byteOffset': offset, 'byteLength': len(blob)})
        offset += len(blob)
    xs = [cx + x for x, _, _, _ in corners]
    ys = [cz + z for _, z, _, _ in corners]
    doc = {
        'asset': {'version': '2.0', 'generator': 'mattekar tree_impostor'},
        'scene': 0, 'scenes': [{'nodes': [0]}],
        'nodes': [{'mesh': 0, 'name': 'impostor_card'}],
        'meshes': [{'name': 'impostor_card', 'primitives': [{
            'attributes': {'POSITION': 0, 'NORMAL': 1, 'TEXCOORD_0': 2},
            'indices': 3, 'mode': 4}]}],
        'accessors': [
            {'bufferView': 0, 'componentType': 5126, 'count': 4, 'type': 'VEC3',
             'min': [min(xs), min(ys), cy], 'max': [max(xs), max(ys), cy]},
            {'bufferView': 1, 'componentType': 5126, 'count': 4, 'type': 'VEC3'},
            {'bufferView': 2, 'componentType': 5126, 'count': 4, 'type': 'VEC2'},
            {'bufferView': 3, 'componentType': 5123, 'count': 6, 'type': 'SCALAR'}],
        'bufferViews': views,
        'buffers': [{'byteLength': offset}],
    }
    body = b''.join(blobs)
    header = json.dumps(doc, separators=(',', ':')).encode('ascii')
    header += b' ' * (-len(header) % 4)
    body += b'\0' * (-len(body) % 4)
    total = 12 + 8 + len(header) + 8 + len(body)
    return (struct.pack('<4sII', b'glTF', 2, total)
            + struct.pack('<II', len(header), 0x4E4F534A) + header
            + struct.pack('<II', len(body), 0x004E4942) + body)
