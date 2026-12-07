"""Saved tower-house finishes reconstructed only from the public source payload."""
import json
from pathlib import Path
import runpy

import unreal
from gharundim_bazaar_materials import finish
from import_cottage_props import promote
from material_graph_edit import batch, quiet

SOURCE=Path(__file__).resolve().parents[1]/'SourceArt/Mattekar/Rendition/WorldArt/Gharundim/TowerHouse25E6'
ROOT='/Game/Mattekar/Rendition/WorldArt/Gharundim/TowerHouse25E6/'


def detail_gate(material):
    editing=unreal.MaterialEditingLibrary
    nodes=[node for node in editing.get_material_expressions(material)
           if isinstance(node,unreal.MaterialExpressionCustom)
           and any(str(pin.get_editor_property('input_name'))=='DetailTier'
                   for pin in node.get_editor_property('inputs'))]
    if not nodes:return
    with batch(material) as compiled:
        high=editing.create_material_expression(material,unreal.MaterialExpressionConstant)
        low=editing.create_material_expression(material,unreal.MaterialExpressionConstant)
        quiet(high,'r',1.);quiet(low,'r',0.)
        gate=editing.create_material_expression(material,unreal.MaterialExpressionStaticSwitchParameter)
        quiet(gate,'parameter_name','SurfaceTierHigh');quiet(gate,'default_value',True)
        assert editing.connect_material_expressions(high,'',gate,'True')
        assert editing.connect_material_expressions(low,'',gate,'False')
        for node in nodes:
            assert editing.connect_material_expressions(gate,'',node,'DetailTier')
    if compiled.errors:raise RuntimeError('; '.join(compiled.errors))


def build():
    textures={name:unreal.load_asset(path) for name,path in
              json.loads((SOURCE/'textures.json').read_text(encoding='ascii')).items()}
    shared={name:unreal.load_asset(path) for name,path in
            json.loads((SOURCE/'reuse.json').read_text(encoding='ascii')).items()}
    if not all(textures.values()) or not all(shared.values()):raise RuntimeError('Missing saved tower-house kit dependency')
    result={}
    for role,row in json.loads((SOURCE/'finishes.json').read_text(encoding='ascii')).items():
        material=finish(SOURCE,'tower25e6_'+role,row,textures)
        detail_gate(material)
        result[role]=promote(material,ROOT+'M_'+role)
    result['plaster']=promote(runpy.run_path(str(SOURCE/'fascia_finish.py'))['build'](shared['plaster_base']),ROOT+'M_plaster')
    result['ceiling']=promote(runpy.run_path(str(SOURCE/'ceiling_finish.py'))['build'](shared['ceiling_base']),ROOT+'M_ceiling')
    for role,material in result.items():
        errors=unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(material)
        if errors:raise RuntimeError(role+': '+str(errors))
    return dict(shared,**result)
