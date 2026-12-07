"""Saved terrace finishes and the session's shared bazaar plaster revision."""
import hashlib
import json
from pathlib import Path

import unreal

from gharundim_bazaar_materials import finish
from import_cottage_props import promote, save
from material_graph_edit import batch, quiet

SOURCE = Path(__file__).resolve().parents[1] / 'SourceArt/Mattekar/Rendition/WorldArt/Gharundim/Terrace'
ROOT = '/Game/Mattekar/Rendition/WorldArt/Gharundim/Terrace/'


def door_dissolve(material):
    """Retain native whole-door fades without replacing the authored finish."""
    from surface_weather_graph import build_dissolve_dither
    editing = unreal.MaterialEditingLibrary
    with batch(material) as compiled:
        quiet(material, 'blend_mode', unreal.BlendMode.BLEND_MASKED)
        fade = editing.create_material_expression(material, unreal.MaterialExpressionScalarParameter)
        fade.set_editor_property('parameter_name', 'AcDissolve')
        fade.set_editor_property('default_value', 0.)
        coverage = editing.create_material_expression(material, unreal.MaterialExpressionOneMinus)
        editing.connect_material_expressions(fade, '', coverage, '')
        mask = build_dissolve_dither(material, coverage)
        editing.connect_material_property(mask, '', unreal.MaterialProperty.MP_OPACITY_MASK)
    if compiled.errors:
        raise RuntimeError('Door dissolve: ' + str(compiled.errors))
    return material


def payload():
    manifest = json.loads((SOURCE / 'provenance.json').read_text(encoding='ascii'))
    if manifest['schema'] != 'mattekar.gharundim-terrace.v1' or manifest['spdx_license'] != 'MIT':
        raise ValueError('Invalid terrace payload identity/license')
    for name, digest in manifest['files'].items():
        path = (SOURCE / name).resolve()
        if not path.is_relative_to(SOURCE.resolve()) or hashlib.sha256(path.read_bytes()).hexdigest() != digest:
            raise ValueError('Terrace payload mismatch: ' + name)
    return manifest, json.loads((SOURCE / 'finishes.json').read_text(encoding='ascii'))


def texture(name):
    task = unreal.AssetImportTask()
    task.filename = str(SOURCE / 'Textures' / (name + '.png'))
    task.destination_path = ROOT.rstrip('/')
    task.destination_name = 'T_' + name
    task.automated = True
    task.replace_existing = True
    unreal.AssetToolsHelpers.get_asset_tools().import_asset_tasks([task])
    asset = unreal.load_asset(ROOT + task.destination_name)
    if not asset:
        raise RuntimeError('Missing terrace texture: ' + name)
    color = name.endswith('_base')
    asset.set_editor_property('srgb', color)
    # RG relief and alpha height share one linear map; BC5 would discard height.
    asset.set_editor_property('compression_settings', unreal.TextureCompressionSettings.TC_DEFAULT
                              if color else unreal.TextureCompressionSettings.TC_MASKS)
    asset.set_editor_property('max_texture_size', 1024)
    # Three shared 1K maps have a small fixed residency budget. Custom metric
    # projection/parallax has no UV streaming estimate; avoid losing its relief
    # after a cold load. Keep mips for filtering. The distant atlases stream.
    asset.set_editor_property('never_stream', True)
    asset.set_editor_property('mip_gen_settings', unreal.TextureMipGenSettings.TMGS_FROM_TEXTURE_GROUP)
    return save(asset)


def build(shared_only=False):
    _, recipes = payload()
    textures = {key: unreal.load_asset(path) for key, path in recipes['shared_textures'].items()}
    if not all(textures.values()):
        raise RuntimeError('Import the public bazaar plates first')
    for name in recipes['local_textures']:
        asset = unreal.load_asset(ROOT + 'T_' + name) if shared_only else None
        textures[name] = asset or texture(name)
    result = {} if shared_only else {r: unreal.load_asset(p) for r, p in recipes['reuse'].items()}
    if not all(result.values()):
        raise RuntimeError('Missing reused bazaar material')
    for role, row in recipes['finishes'].items():
        target = recipes['shared_plaster'].get(role)
        if shared_only and not target:
            continue
        candidate = finish(SOURCE, role, row, textures)
        if role in ('door_frame', 'door_iron', 'door_timber'):
            door_dissolve(candidate)
        result[role] = promote(candidate, target or ROOT + 'M_' + role)
    return result


def refresh_shared_plaster():
    """Keep base-kit reimports consistent once the terrace payload is installed."""
    if not (SOURCE / 'provenance.json').is_file():
        return
    build(shared_only=True)
