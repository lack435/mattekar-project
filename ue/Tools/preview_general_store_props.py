"""Reversible authored study for shop furniture, crates and small wares.

Console: py <file> <authored export directory>, or restore/refresh/verify.
Match placement identity plus the complete surface signature. Original collision
and gameplay ownership stay on the source; the study follows World Art.
"""
import importlib.util
import json
from pathlib import Path
import sys

import unreal

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
from preview_bottle_grapes import custom
from preview_oak_furniture import material as oak_material

spec = importlib.util.spec_from_file_location('general_store_core', HERE/'preview_tavern_tableware.py')
core = importlib.util.module_from_spec(spec)
spec.loader.exec_module(core)
core.STATE = '_general_store_props_audition'
core.TAG = 'GeneralStorePropsAudition'
core.ROLES = {0x02000272: 'desk', 0x02000121: 'chair', 0x02000183: 'bookcase',
              0x02000267: 'stacked-crates', 0x0200011E: 'crate',
              0x02000155: 'paper', 0x02000153: 'closed-book', 0x02000176: 'bread',
              0x02000295: 'floor-flask', 0x020000A6: 'small-bottle',
              0x0200012A: 'arrow', 0x02000139: 'knife',
              0x0100058F: 'chest-body', 0x01000592: 'chest-lid'}
core.SLOTS = {role: {'surface_0x'+word for word in words} for role, words in {
    'desk': ('08000130', '08000131'), 'chair': ('08000129', '08000130'),
    'bookcase': ('08000130', '080001F1'), 'stacked-crates': ('08000129',),
    'crate': ('08000129',), 'paper': ('080001EF',),
    'closed-book': ('080001B5', '080001B6', '080001B7'),
    'bread': ('0800020C', '0800020D', '0800020E', '0800020F'),
    'floor-flask': ('0800022E',), 'small-bottle': ('080001B8',),
    'arrow': ('080001B9', '08000206', '08000207'), 'knife': ('080001B9', '08000215'),
    'chest-body': ('08000283', '080003B2'), 'chest-lid': ('08000283', '08000384')}.items()}
FINISH = {'leather': (.68, 0), 'pages': (.9, 0), 'paper': (.91, 0),
          'crust': (.84, 0), 'crumb': (.94, 0), 'stoneware': (.32, 0),
          'unglazed': (.88, 0), 'steel': (.35, .9), 'feather': (.83, 0)}
SAVED = {'iron': 'M_cooperage_iron', 'brass': 'M_cooperage_brass', 'dark': 'M_cooperage_dark',
         'blueglass': 'M_tableware_blueglass', 'cork': 'M_tableware_cork', 'cord': 'M_tableware_cord'}
NOISE = (
    'float2 p=UV*S;float2 i=floor(p),f=frac(p);f=f*f*(3-2*f);'
    'float4 h=frac(sin(float4(dot(i,float2(127.1,311.7)),dot(i+float2(1,0),float2(127.1,311.7)),'
    'dot(i+float2(0,1),float2(127.1,311.7)),dot(i+1,float2(127.1,311.7))))*43758.5453);'
    'return lerp(lerp(h.x,h.y,f.x),lerp(h.z,h.w,f.x),f.y).xxx;')


def constant(mel, mat, value):
    node = mel.create_material_expression(mat, unreal.MaterialExpressionConstant)
    node.set_editor_property('r', value)
    return node


