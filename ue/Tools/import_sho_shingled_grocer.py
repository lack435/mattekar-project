"""Save the shingled grocery using only public payloads and saved Sho kit materials."""
import hashlib
import json
from pathlib import Path
import sys

import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
from import_cottage_props import require, save
from import_sho_grocer import SOURCE as GROCER_SOURCE, ROOT as GROCER_ROOT
from import_sho_smith import import_base
from material_graph_edit import batch, quiet, require_no_play_session
import section_preserving_lods

SOURCE = GROCER_SOURCE / 'Shingled'
ROOT = GROCER_ROOT + 'Shingled/'


def split_timber(materials):
    name = 'M_split_timber'
    material = unreal.load_asset(ROOT + name)
    if not material:
        material = unreal.AssetToolsHelpers.get_asset_tools().duplicate_asset(name, ROOT.rstrip('/'), materials['panel_timber'])
    nodes = [node for node in unreal.MaterialEditingLibrary.get_material_expressions(material)
             if isinstance(node,unreal.MaterialExpressionCustom) and
             {str(pin.get_editor_property('input_name')) for pin in node.get_editor_property('inputs')}
             == {'UV','Vertex','Role','Plate','Relief','DetailTier'}]
    node, = nodes
    with batch(material) as compiled:
        quiet(node,'code',(SOURCE/'split_timber.hlsl').read_text(encoding='ascii'))
    if compiled.errors:
        raise RuntimeError(str(compiled.errors))
    save(material)
    return material


def build():
    require_no_play_session('Importing the shingled Sho grocer')
    manifest = json.loads((SOURCE/'provenance.json').read_text(encoding='ascii'))
    names = ['exterior', *(f'room_{0x04D30000+i:08X}' for i in range(9) if i != 2)]
    expected = {name+'.fbx' for name in names} | {'split_timber.hlsl'}
    if (manifest['schema'] != 'mattekar.sho-shingled-grocer.v1' or manifest['spdx_license'] != 'MIT'
            or set(manifest['files']) != expected):
        raise ValueError('Incomplete shingled grocer payload')
    for name,digest in manifest['files'].items():
        if hashlib.sha256((SOURCE/name).read_bytes()).hexdigest() != digest:
            raise ValueError('Shingled grocer payload mismatch: '+name)
    materials = {role:require(path) for role,path in json.loads((GROCER_SOURCE/'reuse.json').read_text()).items()}
    materials['split_timber'] = split_timber(materials)
    flag = 'Interchange.FeatureFlags.Import.FBX'
    previous = unreal.SystemLibrary.get_console_variable_int_value(flag)
    unreal.SystemLibrary.execute_console_command(None, flag+' 0')
    try:
        for name in names:
            mesh = import_base(name,SOURCE,ROOT)
            for i,slot in enumerate(mesh.static_materials):
                mesh.set_material(i,materials[str(slot.material_slot_name).removeprefix('SHO_')])
            section_preserving_lods.build(mesh,[(1.,1.),(.50,.55),(.22,.24),(.08,.09)],preserve_surfaces=True)
            save(mesh)
    finally:
        unreal.SystemLibrary.execute_console_command(None,flag+' '+str(previous))
    print('Saved shingled Sho grocer exterior and eight fitted room meshes')


if __name__ == '__main__':
    build()
