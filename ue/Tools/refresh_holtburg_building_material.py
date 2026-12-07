"""Refresh promoted building shader bodies without rebuilding the weather graph."""
from pathlib import Path
import sys
import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
from holtburg_authored import authored_shader
from holtburg_stone import FIELDSTONE


def build():
    if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world():
        raise RuntimeError('Stop PIE before refreshing saved building materials')
    material = unreal.load_asset('/Game/Mattekar/RuntimeContent/M_AcHoltburgBuilding')
    if not material:
        raise RuntimeError('Import the building master first')
    prefix = FIELDSTONE+authored_shader('building_material-01')+authored_shader('building_material-02')
    replacements = []
    roles = set()
    for expression in unreal.ObjectIterator(unreal.MaterialExpressionCustom):
        if expression.get_outer() != material:
            continue
        code = expression.get_editor_property('code')
        if 'Detail d;' not in code or 'Tex.GetDimensions' not in code:
            continue
        if 'float3 stone=' in code:
            role = '03'
        elif 'return normalize(float3' in code and 'micro' in code:
            role = '05'
        else:
            raise RuntimeError('Unrecognized building sampling expression: '+expression.get_name())
        replacements.append((expression,prefix+authored_shader('building_material-'+role)))
        roles.add(role)
    if roles != {'03','05'}:
        raise RuntimeError('Building color and normal expressions were not both found')
    for expression,code in replacements:
        expression.set_editor_property('code',code)
    unreal.MaterialEditingLibrary.recompile_material(material)
    if not unreal.EditorAssetLibrary.save_loaded_asset(material):
        raise RuntimeError('Building material save failed')
    print('BUILDING_MATERIAL_REFRESHED',len(replacements),'expressions')


if __name__ == '__main__':
    build()