def wood_material(role):
    """A local stained finish; shared saved furniture materials remain reusable."""
    mat=oak_material()
    mel=unreal.MaterialEditingLibrary
    base=mel.get_material_property_input_node(mat,unreal.MaterialProperty.MP_BASE_COLOR)
    stain=mel.create_material_expression(mat,unreal.MaterialExpressionConstant3Vector)
    tint=(.32,.28,.24) if role=='oak' else (.46,.4,.32)
    stain.set_editor_property('constant',unreal.LinearColor(*tint,1))
    multiply=mel.create_material_expression(mat,unreal.MaterialExpressionMultiply)
    mel.connect_material_expressions(base,'',multiply,'A')
    mel.connect_material_expressions(stain,'',multiply,'B')
    mel.connect_material_property(multiply,'',unreal.MaterialProperty.MP_BASE_COLOR)
    rough=mel.get_material_property_input_node(mat,unreal.MaterialProperty.MP_ROUGHNESS)
    rough.set_editor_property('r',.64 if role=='oak' else .78)
    specular=mel.get_material_property_input_node(mat,unreal.MaterialProperty.MP_SPECULAR)
    specular.set_editor_property('r',.28)
    mel.recompile_material(mat)
    return mat


def material(part):
    role = part.split('__')[0]
    if role == 'light-oak':return oak_material()
    if role in ('oak','crate-oak'):return wood_material(role)
    if role in SAVED:
        mat = unreal.load_asset('/Game/Mattekar/Rendition/Holtburg/Fixtures/Props/'+SAVED[role])
        if not mat: raise RuntimeError('Missing shared authored finish: '+role)
        return mat
    shelf = role.startswith('shelf-')
    if shelf: role = role[len('shelf-'):]
    mat = unreal.new_object(unreal.Material)
    mat.set_editor_property('used_with_instanced_static_meshes', True)
    mel = unreal.MaterialEditingLibrary
    uv = mel.create_material_expression(mat, unreal.MaterialExpressionTextureCoordinate)
    vertex = mel.create_material_expression(mat, unreal.MaterialExpressionVertexColor)
    grain = custom(mel, mat, NOISE, {'UV': uv, 'S': constant(mel, mat, 7)})
    cloud = custom(mel, mat, NOISE, {'UV': uv, 'S': constant(mel, mat, .75 if role == 'crust' else .3)})
    code = 'return Colour.rgb*lerp(.78,1.06,Grain.x)*lerp(.8,1.12,Cloud.x);'
    if role == 'pages':
        code = ('float stripe=sin(UV.y*6.283185*6);float aa=1-smoothstep(.04,.2,fwidth(UV.y));'
                'return Colour.rgb*lerp(.9,1.03,Grain.x)*(1-.15*aa*(stripe*.5+.5));')
    elif role == 'paper':
        code = (
            'float2 p=UV+float2(10.5,15.25);float row=floor(p.y/1.04);'
            'float start=2.1+.12*sin(row*2.2),end=17.7-2.3*frac(sin(row*71.2)*37.7);'
            'float x=p.x-start;float y=frac(p.y/1.04);float cell=floor(x/.42);'
            'float h=frac(sin(cell*17.12+row*3.21)*433.7);'
            'float stroke=.31+.12*sin(x*19)+.045*sin(x*47);'
            'float ink=(1-smoothstep(.045,.11,abs(y-stroke)))*step(.13,h);'
            'ink*=step(start,p.x)*step(p.x,end)*step(3,p.y)*step(p.y,25.3);'
            'float border=(1-smoothstep(.025,.05,abs(p.y-26.6)))*step(2,p.x)*step(p.x,18.2);'
            'return Colour.rgb*lerp(.9,1.035,Grain.x)*lerp(.9,1.03,Cloud.x)*lerp(1,.18,saturate(ink+border));')
    elif role == 'crust':
        code = ('float toasted=lerp(.75,1.15,Cloud.x);float flour=smoothstep(.55,.78,Cloud.x)*'
                'smoothstep(.55,.8,Grain.x);return lerp(Colour.rgb*toasted*lerp(.75,1.12,Grain.x),'
                'float3(.62,.49,.31),flour*.42);')
    elif role == 'crumb':
        code = ('float2 p=UV*2.2,i=floor(p),f=frac(p)-.5;'
                'float h=frac(sin(dot(i,float2(71.2,34.1)))*43758.5453);'
                'float d=length(f*float2(1,1.4));float pore=(1-smoothstep(.06,.18+h*.12,d))*step(.28,h);'
                'return Colour.rgb*lerp(.9,1.04,Grain.x)*lerp(1,.32,pore);')
    elif role == 'stoneware':
        code = ('float speck=smoothstep(.7,.84,Grain.x);'
                'return Colour.rgb*lerp(.86,1.08,Cloud.x)*lerp(1,.66,speck);')
    elif role == 'steel':
        code = 'return Colour.rgb*lerp(.9,1.04,Grain.x);'
    elif role == 'feather':
        code = ('float barbs=.5+.5*sin((UV.y+UV.x*.7)*24);'
                'float aa=1-smoothstep(.1,.5,fwidth(UV.y*4));'
                'return Colour.rgb*lerp(.87,1.04,Grain.x)*(1-.18*barbs*aa);')
    color = custom(mel, mat, code, {'Colour': vertex, 'UV': uv, 'Grain': grain, 'Cloud': cloud})
    if shelf:
        # Shared aged binding finish for shelf volumes and loose desk books.
        stain = mel.create_material_expression(mat, unreal.MaterialExpressionMultiply)
        mel.connect_material_expressions(color, '', stain, 'A')
        mel.connect_material_expressions(constant(mel, mat, .30 if role == 'leather' else .60), '', stain, 'B')
        color = stain
    mel.connect_material_property(color, '', unreal.MaterialProperty.MP_BASE_COLOR)
    amount = {'leather': .024, 'pages': .007, 'paper': .008, 'crust': .06, 'crumb': .035,
              'stoneware': .016, 'unglazed': .032, 'steel': .005, 'feather': .01}[role]
    bump = custom(mel, mat,
        f'float2 p=UV*7;float2 fade=1-smoothstep(.15,.8,fwidth(p));'
        f'return normalize(float3({amount}*sin(p*6.283185)*fade,1));', {'UV': uv})
    mel.connect_material_property(bump, '', unreal.MaterialProperty.MP_NORMAL)
    roughness = .78 if shelf and role == 'leather' else FINISH[role][0]
    for value, prop in ((roughness, unreal.MaterialProperty.MP_ROUGHNESS),
                        (FINISH[role][1], unreal.MaterialProperty.MP_METALLIC),
                        (.26, unreal.MaterialProperty.MP_SPECULAR)):
        mel.connect_material_property(constant(mel, mat, value), '', prop)
    mel.recompile_material(mat)
    return mat


