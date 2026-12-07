"""Import the remastered shop sign paintings from their hash-verified source art.

Each painting is T_<face texture> under /Game/Mattekar/Rendition/WorldArt/Signs/ShopSigns/; the runtime
owner (AcHoltburgGrocerSign.cpp) binds it to the oak sign's paint face, the Painting parameter of
/Game/Mattekar/Rendition/Holtburg/Grocer/M_Sign_paint. Two steps:

1. With the editor closed, import the paintings:
       UnrealEditor-Cmd.exe <uproject> -run=pythonscript -script=<repo>/ue/Tools/import_shop_signs.py
2. Only when the paint master itself changes, rebuild it in a running editor (the shader-map guard needs
   rendering resources a commandlet never creates):
       py "<repo>/ue/Tools/import_shop_signs.py" material
"""
import hashlib
import json
from pathlib import Path
import sys

import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))

SOURCE = Path(__file__).resolve().parents[1] / 'SourceArt/Mattekar/Rendition/WorldArt/Signs/ShopSigns'
DEST = '/Game/Mattekar/Rendition/WorldArt/Signs/ShopSigns'


def verified_files():
    """Every painting the provenance pins, after its sha256 matches."""
    record = json.loads((SOURCE / 'provenance.json').read_text(encoding='ascii'))
    result = []
    for entry in record['files']:
        payload = SOURCE / entry['file']
        if hashlib.sha256(payload.read_bytes()).hexdigest() != entry['sha256']:
            raise RuntimeError('Promotion hash mismatch: ' + entry['file'])
        result.append((payload, 'T_' + entry['face_texture'][2:].upper()))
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
    # sRGB colour with generated mips, capped at the art's size. The paint face is a saved mesh with
    # UV density, so the painting streams like any authored texture. The face's UVs span 0..1 exactly.
    texture.set_editor_property('srgb', True)
    texture.set_editor_property('never_stream', False)
    texture.set_editor_property('max_texture_size', 1024)
    texture.set_editor_property('mip_gen_settings', unreal.TextureMipGenSettings.TMGS_FROM_TEXTURE_GROUP)
    texture.set_editor_property('compression_settings', unreal.TextureCompressionSettings.TC_DEFAULT)
    texture.set_editor_property('address_x', unreal.TextureAddress.TA_CLAMP)
    texture.set_editor_property('address_y', unreal.TextureAddress.TA_CLAMP)
    if not unreal.EditorAssetLibrary.save_loaded_asset(texture):
        raise RuntimeError('Failed saving ' + name)
    return texture


def build():
    files = verified_files()
    for path, name in files:
        import_painting(path, name)
    unreal.log('SHOP_SIGNS_IMPORT PASS: %d paintings saved' % len(files))


def build_material():
    """Rebuild the oak sign's paint master with its Painting parameter; the save hook authors its tiers (#4591)."""
    if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world():
        raise RuntimeError('Stop PIE before rebuilding the shop sign paint')
    from import_holtburg_grocer import GROCER_PAINTING, require, sign_materials
    sign_materials(require(GROCER_PAINTING), roles=('paint',))
    unreal.log('SHOP_SIGNS_MATERIAL PASS')


if __name__ == '__main__':
    build_material() if sys.argv[1:] == ['material'] else build()
