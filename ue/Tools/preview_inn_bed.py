"""Reversible global inn-bed study; exact setup and complete surface identity.

Console: py <file> <authored export directory>, or restore/refresh/verify.
Retail placements and collision remain authoritative.
"""
import importlib.util
import json
from pathlib import Path
import sys

import unreal

HERE=Path(__file__).resolve().parent
sys.path.insert(0,str(HERE))
from preview_bottle_grapes import custom
from preview_general_store_props import constant, material as shared_material, NOISE

spec=importlib.util.spec_from_file_location('inn_bed_core',HERE/'preview_tavern_tableware.py')
core=importlib.util.module_from_spec(spec);spec.loader.exec_module(core)
core.STATE='_inn_bed_audition'
core.TAG='InnBedAudition'
core.ROLES={0x0200016D:'bed'}
core.SLOTS={'bed':{'surface_0x08000129','surface_0x0800012E','surface_0x0800012F'}}


def material(part):
    role=part.split('__')[0]
    if not role.startswith('bed-'):return shared_material(part)
    mat=unreal.new_object(unreal.Material)
    mat.set_editor_property('used_with_instanced_static_meshes',True)
    mel=unreal.MaterialEditingLibrary
    uv=mel.create_material_expression(mat,unreal.MaterialExpressionTextureCoordinate)
    vertex=mel.create_material_expression(mat,unreal.MaterialExpressionVertexColor)
    grain=custom(mel,mat,NOISE,{'UV':uv,'S':constant(mel,mat,2.4)})
    cloud=custom(mel,mat,NOISE,{'UV':uv,'S':constant(mel,mat,.17)})
    hide=role=='bed-hide'
    if hide:
        code=('float2 p=UV*float2(1.8,7.5);float aa=1-smoothstep(.2,1.2,fwidth(p.y));'
              'float fibre=.5+.5*sin((p.y+.5*sin(p.x))*6.283185);'
              'return Colour.rgb*lerp(.53,1.38,Cloud.x)*lerp(.74,1.2,Grain.x)*(1-.19*fibre*aa);')
    elif role=='bed-pillow':
        code=('float2 p=UV*3.0;float2 aa=1-smoothstep(.25,1.0,fwidth(p));'
              'float2 weave=(.5+.5*sin((p+.09*sin(p.yx*2.3))*6.283185))*aa;'
              'float handling=lerp(.76,1.10,Cloud.x);'
              'return Colour.rgb*handling*lerp(.88,1.05,Grain.x)*(1-.13*(weave.x+weave.y));')
    else:
        code=('float2 p=UV*5.0;float2 aa=1-smoothstep(.25,1.0,fwidth(p));'
              'float2 weave=(.5+.5*sin(p*6.283185))*aa;'
              'return Colour.rgb*lerp(.91,1.04,Cloud.x)*(1-.055*(weave.x+weave.y));')
    color=custom(mel,mat,code,{'Colour':vertex,'UV':uv,'Grain':grain,'Cloud':cloud})
    aged=mel.create_material_expression(mat,unreal.MaterialExpressionMultiply)
    mel.connect_material_expressions(color,'',aged,'A')
    tint={'bed-linen':.50,'bed-pillow':.40,'bed-hide':.24}[role]
    mel.connect_material_expressions(constant(mel,mat,tint),'',aged,'B')
    mel.connect_material_property(aged,'',unreal.MaterialProperty.MP_BASE_COLOR)
    normal=custom(mel,mat,
        'float2 p=UV*5;float2 aa=1-smoothstep(.25,1,fwidth(p));'
        'return normalize(float3(.075*sin(p*6.283185)*aa,1));',{'UV':uv})
    mel.connect_material_property(normal,'',unreal.MaterialProperty.MP_NORMAL)
    for value,prop in ((.96 if hide else .93,unreal.MaterialProperty.MP_ROUGHNESS),
                       (.18,unreal.MaterialProperty.MP_SPECULAR),
                       (0,unreal.MaterialProperty.MP_METALLIC)):
        mel.connect_material_property(constant(mel,mat,value),'',prop)
    mel.recompile_material(mat)
    return mat


core.material=material


def preview(directory):
    data=json.loads((Path(directory)/'bed.json').read_text(encoding='ascii'))
    core.FINISH={part:None for part in data['parts']}
    core.preview(directory)


if __name__=='__main__':
    if sys.argv[1:]==['restore']:core.restore()
    elif sys.argv[1:]==['refresh']:core.refresh_geometry()
    elif sys.argv[1:]==['verify']:core.verify()
    else:preview(sys.argv[1])
