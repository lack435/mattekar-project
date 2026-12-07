"""Reversible pewter plate identity audition with a clean satin metal finish.

Console: py <file> <authored export directory>, or restore/refresh/verify.
"""
import importlib.util
import json
from pathlib import Path
import sys

import unreal

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
from preview_inn_tableware import on_table
from preview_bottle_grapes import custom
from preview_general_store_props import constant, NOISE

spec = importlib.util.spec_from_file_location('pewter_plate_core', HERE/'preview_tavern_tableware.py')
core = importlib.util.module_from_spec(spec)
spec.loader.exec_module(core)
core.STATE = '_pewter_plate_audition'
core.TAG = 'PewterPlateAudition'
core.ROLES = {0x020001F0: 'pewter-plate', 0x01000618: 'pewter-plate'}
core.SLOTS = {'pewter-plate': {'surface_0x080001C2', 'surface_0x080003E5'}}


def material(part):
    edge = part.split('__')[0] == 'pewter-edge'
    result = unreal.new_object(unreal.Material)
    result.set_editor_property('used_with_instanced_static_meshes', True)
    mel = unreal.MaterialEditingLibrary
    uv = mel.create_material_expression(result, unreal.MaterialExpressionTextureCoordinate)
    vertex = mel.create_material_expression(result, unreal.MaterialExpressionVertexColor)
    grain = custom(mel, result, NOISE, {'UV': uv, 'S': constant(mel, result, 3.5)})
    # A clean plate: no broad tarnish mask or dark patches across the food well.
    color = custom(mel, result,
        'return Colour.rgb*lerp(.99,1.01,Grain.x);', {'Colour': vertex, 'Grain': grain})
    mel.connect_material_property(color, '', unreal.MaterialProperty.MP_BASE_COLOR)
    rough = custom(mel, result,
        f'return ({.32 if edge else .40}+(Grain.x-.5)*.018).xxx;', {'Grain': grain})
    mel.connect_material_property(rough, '', unreal.MaterialProperty.MP_ROUGHNESS)
    normal = custom(mel, result,
        'float2 p=UV*3.5;float2 aa=1-smoothstep(.25,1.1,fwidth(p));'
        'return normalize(float3(.004*sin(p*6.283185)*aa,1));', {'UV': uv})
    mel.connect_material_property(normal, '', unreal.MaterialProperty.MP_NORMAL)
    for value, prop in ((.88, unreal.MaterialProperty.MP_METALLIC),
                        (.32, unreal.MaterialProperty.MP_SPECULAR)):
        mel.connect_material_property(constant(mel, result, value), '', prop)
    mel.recompile_material(result)
    errors = unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(result)
    if errors:
        raise RuntimeError(str(errors))
    return result


def preview(directory):
    data = json.loads((Path(directory)/'pewter-plate.json').read_text(encoding='ascii'))
    core.FINISH = {part: None for part in data['parts']}
    core.preview(directory)


def refresh_materials():
    state = getattr(unreal, core.STATE, None)
    if not state:
        raise RuntimeError('Apply the plate preview first')
    materials = {part: material(part) for part in state['materials']}
    for pair in state['pairs'].values():
        for clone, mat in zip(pair['clones'], materials.values()):
            if core.valid(clone):
                clone.set_material(0, mat)
    state['materials'] = materials
    # Rebuild with final materials so future streamed instances inherit the finish.
    core.refresh_geometry()
    print('PLATE_CLEAN_FINISH_READY', len(state['pairs']), 'placements')


core.material = material
core.on_table = on_table

if __name__ == '__main__':
    if sys.argv[1:] == ['restore']: core.restore()
    elif sys.argv[1:] == ['refresh']: core.refresh_geometry()
    elif sys.argv[1:] == ['finish']: refresh_materials()
    elif sys.argv[1:] == ['verify']: core.verify()
    else: preview(sys.argv[1])