core.material = material


def on_table(source, tables):
    slots = set(map(str, source.get_material_slot_names()))
    if slots == core.SLOTS['closed-book']: bottom = .275
    elif slots == core.SLOTS['paper']: bottom = .015
    else: return 0
    state = getattr(unreal, core.STATE, None)
    desks = [p['source'] for p in state['pairs'].values() if p['role'] == 'desk'] if state else []
    position = source.get_world_location()
    scale = source.get_world_scale().z
    for table in desks+tables:
        transform = table.get_world_transform()
        local = unreal.MathLibrary.inverse_transform_location(transform, position)
        box = table.static_mesh.get_bounding_box()
        if not (box.min.x+2 < local.x < box.max.x-2 and box.min.y+2 < local.y < box.max.y-2): continue
        top = unreal.MathLibrary.transform_location(transform, unreal.Vector(local.x, local.y, box.max.z)).z
        gap = position.z+bottom*scale-top
        if -.5 <= gap <= 6: return -gap
    return 0


core.on_table = on_table


def preview(directory):
    # Material groups are split only to satisfy the preview API vertex bound.
    parts = {}
    for role in core.ROLES.values():
        data = json.loads((Path(directory)/(role+'.json')).read_text(encoding='ascii'))
        parts.update({part: None for part in data['parts']})
    core.FINISH = parts
    core.preview(directory)


if __name__ == '__main__':
    if sys.argv[1:] == ['restore']: core.restore()
    elif sys.argv[1:] == ['refresh']: core.refresh_geometry()
    elif sys.argv[1:] == ['verify']: core.verify()
    else: preview(sys.argv[1])
