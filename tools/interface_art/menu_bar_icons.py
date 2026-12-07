"""Project-authored HUD menu-bar glyphs (#2247): payload integrity and their editor import.

    py -m tools.interface_art.menu_bar_icons            # check the promoted bytes
    (editor Python) menu_bar_icons.import_textures()    # (re)import them as Texture2D, then
    (editor Python) menu_bar_icons.scrub_textures()     # then strip local paths
"""
import sys
from pathlib import Path

from tools.interface_art import glyph_textures

SOURCE = Path(__file__).resolve().parents[2] / 'ue/SourceArt/Mattekar/UI/MenuBarIcons'
ASSET_ROOT = '/Game/Mattekar/UI/MenuBarIcons'
LABEL = 'Menu-bar glyph'


def validate_source(source=SOURCE):
    return glyph_textures.validate_source(source, 'menu-bar-icons', LABEL)


def texture_name(name):
    return 'T_MenuBar_' + name


def texture_path(name):
    return f'{ASSET_ROOT}/{texture_name(name)}.{texture_name(name)}'


def import_textures(source=SOURCE):
    """Import every glyph into ASSET_ROOT with the drag marks' UI settings. Editor Python only."""
    return glyph_textures.import_textures(validate_source(source), source, ASSET_ROOT, texture_name, LABEL)


def scrub_textures(source=SOURCE):
    """Strip the dev box's paths from the imported glyphs (after import_textures)."""
    return glyph_textures.scrub_textures(validate_source(source), ASSET_ROOT, texture_name, LABEL)


def main():
    manifest = validate_source()
    print(f"menu-bar glyphs: {len(manifest['textures'])} payloads match provenance.json")
    return 0


if __name__ == '__main__':
    sys.exit(main())
