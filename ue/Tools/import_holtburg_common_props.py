"""Save the approved well and banner from hash-verified public authored payloads."""
import hashlib
import json
from pathlib import Path
import sys
import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
from import_shared_town_art import build_well
from preview_holtburg_banner import material as banner_material
import authored_roof_weather as weather
import material_weather_intent as intent

SOURCE = Path(__file__).resolve().parents[1] / 'SourceArt/Mattekar/Rendition/Holtburg'
DEST = '/Game/Mattekar/Rendition/Holtburg/Fixtures/'


def verified(name, suffix):
    payload = SOURCE / (name + suffix)
    record = json.loads((SOURCE / (name + '.provenance.json')).read_text())
    if hashlib.sha256(payload.read_bytes()).hexdigest() != record['promotion']['sha256']:
        raise RuntimeError('Promotion hash mismatch: ' + name)
    return payload, record


def banner_materials(data, texture):
    """The three banner masters, rebuilt in their own packages with their weather (#2770)."""
    result = []
    for i in range(3):
        code = data['shaders']['banner']
        if i == 2:
            code = code.replace('float2(UV.x,1-UV.y)', 'UV')
        mat = banner_material(code, texture, i, unreal.Vector(), DEST + 'M_Banner' + str(i))
        # A material rebuilt in its own package keeps the old declaration.
        intent.clear(mat)
        weather.compose_exterior(mat, {'response': weather.PLASTER})
        unreal.MaterialEditingLibrary.recompile_material(mat)
        result.append(mat)
    return result


def build_materials():
    """Rebuild the well and banner finishes from the saved textures (#2770)."""
    from import_shared_town_art import well_material
    path, _ = verified('holtburg-common-props', '.json')
    texture = unreal.load_asset(DEST + 'T_FoundingBanner')
    if not texture:
        raise RuntimeError('Missing saved banner texture')
    assets = [well_material()] + banner_materials(json.loads(path.read_text()), texture)
    for asset in assets:
        if not unreal.EditorAssetLibrary.save_loaded_asset(asset):
            raise RuntimeError('Failed saving ' + asset.get_name())


def build():
    path, _ = verified('holtburg-common-props', '.json')
    data = json.loads(path.read_text())
    if data['schema'] != 'mattekar.authored-holtburg-common-props.v1':
        raise RuntimeError('Unsupported common prop schema')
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
    assets.append(texture)
    assets.extend(banner_materials(data, texture))
    for asset in assets:
        if not unreal.EditorAssetLibrary.save_loaded_asset(asset):
            raise RuntimeError('Failed saving ' + asset.get_name())
    print('HOLT_COMMON_PROPS_IMPORT PASS: well and banner saved')


if __name__ == '__main__':
    build()
