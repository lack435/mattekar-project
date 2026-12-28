"""Import the Town Network scroll paintings and their master outside PIE (docs/remastered-signs.md).

`py "<repo>/ue/Tools/import_town_network_scrolls.py"` in a running editor (the shader-map guard needs one).
"""
import hashlib
import json
from pathlib import Path
import sys

import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
from authored_roof_weather import OAK, compose_exterior
from import_holtburg_grocer import front_or_back
from material_graph_edit import require_no_play_session

SOURCE = Path(__file__).resolve().parents[1] / 'SourceArt/Mattekar/Rendition/WorldArt/Signs/TownNetworkScrolls'
ROOT = '/Game/Mattekar/Rendition/WorldArt/Signs/TownNetworkScrolls'


def verified_files():
    """(payload path, asset name) for every painting the provenance pins, after its sha256 matches."""
    record = json.loads((SOURCE / 'provenance.json').read_text(encoding='ascii'))
    result = []
    for entry in record['files']:
        payload = SOURCE / entry['file']
        if hashlib.sha256(payload.read_bytes()).hexdigest() != entry['sha256']:
            raise RuntimeError('Promotion hash mismatch: ' + entry['file'])
        result.append((payload, entry['asset'], 'picture_surface' in entry))
    return result


def import_painting(path, name, portrait=False):
    task = unreal.AssetImportTask()
    task.filename, task.destination_path, task.destination_name = str(path), ROOT, name
    task.automated = task.replace_existing = True
    task.save = False
    unreal.AssetToolsHelpers.get_asset_tools().import_asset_tasks([task])
    texture = unreal.load_asset(ROOT + '/' + name)
    if not texture:
        raise RuntimeError('Painting import failed: ' + name)
    unreal.AcAssetCompilationLibrary.finish_pending_compilation()
    # sRGB with mips, never streamed: the mirrored retail scroll is a runtime mesh with no streaming data,
    # so a streamed painting would stay at a blurred low mip.
    texture.srgb, texture.never_stream = True, True
    texture.compression_settings = unreal.TextureCompressionSettings.TC_DEFAULT
    texture.power_of_two_mode = unreal.TexturePowerOfTwoSetting.STRETCH_TO_POWER_OF_TWO
    texture.mip_gen_settings = unreal.TextureMipGenSettings.TMGS_FROM_TEXTURE_GROUP
    # A portrait's canvas quad is mapped on UVs 1..2 (the retail material wraps); a scroll's name panel on 0..1.
    address = unreal.TextureAddress.TA_WRAP if portrait else unreal.TextureAddress.TA_CLAMP
    texture.address_x = texture.address_y = address
    texture.set_editor_property('max_texture_size', 1024, notify_mode=unreal.PropertyAccessChangeNotifyMode.ALWAYS)
    if not unreal.EditorAssetLibrary.save_loaded_asset(texture, only_if_is_dirty=False):
        raise RuntimeError('Failed saving ' + name)
    return texture


def build_material(painting, back):
    """Painting on the name panel's front, plain parchment behind it. The scroll's front faces mesh-local -Y,
    the opposite of the oak sign's panel, so the back takes front_or_back's +Y side."""
    editing = unreal.MaterialEditingLibrary
    candidate = unreal.new_object(unreal.Material)
    candidate.set_editor_property('used_with_instanced_static_meshes', True)
    samples = []
    for name, image in (('Painting', painting), ('BackPainting', back)):
        sample = editing.create_material_expression(candidate, unreal.MaterialExpressionTextureSampleParameter2D)
        sample.set_editor_property('parameter_name', name)
        sample.set_editor_property('texture', image)
        samples.append(sample)
    editing.connect_material_property(front_or_back(candidate, samples[1], samples[0]), '',
                                      unreal.MaterialProperty.MP_BASE_COLOR)
    for value, prop in ((.9, unreal.MaterialProperty.MP_ROUGHNESS), (.2, unreal.MaterialProperty.MP_SPECULAR),
                        (0, unreal.MaterialProperty.MP_METALLIC)):
        scalar = editing.create_material_expression(candidate, unreal.MaterialExpressionConstant)
        scalar.set_editor_property('r', value)
        editing.connect_material_property(scalar, '', prop)
    compose_exterior(candidate, {'response': OAK})
    editing.recompile_material(candidate)
    problems = unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(candidate)
    if problems:
        raise RuntimeError('Scroll shader failed: ' + str(problems))
    master = unreal.AcHoltburgPreviewLibrary.promote_holtburg_material(candidate, ROOT + '/M_Scroll')
    if not master or not unreal.EditorAssetLibrary.save_loaded_asset(master, only_if_is_dirty=False):
        raise RuntimeError('Cannot save the scroll master')
    return master


def build():
    require_no_play_session('Importing Town Network scrolls')
    textures = {name: import_painting(path, name, portrait) for path, name, portrait in verified_files()}
    back = textures.pop('T_Back')
    build_material(next(iter(textures.values())), back)
    unreal.log('TOWN_NETWORK_SCROLLS_IMPORT PASS: %d paintings and the scroll master saved' % len(textures))


if __name__ == '__main__':
    build()
