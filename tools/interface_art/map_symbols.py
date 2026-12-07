"""Project-authored location symbols of the Map's world map (#4917 atlas look): integrity and editor import.

    py -m tools.interface_art.map_symbols            # check the promoted bytes
    (editor Python) map_symbols.import_textures()    # (re)import them as Texture2D, with no play session running,
    (editor Python) map_symbols.scrub_textures()     # then strip local paths
"""
import sys
from pathlib import Path

from tools.interface_art import glyph_textures

SOURCE = Path(__file__).resolve().parents[2] / 'ue/SourceArt/Mattekar/UI/MapSymbols'
ASSET_ROOT = '/Game/Mattekar/UI/MapSymbols'
LABEL = 'Map symbol'


def validate_source(source=SOURCE):
    return glyph_textures.validate_source(source, 'map-symbols', LABEL)


def texture_name(name):
    return 'T_MapSymbol_' + name


def import_textures(source=SOURCE):
    """Import every symbol into ASSET_ROOT with the UI settings. Editor Python only."""
    return glyph_textures.import_textures(validate_source(source), source, ASSET_ROOT, texture_name, LABEL)


def scrub_textures(source=SOURCE):
    """Strip the dev box's paths from the imported symbols (after import_textures)."""
    return glyph_textures.scrub_textures(validate_source(source), ASSET_ROOT, texture_name, LABEL)


def main():
    manifest = validate_source()
    print(f"map symbols: {len(manifest['textures'])} payloads match provenance.json")
    return 0


if __name__ == '__main__':
    sys.exit(main())
