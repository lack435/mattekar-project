"""Promoted menu-bar glyph integrity (#2247)."""
import shutil
import tempfile
import unittest
from pathlib import Path

from tools.interface_art import menu_bar_icons as icons


class MenuBarIconsTests(unittest.TestCase):
    def test_every_glyph_matches_its_digest(self):
        manifest = icons.validate_source()
        self.assertEqual([glyph['name'] for glyph in manifest['textures']],
                         ['Inventory', 'Character', 'Magic', 'Social', 'Journal', 'Map', 'EditHud', 'System'])
        self.assertEqual(icons.texture_path('Map'),
                         '/Game/Mattekar/UI/MenuBarIcons/T_MenuBar_Map.T_MenuBar_Map')

    def test_changed_pixels_are_rejected(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            shutil.copytree(icons.SOURCE, root, dirs_exist_ok=True)
            (root / 'map_64.png').write_bytes(b'wrong art')
            with self.assertRaisesRegex(ValueError, 'hash mismatch'):
                icons.validate_source(root)


if __name__ == '__main__':
    unittest.main()
