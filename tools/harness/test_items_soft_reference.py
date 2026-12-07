"""Blurred reference renders for imagegen (tools/items/soft_reference.py)."""
import tempfile
import unittest
from pathlib import Path

# The item pipeline is a content tool (Pillow, in tools/harness/requirements.txt); skip cleanly
# where it is not installed rather than fail to import.
try:
    from PIL import Image
    _HAVE_PILLOW = True
except ImportError:
    _HAVE_PILLOW = False
if _HAVE_PILLOW:  # outside the guard: a broken project import must fail, not skip
    from tools.items import soft_reference


@unittest.skipUnless(_HAVE_PILLOW, 'Pillow unavailable (the item pipeline is a content tool)')
class SoftReferenceTest(unittest.TestCase):
    def test_each_render_gets_a_blurred_copy_on_black_and_reruns_skip_the_copies(self):
        with tempfile.TemporaryDirectory() as folder:
            refs = Path(folder)
            render = Image.new('RGBA', (256, 256), (0, 0, 0, 0))
            render.paste((200, 120, 40, 255), (96, 96, 160, 160))
            render.save(refs / '0x02000001_front.png')

            written = soft_reference.soften(refs)
            self.assertEqual(written, [refs / '0x02000001_front_soft.png'])
            soft = Image.open(written[0])
            self.assertEqual((soft.mode, soft.size), ('RGB', (256, 256)))
            self.assertEqual(soft.getpixel((0, 0)), (0, 0, 0))
            self.assertGreater(soft.getpixel((128, 128))[0], 190)
            # The hard edge is gone: just outside the square picks up its colour, just inside loses some.
            self.assertGreater(soft.getpixel((94, 128))[0], 20)
            self.assertLess(soft.getpixel((97, 128))[0], 190)

            self.assertEqual(soft_reference.soften(refs), written)
            self.assertFalse((refs / '0x02000001_front_soft_soft.png').exists())

    def test_renders_nothing_only_when_every_view_is_blank(self):
        with tempfile.TemporaryDirectory() as folder:
            refs = Path(folder)
            self.assertFalse(soft_reference.renders_nothing(refs))
            # A fully transparent placeholder: its soft copies are opaque black and must not count as visible.
            Image.new('RGBA', (64, 64), (0, 0, 0, 0)).save(refs / '0x02000001_front.png')
            Image.new('RGBA', (64, 64), (0, 0, 0, 0)).save(refs / '0x02000001_left.png')
            soft_reference.soften(refs)
            self.assertTrue(soft_reference.renders_nothing(refs))
            # A flat card edge-on is blank in one view and visible in another.
            visible = Image.new('RGBA', (64, 64), (0, 0, 0, 0))
            visible.putpixel((10, 10), (200, 120, 40, 255))
            visible.save(refs / '0x02000001_front.png')
            self.assertFalse(soft_reference.renders_nothing(refs))


if __name__ == '__main__':
    unittest.main()
