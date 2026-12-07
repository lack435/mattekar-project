"""Global lettuce audition using exact placement and surface identities (the meat slab is a baked Meshy
prop since batch 02).

Console: py <file> <authored exports>, or restore/refresh/verify.
"""
import importlib.util
import json
from pathlib import Path
import sys
import unreal

HERE=Path(__file__).resolve().parent
sys.path.insert(0,str(HERE))
from material_graph_edit import surface_node
spec=importlib.util.spec_from_file_location('grocer_produce_core',HERE/'preview_tavern_tableware.py')
core=importlib.util.module_from_spec(spec);spec.loader.exec_module(core)
core.STATE='_grocer_produce_audition';core.TAG='GrocerProduceAudition'
core.ROLES={0x020000ED:'lettuce'}
core.SLOTS={'lettuce':{'surface_0x0800021A'}}
ROLES={'leaf':0,'stem':1,'flesh':2,'fat':3,'bone':4,'marrow':5}
SHADER=None


def material(role):
    mat=unreal.new_object(unreal.Material)
    mat.set_editor_property('used_with_instanced_static_meshes',True)
    mat.set_editor_property('two_sided',role=='leaf')
    mel=unreal.MaterialEditingLibrary
    uv=mel.create_material_expression(mat,unreal.MaterialExpressionTextureCoordinate)
    tint=mel.create_material_expression(mat,unreal.MaterialExpressionVertexColor)
    kind=mel.create_material_expression(mat,unreal.MaterialExpressionConstant)
    kind.set_editor_property('r',ROLES[role])
    inputs={'UV':uv,'Tint':tint,'Kind':kind}
    surface=surface_node(mat,SHADER,inputs,(('Colour',3),('Normal',3),('Roughness',1)))
    for output,prop in (('Colour',unreal.MaterialProperty.MP_BASE_COLOR),
                        ('Normal',unreal.MaterialProperty.MP_NORMAL),
                        ('Roughness',unreal.MaterialProperty.MP_ROUGHNESS)):
        mel.connect_material_property(surface[output],'',prop)
    specular=mel.create_material_expression(mat,unreal.MaterialExpressionConstant)
    specular.set_editor_property('r',.23 if role in ('leaf','stem','bone') else .32)
    mel.connect_material_property(specular,'',unreal.MaterialProperty.MP_SPECULAR)
    mel.recompile_material(mat)
    return mat


core.material=material


def preview(directory):
    global SHADER
    directory=Path(directory)
    SHADER=(directory/'food.hlsl').read_text(encoding='ascii')
    core.FINISH={}
    for role in dict.fromkeys(core.ROLES.values()):
        payload=json.loads((directory/(role+'.json')).read_text(encoding='ascii'))
        core.FINISH.update({part:None for part in payload['parts']})
    core.preview(directory)


if __name__=='__main__':
    if sys.argv[1:]==['restore']:core.restore()
    elif sys.argv[1:]==['refresh']:core.refresh_geometry()
    elif sys.argv[1:]==['verify']:core.verify()
    else:preview(sys.argv[1])
