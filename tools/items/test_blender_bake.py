"""Blender regression: an imported image name must not select the brightness target.

Run outside the portable harness:
    blender -b --factory-startup --python-exit-code 1 -P tools/items/test_blender_bake.py
"""
import sys
import tempfile
import unittest
from pathlib import Path

import bpy

sys.path.insert(0, str(Path(__file__).resolve().parent))
import blender_bake


def textured_cube(image_name, value):
    bpy.ops.mesh.primitive_cube_add()
    cube = bpy.context.object
    cube.scale = (0.1, 0.2, 0.5)
    bpy.ops.object.transform_apply(location=False, rotation=False, scale=True)
    material = bpy.data.materials.new(image_name + '_material')
    material.use_nodes = True
    image = bpy.data.images.new(image_name, 4, 4, alpha=False)
    image.pixels[:] = [value, value, value, 1.0] * 16
    image.pack()
    tree = material.node_tree
    node = tree.nodes.new('ShaderNodeTexImage')
    node.image = image
    tree.links.new(node.outputs['Color'], tree.nodes.get('Principled BSDF').inputs['Base Color'])
    cube.data.materials.append(material)
    return cube


class BakedImageOwnershipTests(unittest.TestCase):
    def setUp(self):
        bpy.ops.wm.read_factory_settings(use_empty=True)
        self.directory = tempfile.TemporaryDirectory(prefix='mattekar-item-bake-')
        self.addCleanup(self.directory.cleanup)
        self.addCleanup(lambda: bpy.ops.wm.read_factory_settings(use_empty=True))

    def check_source_name(self, image_name):
        directory = Path(self.directory.name)
        textured_cube(image_name, 0.8)
        source_path = directory / 'source.glb'
        bpy.ops.export_scene.gltf(filepath=str(source_path), export_format='GLB', use_selection=True)
        bpy.ops.wm.read_factory_settings(use_empty=True)
        bpy.ops.import_scene.gltf(filepath=str(source_path))
        high = bpy.context.object
        source_image = bpy.data.images[image_name]
        source_pixels = tuple(source_image.pixels)
        retail = textured_cube('retail', 0.2)
        low = high.copy()
        low.data = high.data.copy()
        bpy.context.scene.collection.objects.link(low)

        image = blender_bake.bake(high, low, 32, str(directory), 1.0)
        base_color = low.data.materials[0].node_tree.nodes.get('Principled BSDF').inputs['Base Color']
        self.assertEqual(base_color.links[0].from_node.image, image)
        self.assertNotEqual(image, source_image)
        if image_name == 'base_color':
            self.assertNotEqual(image.name, 'base_color')
        before = tuple(image.pixels)
        brightness = blender_bake.match_brightness(low, retail, image)
        self.assertTrue(brightness)
        self.assertTrue(all(0 < factor < 1 for factor in brightness.values()))
        self.assertLess(sum(image.pixels), sum(before))
        self.assertEqual(tuple(source_image.pixels), source_pixels)

        saved = bpy.data.images.load(str(directory / 'base_color.png'), check_existing=False)
        self.assertLess(sum(saved.pixels), sum(before))
        bpy.ops.object.select_all(action='DESELECT')
        low.select_set(True)
        exported = directory / 'aligned.glb'
        bpy.ops.export_scene.gltf(filepath=str(exported), export_format='GLB', use_selection=True)
        self.assertGreater(exported.stat().st_size, 0)

    def baked_pair(self, source=0.8, retail_value=0.2):
        textured_cube('source_color', source)
        high = bpy.context.object
        retail = textured_cube('retail', retail_value)
        low = high.copy()
        low.data = high.data.copy()
        bpy.context.scene.collection.objects.link(low)
        return low, retail, blender_bake.bake(high, low, 32, self.directory.name, 1.0)

    def test_keep_uv_bakes_onto_the_low_mesh_own_layout(self):
        # A model Meshy remeshed and textured itself keeps its UV layout (#4194): no fresh unwrap.
        textured_cube('source_color', 0.8)
        high = bpy.context.object
        low = high.copy()
        low.data = high.data.copy()
        bpy.context.scene.collection.objects.link(low)
        layout = [tuple(loop.uv) for loop in low.data.uv_layers.active.data]
        image = blender_bake.bake(high, low, 32, self.directory.name, 1.0, keep_uv=True)
        self.assertEqual([tuple(loop.uv) for loop in low.data.uv_layers.active.data], layout)
        self.assertGreater(sum(image.pixels[0::4]) / (len(image.pixels) // 4), 0.3)

    def test_full_strength_matches_retail_brightness(self):
        low, retail, image = self.baked_pair()
        half = blender_bake.match_brightness(low, retail, image, strength=0.5)
        low, retail, image = self.baked_pair()
        full = blender_bake.match_brightness(low, retail, image, strength=1.0)
        # One retail material each; the second pair's material gets a .001 name.
        (half_factor,), (full_factor,) = half.values(), full.values()
        self.assertLess(full_factor, half_factor)
        self.assertAlmostEqual(full_factor, half_factor ** 2, places=2)

    def test_a_surface_strength_overrides_the_item_strength(self):
        low, retail, image = self.baked_pair()
        full = blender_bake.match_brightness(low, retail, image, strength=1.0)
        low, retail, image = self.baked_pair()
        own = blender_bake.match_brightness(low, retail, image, strength=0.5,
                                            surface_strength={'retail_material': 1.0, 'elsewhere': 0.1})
        (full_factor,), (own_factor,) = full.values(), own.values()
        self.assertAlmostEqual(own_factor, full_factor, places=2)

    def test_roughness_scale_makes_the_bake_glossier(self):
        low, _, _ = self.baked_pair()
        bsdf = low.data.materials[0].node_tree.nodes.get('Principled BSDF')
        image = bsdf.inputs['Roughness'].links[0].from_node.image
        before = sum(image.pixels[0::4]) / (len(image.pixels) // 4)
        after = blender_bake.scale_roughness(low, 0.4)
        self.assertAlmostEqual(after, min(before * 0.4, 1.0), places=2)
        saved = bpy.data.images.load(str(Path(self.directory.name) / 'roughness.png'), check_existing=False)
        self.assertAlmostEqual(sum(saved.pixels[0::4]) / (len(saved.pixels) // 4), after, places=2)

    def test_surface_metallic_sets_only_the_named_surface(self):
        low, retail, _ = self.baked_pair()
        image = low.data.materials[0].node_tree.nodes.get('Principled BSDF').inputs['Metallic'].links[0].from_node.image
        before = tuple(image.pixels)
        self.assertEqual(blender_bake.set_surface_metallic(low, retail, {'elsewhere': 0.7}), {})
        self.assertEqual(tuple(image.pixels), before)
        self.assertEqual(blender_bake.set_surface_metallic(low, retail, {'retail_material': 0.7}), {'retail_material': 0.7})
        # Every texel the cube's faces cover (and their margin) now holds the value; the rest keep the bake's.
        saved = bpy.data.images.load(str(Path(self.directory.name) / 'metallic.png'), check_existing=False)
        values = [round(v, 2) for v in saved.pixels[0::4]]
        self.assertGreater(values.count(0.7), len(values) // 2)
        self.assertTrue(all(v in (0.7, round(before[0], 2)) for v in values))

    def test_darken_scales_a_part_that_brightness_matching_leaves(self):
        # Baked as bright as retail: the brightness match leaves it, darkening does not.
        low, retail, image = self.baked_pair(source=0.5, retail_value=0.5)
        self.assertEqual(blender_bake.match_brightness(low, retail, image, strength=5.0), {})
        before = blender_bake._linear(max(image.pixels[0::4]))
        self.assertEqual(blender_bake.darken_surfaces(low, retail, image, {'elsewhere': 0.5}), {})
        self.assertEqual(blender_bake.darken_surfaces(low, retail, image, {'retail_material': 0.5}),
                         {'retail_material': 0.5})
        saved = bpy.data.images.load(str(Path(self.directory.name) / 'base_color.png'), check_existing=False)
        after = blender_bake._linear(max(saved.pixels[0::4]))
        self.assertAlmostEqual(after / before, 0.5, places=1)

    def test_ordinary_source_image(self):
        self.check_source_name('source_color')

    def test_source_image_named_base_color(self):
        self.check_source_name('base_color')


if __name__ == '__main__':
    suite = unittest.defaultTestLoader.loadTestsFromTestCase(BakedImageOwnershipTests)
    if not unittest.TextTestRunner(verbosity=2).run(suite).wasSuccessful():
        raise RuntimeError('Item bake regression failed')
