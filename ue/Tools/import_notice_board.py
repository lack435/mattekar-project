"""Import the generic notices onto the existing oak sign, outside PIE. MIT."""
import hashlib
import json
from pathlib import Path
import sys

import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
from authored_roof_weather import OAK, compose_exterior
from import_holtburg_grocer import front_or_back, readable_sides_uv
from material_graph_edit import require_no_play_session

SOURCE = Path(__file__).resolve().parents[1] / 'SourceArt/Mattekar/Rendition/WorldArt/Signs/NoticeBoard'
ROOT = '/Game/Mattekar/Rendition/WorldArt/Signs/NoticeBoard'


def save(asset):
    unreal.AcAssetCompilationLibrary.finish_pending_compilation()
    if not asset or not unreal.EditorAssetLibrary.save_loaded_asset(asset, only_if_is_dirty=False):
        raise RuntimeError('Cannot save notice-board asset')
    return asset


def texture(filename, name):
    task = unreal.AssetImportTask()
    task.filename, task.destination_path, task.destination_name = str(SOURCE / filename), ROOT, name
    task.automated = task.replace_existing = True
    task.save = False
    unreal.AssetToolsHelpers.get_asset_tools().import_asset_tasks([task])
    value = unreal.load_asset(ROOT + '/' + name)
    if not value:
        raise RuntimeError('Notice-board texture import failed')
    unreal.AcAssetCompilationLibrary.finish_pending_compilation()
    value.srgb, value.never_stream, value.max_texture_size = True, False, 1024
    value.compression_settings = unreal.TextureCompressionSettings.TC_DEFAULT
    value.mip_gen_settings = unreal.TextureMipGenSettings.TMGS_FROM_TEXTURE_GROUP
    value.address_x = value.address_y = unreal.TextureAddress.TA_CLAMP
    value.set_editor_property('max_texture_size', 1024,
        notify_mode=unreal.PropertyAccessChangeNotifyMode.ALWAYS)
    return save(value)


def material(front, back):
    editing = unreal.MaterialEditingLibrary
    candidate = unreal.new_object(unreal.Material)

    def node(kind, **properties):
        result = editing.create_material_expression(candidate, kind)
        for key, value in properties.items():
            result.set_editor_property(key, value)
        return result

    def connect(source, output, target, pin):
        if not editing.connect_material_expressions(source, output, target, pin):
            raise RuntimeError('Cannot wire notice-board material')

    uv = readable_sides_uv(candidate)
    samples = []
    for name, image in (('Painting', front), ('BackPainting', back)):
        sample = node(unreal.MaterialExpressionTextureSampleParameter2D, parameter_name=name,
            texture=image, sampler_type=unreal.MaterialSamplerType.SAMPLERTYPE_COLOR)
        connect(uv, '', sample, 'UVs')
        samples.append(sample)
    # The saved sign meshes rotate the authored panel: its front normal is +Y.
    editing.connect_material_property(front_or_back(candidate, samples[0], samples[1]), '',
        unreal.MaterialProperty.MP_BASE_COLOR)
    for value, prop in ((.88, unreal.MaterialProperty.MP_ROUGHNESS),
            (.2, unreal.MaterialProperty.MP_SPECULAR), (0, unreal.MaterialProperty.MP_METALLIC)):
        scalar = node(unreal.MaterialExpressionConstant, r=value)
        editing.connect_material_property(scalar, '', prop)
    compose_exterior(candidate, {'response': OAK})
    editing.recompile_material(candidate)
    problems = unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(candidate)
    if problems:
        raise RuntimeError('Notice-board shader failed: ' + str(problems))
    return save(unreal.AcHoltburgPreviewLibrary.promote_holtburg_material(candidate, ROOT + '/M_NoticeBoard'))


def build():
    require_no_play_session('Importing the notice board')
    manifest = json.loads((SOURCE / 'manifest.json').read_text(encoding='ascii'))
    if manifest['identity'] != 'generic-notice-board' or manifest['spdx_license'] != 'MIT':
        raise ValueError('Invalid notice-board payload')
    for filename, digest in manifest['files'].items():
        path = (SOURCE / filename).resolve()
        if not path.is_relative_to(SOURCE.resolve()) or hashlib.sha256(path.read_bytes()).hexdigest() != digest:
            raise ValueError('Notice-board payload mismatch: ' + filename)
    finish = material(texture('notices.png', 'T_Notices'), texture('wood-back.png', 'T_WoodBack'))
    print('NOTICE_BOARD_SAVED', finish.get_path_name(), 'shared oak frame; independent front and back')


if __name__ == '__main__':
    build()
