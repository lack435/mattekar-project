"""Import the public canonical arch payload and build its saved material graphs."""
import hashlib
import json
from pathlib import Path
import sys

import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
from import_cottage_props import save
from import_furnished_dungeon_kit import mesh
from material_graph_edit import batch, require_no_play_session
from material_weather_intent import exempt

SOURCE = Path(__file__).resolve().parents[1] / 'SourceArt/Mattekar/Rendition/WorldArt/Dungeons/FurnishedChamber/Arches'
ROOT = '/Game/Mattekar/Rendition/WorldArt/Dungeons/FurnishedChamber/Arches/'
KIT = '/Game/Mattekar/Rendition/WorldArt/Dungeons/FurnishedChamber/'


def build():
    require_no_play_session('Importing dungeon arch kits')
    manifest = json.loads((SOURCE / 'provenance.json').read_text(encoding='ascii'))
    if manifest['schema'] != 'mattekar.dungeon-arches.v1' or manifest['spdx_license'] != 'MIT':
        raise ValueError('Invalid arch payload identity/license')
    for name, digest in manifest['files'].items():
        path = (SOURCE / name).resolve()
        if not path.is_relative_to(SOURCE.resolve()) or hashlib.sha256(path.read_bytes()).hexdigest() != digest:
            raise ValueError('Arch payload mismatch: ' + name)
    editing = unreal.MaterialEditingLibrary
    stone = unreal.load_asset(ROOT + 'M_ArchStone')
    if not stone:
        stone = unreal.AssetToolsHelpers.get_asset_tools().duplicate_asset(
            'M_ArchStone', ROOT.rstrip('/'), unreal.load_asset(KIT + 'M_Foundation'))
    if not stone:
        raise RuntimeError('Cannot create arch stone master')
    with batch(stone) as compiled:
        surface = next(node for node in editing.get_material_expressions(stone)
                       if isinstance(node, unreal.MaterialExpressionCustom))
        names = [str(pin.get_editor_property('input_name')) for pin in surface.get_editor_property('inputs')]
        if 'ArcUV' not in names:
            uv = editing.create_material_expression(stone, unreal.MaterialExpressionTextureCoordinate)
            pin = unreal.CustomInput()
            pin.set_editor_property('input_name', 'ArcUV')
            surface.set_editor_property('inputs', [*surface.get_editor_property('inputs'), pin])
            if not editing.connect_material_expressions(uv, '', surface, 'ArcUV'):
                raise RuntimeError('Cannot connect metric arch coordinates')
        surface.set_editor_property('code', (SOURCE / 'arch-stone.hlsl').read_text(encoding='ascii'))
        exempt(stone, 'interior')
    errors = list(compiled.errors) + list(unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(stone))
    if errors:
        raise RuntimeError(str(errors))
    save(stone)
    hidden = unreal.load_asset(ROOT + 'M_ArchHidden')
    if not hidden:
        hidden = unreal.AssetToolsHelpers.get_asset_tools().create_asset(
            'M_ArchHidden', ROOT.rstrip('/'), unreal.Material, unreal.MaterialFactoryNew())
    if not hidden:
        raise RuntimeError('Cannot create arch skin mask')
    with batch(hidden) as compiled:
        hidden.set_editor_property('blend_mode', unreal.BlendMode.BLEND_MASKED)
        hidden.set_editor_property('used_with_instanced_static_meshes', True)
        constants = [node for node in editing.get_material_expressions(hidden)
                     if isinstance(node, unreal.MaterialExpressionConstant)]
        zero = constants[0] if constants else editing.create_material_expression(hidden, unreal.MaterialExpressionConstant)
        zero.set_editor_property('r', 0.)
        if not editing.connect_material_property(zero, '', unreal.MaterialProperty.MP_OPACITY_MASK):
            raise RuntimeError('Cannot connect arch visibility mask')
        exempt(hidden, 'interior')
    errors = list(compiled.errors) + list(unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(hidden))
    if errors:
        raise RuntimeError(str(errors))
    save(hidden)
    finishes = {'ArchStone': stone, 'Bedding': unreal.load_asset(KIT + 'M_Bedding'),
                'EarthenPlaster': unreal.load_asset(KIT + 'M_EarthenPlaster')}
    flag = 'Interchange.FeatureFlags.Import.FBX'
    previous = unreal.SystemLibrary.get_console_variable_int_value(flag)
    unreal.SystemLibrary.execute_console_command(None, flag + ' 0')
    try:
        rows = json.loads((SOURCE / 'arches.json').read_text(encoding='ascii'))
        assets = {name: mesh(name, row, finishes, SOURCE, ROOT) for name, row in rows.items()}
    finally:
        unreal.SystemLibrary.execute_console_command(None, flag + ' ' + str(previous))
    print('DUNGEON_ARCHES_SAVED', {name: [asset.get_num_triangles(i) for i in range(4)]
                                  for name, asset in assets.items()})
    return assets


if __name__ == '__main__':
    build()
