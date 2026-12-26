"""Save the approved well and the founding banner's painting; import_town_banner_cloth.py builds its cloth."""
import hashlib
import json
from pathlib import Path
import sys
import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
from holtburg_texture_settings import compress
from import_shared_town_art import build_well

SOURCE = Path(__file__).resolve().parents[1] / 'SourceArt/Mattekar/Rendition/Holtburg'
DEST = '/Game/Mattekar/Rendition/Holtburg/Fixtures/'


def verified(name, suffix):
    payload = SOURCE / (name + suffix)
    record = json.loads((SOURCE / (name + '.provenance.json')).read_text())
    if hashlib.sha256(payload.read_bytes()).hexdigest() != record['promotion']['sha256']:
        raise RuntimeError('Promotion hash mismatch: ' + name)
    return payload, record


def build():
    mat, mesh = build_well()
    assets = [mat, mesh]
    path, _ = verified('holtburg-founding-banner', '.png')
    task = unreal.AssetImportTask()
    task.set_editor_property('filename', str(path))
    task.set_editor_property('destination_path', DEST.rstrip('/'))
    task.set_editor_property('destination_name', 'T_FoundingBanner')
    task.set_editor_property('automated', True)
    task.set_editor_property('replace_existing', True)
    unreal.AssetToolsHelpers.get_asset_tools().import_asset_tasks([task])
    texture = unreal.load_asset(DEST + 'T_FoundingBanner')
    if not texture:
        raise RuntimeError('Banner texture import failed')
    compress(texture)
    assets.append(texture)
    for asset in assets:
        if not unreal.EditorAssetLibrary.save_loaded_asset(asset):
            raise RuntimeError('Failed saving ' + asset.get_name())
    print('HOLT_COMMON_PROPS_IMPORT PASS: well and banner painting saved')


if __name__ == '__main__':
    build()
