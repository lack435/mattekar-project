"""Import the filigree strongbox and Falatacot reliquary in their native hinge frames."""
import hashlib
import json
import sys
from pathlib import Path

import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
import authored_roof_weather as weather
from authored_prop_materials import import_texture
from import_chest_finishes import SOURCE, finish, instance, load, master, sample
from import_forged_chest import import_piece, iron_texture
from preview_bottle_grapes import custom


FILIGREE_GOLD = {
    'Shade': (.265, .165, .049),
    'Highlight': (.78, .55, .205),
    'Oxide': (.155, .106, .044),
}


def ossuary_material():
    material = unreal.new_object(unreal.Material)
    editing = unreal.MaterialEditingLibrary
    prop = unreal.MaterialProperty
    tile = import_texture(SOURCE / 'chest-ossuary.png', 'T_chest_ossuary')
    bone = sample(material, tile)
    relief = sample(material, iron_texture(SOURCE, 'chest-ossuary-relief.png', 'T_chest_ossuary_relief', True))
    inputs = {'Bone': bone, 'Relief': relief}
    color = custom(editing, material,
                   'float gray=dot(Bone.rgb,float3(.26,.59,.15)); '
                   'float3 aged=lerp(gray.xxx,Bone.rgb,.76)*lerp(.25,.59,smoothstep(.031,.22,gray)); '
                   'float rubbed=Relief.b*smoothstep(.038,.21,gray); '
                   'return aged+float3(.118,.086,.050)*rubbed;', inputs)
    roughness = custom(editing, material,
                       'return .85-.23*Relief.b;', {'Relief': relief})
    normal = custom(editing, material,
                    'float2 n=(Relief.rg*2-1)*float2(.54,-.54); '
                    'return float3(n,sqrt(saturate(1-dot(n,n))));', {'Relief': relief})
    editing.connect_material_property(color, '', prop.MP_BASE_COLOR)
    editing.connect_material_property(roughness, '', prop.MP_ROUGHNESS)
    editing.connect_material_property(normal, '', prop.MP_NORMAL)
    specular = editing.create_material_expression(material, unreal.MaterialExpressionConstant)
    specular.r = .20
    editing.connect_material_property(specular, '', prop.MP_SPECULAR)
    return master(material, 'ossuary', weather.STONE)


def filigree_finishes():
    material = unreal.new_object(unreal.Material)
    editing = unreal.MaterialEditingLibrary
    prop = unreal.MaterialProperty
    atlas = sample(material, load('T_forged_chest_patina'), 1)
    hammer = sample(material, load('T_forged_chest_hammer'))
    fine = sample(material, load('T_forged_chest_planishing'))
    edge = editing.create_material_expression(material, unreal.MaterialExpressionVertexColor)
    wear = custom(editing, material,
                  'float l=dot(Paint.rgb,float3(.26,.60,.14)); '
                  'float oxide=smoothstep(.527,.745,Alpha.x); '
                  'float rub=saturate((l-.041)*4.7+max(Edge.r-.18,0)*.97); '
                  'return float3(oxide,rub,saturate(.5+3.3*(Fine.b-.5)));',
                  {'Paint':atlas,'Alpha':atlas,'Edge':edge,'Fine':fine})
    editing.connect_material_expressions(atlas,'A',wear,'Alpha')
    inputs = {'Wear':wear}
    defaults = {'Shade':(.013,.018,.029),'Highlight':(.075,.094,.123),'Oxide':(.071,.046,.034)}
    for name, rgb in defaults.items():
        node = editing.create_material_expression(material, unreal.MaterialExpressionVectorParameter)
        node.set_editor_property('parameter_name',name)
        node.set_editor_property('default_value',unreal.LinearColor(*rgb,1))
        inputs[name] = node
    color = custom(editing,material,
                   'float3 alloy=lerp(Shade.rgb,Highlight.rgb,Wear.y)*(.82+.30*Wear.z); '
                   'return lerp(alloy,Oxide.rgb*(.55+.63*Wear.y),Wear.x*.59);',inputs)
    normal = custom(editing,material,
                    'float2 n=((Hammer.rg*2-1)*.22+(Fine.rg*2-1)*.31)*float2(1,-1); '
                    'return normalize(float3(n,1));',{'Fine':fine,'Hammer':hammer})
    rough = custom(editing,material,'return clamp(.51-.13*W.y+.20*W.x+.065*(W.z-.5),.36,.77);',{'W':wear})
    metal = custom(editing,material,'return .77+.11*W.y-.38*W.x;',{'W':wear})
    for node, channel in [(color,prop.MP_BASE_COLOR),(normal,prop.MP_NORMAL),
                          (rough,prop.MP_ROUGHNESS),(metal,prop.MP_METALLIC)]:
        editing.connect_material_property(node,'',channel)
    parent = master(material,'chased_metal',weather.IRON)

    def alloy(name, shade, highlight, oxide):
        return instance(name,parent,{'Shade':shade,'Highlight':highlight,'Oxide':oxide},{})

    instance('filigree_gold', parent, FILIGREE_GOLD, {})
    return {'ForgedIron':parent,
            'PlanishedSteel':alloy('filigree_frame',(.048,.046,.048),(.185,.178,.175),(.104,.067,.046)),
            'Filigree':alloy('filigree_teal',(.013,.105,.089),(.082,.39,.31),(.031,.12,.105)),
            'LockSilver':alloy('filigree_silver',(.12,.113,.105),(.44,.42,.38),(.16,.105,.078)),
            'Keyhole':alloy('keyhole',(.002,.002,.002),(.009,.008,.007),(.009,.005,.003))}


def build(family=None):
    if family not in (None,'filigree','reliquary'):
        raise ValueError('Unknown hinged chest family: ' + str(family))
    if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world():
        raise RuntimeError('Stop PIE before importing hinged chests')
    manifest = json.loads((SOURCE / 'chest-filigree-reliquary.provenance.json').read_text(encoding='ascii'))
    for name, expected in manifest['files'].items():
        if hashlib.sha256((SOURCE / name).read_bytes()).hexdigest() != expected:
            raise RuntimeError('Chest promotion hash mismatch: ' + name)
    oak = load('M_forged_chest_oak')
    if family in (None,'filigree'):
        slots = filigree_finishes()
        slots['HoneyOak'] = oak
        for role in ('body','lid'):
            name = 'chest-filigree-' + role
            used = {k:v for k,v in slots.items() if role == 'body' or k not in ('LockSilver','Keyhole')}
            import_piece(SOURCE / (name + '.fbx'),name,used)
    if family in (None,'reliquary'):
        forged = master(finish((.012,.018,.027),(.14,.16,.18),.87,.43), 'blued_steel', weather.IRON)
        bone = ossuary_material()
        for role in ('body','lid'):
            slots = {'ForgedIron':forged,'SkullRelief':bone}
            if role == 'body':
                slots['HoneyOak'] = oak
            name = 'chest-reliquary-' + role
            import_piece(SOURCE / (name + '.fbx'),name,slots)


if __name__ == '__main__':
    build()
