"""retail_mesh.surface_map: a variant Setup reuses a base payload only when it draws the same geometry, with the
base's surfaces or a one-to-one renaming of them."""
import json
import struct
import tempfile
import unittest
from pathlib import Path

from tools.items import retail_mesh

# Painting test textures needs Pillow (tools/harness/requirements.txt); where it is not installed, the
# geometry and solid-colour tests run without it.
try:
    import PIL  # noqa: F401
    _HAVE_PILLOW = True
except ImportError:
    _HAVE_PILLOW = False
_NEEDS_PILLOW = unittest.skipUnless(_HAVE_PILLOW, 'Pillow unavailable (the item pipeline is a content tool)')


def _export(folder, name, parts, indices=None):
    """Write a minimal datpipe-style Setup glTF: one primitive per (surface, points), with uint16 indices
    for every primitive when given."""
    blob = b''
    document = {'buffers': [{'uri': f'{name}.bin'}], 'bufferViews': [], 'accessors': [], 'materials': [],
                'meshes': [{'primitives': []}]}
    for surface, points in parts:
        document['bufferViews'].append({'buffer': 0, 'byteOffset': len(blob), 'byteLength': 12 * len(points)})
        document['accessors'].append({'bufferView': len(document['bufferViews']) - 1, 'count': len(points)})
        document['materials'].append({'name': surface})
        primitive = {'attributes': {'POSITION': len(document['accessors']) - 1},
                     'material': len(document['materials']) - 1}
        blob += b''.join(struct.pack('<3f', *p) for p in points)
        if indices is not None:
            document['bufferViews'].append({'buffer': 0, 'byteOffset': len(blob), 'byteLength': 2 * len(indices)})
            document['accessors'].append({'bufferView': len(document['bufferViews']) - 1, 'count': len(indices),
                                          'componentType': 5123})
            primitive['indices'] = len(document['accessors']) - 1
            blob += b''.join(struct.pack('<H', i) for i in indices)
        document['meshes'][0]['primitives'].append(primitive)
    (folder / f'{name}.bin').write_bytes(blob)
    (folder / f'{name}.gltf').write_text(json.dumps(document))
    return folder / f'{name}.gltf'


def _paint(gltf, colors):
    """Give each named material of an _export a 4x4 base colour texture of one RGBA colour, as datpipe exports them
    (textures/<id>.png beside the glTF); a material whose colour is a list gets the texels in that order, cycled."""
    from PIL import Image
    document = json.loads(gltf.read_text())
    (gltf.parent / 'textures').mkdir(exist_ok=True)
    document['images'], document['textures'] = [], []
    for material in document['materials']:
        color = colors[material['name']]
        uri = f'textures/{gltf.stem}_{material["name"]}.png'
        image = Image.new('RGBA', (4, 4))
        texels = color if isinstance(color, list) else [color]
        image.putdata([texels[i % len(texels)] for i in range(16)])
        image.save(gltf.parent / uri)
        document['images'].append({'uri': uri})
        document['textures'].append({'source': len(document['images']) - 1, 'sampler': 0})
        material['pbrMetallicRoughness'] = {'baseColorTexture': {'index': len(document['textures']) - 1}}
    gltf.write_text(json.dumps(document))
    return gltf


BLADE = [(0.0, 0.0, 0.0), (0.02, 0.0, 0.5), (-0.02, 0.0, 0.5)]
GRIP = [(0.0, 0.0, -0.1), (0.01, 0.0, 0.0), (-0.01, 0.0, 0.0)]


