"""Project-authored portal restriction glyphs (the world tooltip's no-summon / no-recall badges and their
strike bar): payload integrity and their editor import.

    py -m tools.interface_art.portal_glyphs            # check the promoted bytes
    (editor Python) portal_glyphs.import_textures()    # (re)import them as Texture2D, then
    (editor Python) portal_glyphs.scrub_textures()     # then strip local paths
"""
import sys
from pathlib import Path

from tools.interface_art import glyph_textures

SOURCE = Path(__file__).resolve().parents[2] / 'ue/SourceArt/Mattekar/UI/PortalGlyphs'
ASSET_ROOT = '/Game/Mattekar/UI/PortalGlyphs'
LABEL = 'Portal glyph'


def validate_source(source=SOURCE):
    return glyph_textures.validate_source(source, 'portal-restriction-glyphs', LABEL)


def texture_name(name):
    return 'T_PortalGlyph_' + name


def import_textures(source=SOURCE):
    """Import every glyph into ASSET_ROOT with the menu-bar glyphs' UI settings. Editor Python only."""
    return glyph_textures.import_textures(validate_source(source), source, ASSET_ROOT, texture_name, LABEL)


def scrub_textures(source=SOURCE):
    """Strip the dev box's paths from the imported glyphs (after import_textures)."""
    return glyph_textures.scrub_textures(validate_source(source), ASSET_ROOT, texture_name, LABEL)


def main():
    manifest = validate_source()
    print(f"portal glyphs: {len(manifest['textures'])} payloads match provenance.json")
    return 0


if __name__ == '__main__':
    sys.exit(main())
