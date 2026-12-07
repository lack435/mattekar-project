"""Import the remastered town banner paintings from their hash-verified source art.

Each painting is T_<surface> under /Game/Mattekar/Rendition/WorldArt/Signs/TownBanners/; the runtime
owner (AcTownBanners.cpp) puts it on the banner's own art slot. Run with the editor closed:

    UnrealEditor-Cmd.exe <uproject> -run=pythonscript -script=<repo>/ue/Tools/import_town_banners.py
"""
import hashlib
import json
from pathlib import Path

import unreal

SOURCE = Path(__file__).resolve().parents[1] / 'SourceArt/Mattekar/Rendition/WorldArt/Signs/TownBanners'
DEST = '/Game/Mattekar/Rendition/WorldArt/Signs/TownBanners'


def verified_files():
    """Every painting the provenance pins, after its sha256 matches."""
    record = json.loads((SOURCE / 'provenance.json').read_text())
    result = []
    for entry in record['files']:
        payload = SOURCE / entry['file']
        if hashlib.sha256(payload.read_bytes()).hexdigest() != entry['sha256']:
            raise RuntimeError('Promotion hash mismatch: ' + entry['file'])
        result.append((payload, 'T_' + entry['surface'][2:].upper()))
    return result


def import_painting(path, name):
    task = unreal.AssetImportTask()
    task.set_editor_property('filename', str(path))
    task.set_editor_property('destination_path', DEST)
    task.set_editor_property('destination_name', name)
    task.set_editor_property('automated', True)
    task.set_editor_property('replace_existing', True)
    task.set_editor_property('save', False)
    unreal.AssetToolsHelpers.get_asset_tools().import_asset_tasks([task])
    texture = unreal.load_asset(DEST + '/' + name)
    if not texture:
        raise RuntimeError('Painting import failed: ' + name)
    # sRGB colour with generated mips, capped at the art's size. A runtime banner mesh carries no
    # texture streaming data, so a streamed painting would stay at a blurred low mip: keep it resident.
    texture.set_editor_property('srgb', True)
    texture.set_editor_property('never_stream', True)
    texture.set_editor_property('max_texture_size', 1024)
    texture.set_editor_property('mip_gen_settings', unreal.TextureMipGenSettings.TMGS_FROM_TEXTURE_GROUP)
    texture.set_editor_property('compression_settings', unreal.TextureCompressionSettings.TC_DEFAULT)
    if not unreal.EditorAssetLibrary.save_loaded_asset(texture):
        raise RuntimeError('Failed saving ' + name)
    return texture


def build():
    files = verified_files()
    for path, name in files:
        import_painting(path, name)
    unreal.log('TOWN_BANNERS_IMPORT PASS: %d paintings saved' % len(files))


if __name__ == '__main__':
    build()