class RetailMeshTests(unittest.TestCase):
    def setUp(self):
        self.folder = Path(tempfile.mkdtemp())

    def test_same_mesh_in_any_vertex_or_part_order(self):
        base = _export(self.folder, 'base', [('surface_a', BLADE), ('surface_b', GRIP)])
        variant = _export(self.folder, 'variant', [('surface_b', GRIP[::-1]), ('surface_a', BLADE[::-1])])
        self.assertEqual(retail_mesh.surface_map(variant, base), {})

    def test_moved_vertex_is_a_different_mesh(self):
        base = _export(self.folder, 'base', [('surface_a', BLADE), ('surface_b', GRIP)])
        longer = _export(self.folder, 'longer', [('surface_a', BLADE[:2] + [(-0.02, 0.0, 0.6)]), ('surface_b', GRIP)])
        self.assertIsNone(retail_mesh.surface_map(longer, base))

    def test_another_surface_family_maps_part_for_part(self):
        # The Weeping set: the same parts drawn with a parallel family of surfaces.
        base = _export(self.folder, 'base', [('surface_0x08000AA9', BLADE), ('surface_0x08000206', GRIP)])
        variant = _export(self.folder, 'variant', [('surface_0x0800058F', GRIP), ('surface_0x0800058D', BLADE)])
        self.assertEqual(retail_mesh.surface_map(variant, base),
                         {'0x0800058D': '0x08000AA9', '0x0800058F': '0x08000206'})
        # One surface renamed, the other kept: only the rename is listed.
        partly = _export(self.folder, 'partly', [('surface_0x08000AA9', BLADE), ('surface_0x0800058F', GRIP)])
        self.assertEqual(retail_mesh.surface_map(partly, base), {'0x0800058F': '0x08000206'})

    def test_a_renaming_that_is_not_one_to_one_is_refused(self):
        base = _export(self.folder, 'base', [('surface_a', BLADE), ('surface_b', GRIP)])
        merged = _export(self.folder, 'merged', [('surface_c', BLADE), ('surface_c', GRIP)])
        self.assertIsNone(retail_mesh.surface_map(merged, base))
        # The reverse: one variant surface over two base surfaces would leave a base surface unnamed.
        split = _export(self.folder, 'split', [('surface_c', BLADE), ('surface_d', GRIP)])
        self.assertIsNone(retail_mesh.surface_map(base, merged))
        self.assertEqual(retail_mesh.surface_map(split, base), {'c': 'a', 'd': 'b'})

    def test_two_parts_of_one_shape_are_not_guessed(self):
        base = _export(self.folder, 'base', [('surface_a', BLADE), ('surface_b', BLADE)])
        renamed = _export(self.folder, 'renamed', [('surface_c', BLADE), ('surface_d', BLADE)])
        same = _export(self.folder, 'same', [('surface_b', BLADE), ('surface_a', BLADE)])
        self.assertIsNone(retail_mesh.surface_map(renamed, base))
        self.assertEqual(retail_mesh.surface_map(same, base), {})

    def test_same_vertices_joined_differently_is_a_different_mesh(self):
        quad = [(0.0, 0.0, 0.0), (1.0, 0.0, 0.0), (1.0, 0.0, 1.0), (0.0, 0.0, 1.0)]
        one_diagonal = _export(self.folder, 'one', [('surface_a', quad)], indices=[0, 1, 2, 0, 2, 3])
        other_diagonal = _export(self.folder, 'other', [('surface_a', quad)], indices=[0, 1, 3, 1, 2, 3])
        same_diagonal = _export(self.folder, 'same', [('surface_a', quad)], indices=[2, 0, 1, 3, 2, 0])
        self.assertIsNone(retail_mesh.surface_map(other_diagonal, one_diagonal))
        self.assertEqual(retail_mesh.surface_map(same_diagonal, one_diagonal), {})

    @_NEEDS_PILLOW
    def test_a_mapped_surface_showing_another_hue_is_named(self):
        # An elemental sibling (#3291): the same parts, its crystal renamed and showing frost blue, not acid green; the
        # grip, renamed too, only darkens from one grey to another and has no hue to shift.
        base = _paint(_export(self.folder, 'acid', [('surface_0x08001089', BLADE), ('surface_0x08000206', GRIP)]),
                      {'surface_0x08001089': [(60, 170, 40, 255), (255, 255, 255, 255)],
                       'surface_0x08000206': (89, 100, 88, 255)})
        frost = _paint(_export(self.folder, 'frost', [('surface_0x0800108E', BLADE), ('surface_0x0800020A', GRIP)]),
                       {'surface_0x0800108E': [(50, 90, 200, 255), (0, 0, 0, 255)],
                        'surface_0x0800020A': (70, 68, 72, 255)})
        surfaces = retail_mesh.surface_map(frost, base)
        self.assertEqual(surfaces, {'0x0800108E': '0x08001089', '0x0800020A': '0x08000206'})
        [(variant, base_surface, variant_hue, base_hue, _)] = retail_mesh.tinted_pairs(frost, base, surfaces)
        self.assertEqual((variant, base_surface), ('0x0800108E', '0x08001089'))
        # The white and black texels pull neither hue.
        self.assertAlmostEqual(variant_hue, 224.0, places=1)
        self.assertAlmostEqual(base_hue, 110.77, places=1)

    @_NEEDS_PILLOW
    def test_a_look_alike_renaming_is_not_shifted(self):
        # The Weeping set: another family of surfaces whose textures look the same.
        base = _paint(_export(self.folder, 'base', [('surface_0x08000AA9', BLADE)]),
                      {'surface_0x08000AA9': (120, 40, 40, 255)})
        weeping = _paint(_export(self.folder, 'weeping', [('surface_0x0800058D', BLADE)]),
                         {'surface_0x0800058D': (122, 41, 39, 255)})
        self.assertEqual(retail_mesh.tinted_pairs(weeping, base, retail_mesh.surface_map(weeping, base)), [])

    def test_a_solid_colour_is_read_as_the_runtime_reads_it(self):
        # datpipe writes an untextured surface's colour bytes / 255; the runtime takes those bytes as sRGB levels, so
        # (0, 128, 255) has hue 210 (it would be 196 if the factor were taken as linear and encoded).
        gltf = _export(self.folder, 'solid', [('surface_0x08000001', BLADE)])
        document = json.loads(gltf.read_text())
        document['materials'][0]['pbrMetallicRoughness'] = {'baseColorFactor': [0.0, 128 / 255, 1.0, 1.0]}
        gltf.write_text(json.dumps(document))
        self.assertAlmostEqual(retail_mesh.surface_hues(gltf)['0x08000001'], 209.9, places=1)

    def test_a_grey_has_no_hue_and_transparent_texels_do_not_count(self):
        self.assertIsNone(retail_mesh.dominant_hue([(89, 100, 88, 255), (120, 120, 125, 255)]))
        self.assertIsNone(retail_mesh.dominant_hue([(220, 40, 60, 0)]))
        # The runtime's cutoffs: a near-black, nearly transparent texel weighs too little (6/255 x 1/255 < 1e-4) to
        # give a hue, though twice as opaque it does; opposing hues in equal measure cancel out.
        self.assertIsNone(retail_mesh.dominant_hue([(1, 0, 0, 6)]))
        self.assertAlmostEqual(retail_mesh.dominant_hue([(1, 0, 0, 12)]), 0.0, places=3)
        self.assertIsNone(retail_mesh.dominant_hue([(255, 0, 0, 255), (0, 255, 255, 255)]))
        self.assertAlmostEqual(retail_mesh.dominant_hue([(200, 30, 30, 255), (0, 0, 255, 0)]), 0.0, places=3)

    def test_an_empty_export_matches_nothing(self):
        empty = self.folder / 'empty.gltf'
        empty.write_text(json.dumps({'meshes': []}))
        self.assertIsNone(retail_mesh.surface_map(empty, empty))


if __name__ == '__main__':
    unittest.main()
