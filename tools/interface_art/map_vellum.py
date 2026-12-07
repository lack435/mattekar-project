"""Project-authored vellum layers of the Map's dungeon page (ADR 0058 lookdev): integrity and editor import.

    py -m tools.interface_art.map_vellum            # check the promoted bytes
    (editor Python) map_vellum.import_textures()    # (re)import them as Texture2D, then
    (editor Python) map_vellum.scrub_textures()     # then strip local paths
"""
import sys
from pathlib import Path

from tools.interface_art import glyph_textures

SOURCE = Path(__file__).resolve().parents[2] / 'ue/SourceArt/Mattekar/UI/MapVellum'
ASSET_ROOT = '/Game/Mattekar/UI/MapVellum'
LABEL = 'Map vellum layer'


def validate_source(source=SOURCE):
    return glyph_textures.validate_source(source, 'map-vellum', LABEL)


def texture_name(name):
    return 'T_MapVellum_' + name


def texture_path(name):
    return f'{ASSET_ROOT}/{texture_name(name)}.{texture_name(name)}'


def import_textures(source=SOURCE):
    """Import both layers into ASSET_ROOT with the UI settings (the fibre wraps). Editor Python only."""
    return glyph_textures.import_textures(validate_source(source), source, ASSET_ROOT, texture_name, LABEL)


def scrub_textures(source=SOURCE):
    """Strip the dev box's paths from the imported layers (after import_textures)."""
    return glyph_textures.scrub_textures(validate_source(source), ASSET_ROOT, texture_name, LABEL)


def main():
    manifest = validate_source()
    print(f"map vellum: {len(manifest['textures'])} payloads match provenance.json")
    return 0


if __name__ == '__main__':
    sys.exit(main())
