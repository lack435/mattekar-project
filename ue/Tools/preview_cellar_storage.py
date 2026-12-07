"""Reversible global cellar crate-stack and slipware-vase audition.

Console: py <file> <authored export directory>, or restore/refresh/verify.
Only exact setup and complete surface identities match; source collision stays.
"""
import importlib.util
import json
from pathlib import Path
import sys

import unreal

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
from preview_bottle_grapes import custom
from preview_general_store_props import constant, material as shared_material, NOISE

spec = importlib.util.spec_from_file_location('cellar_storage_core', HERE/'preview_tavern_tableware.py')
core = importlib.util.module_from_spec(spec)
spec.loader.exec_module(core)
core.STATE = '_cellar_storage_audition'
core.TAG = 'CellarStorageAudition'
core.ROLES = {0x02000266: 'triple-crates', 0x02000294: 'tall-vase'}
core.SLOTS = {'triple-crates': {'surface_0x08000129'}, 'tall-vase': {'surface_0x08000209'}}


def material(part):
    role = part.split('__')[0]
    if not role.startswith('vase-'):
        return shared_material(part)
    mat = unreal.new_object(unreal.Material)
    mat.set_editor_property('used_with_instanced_static_meshes', True)
    mel = unreal.MaterialEditingLibrary
    uv = mel.create_material_expression(mat, unreal.MaterialExpressionTextureCoordinate)
    vertex = mel.create_material_expression(mat, unreal.MaterialExpressionVertexColor)
    grain = custom(mel, mat, NOISE, {'UV': uv, 'S': constant(mel, mat, 4.5)})
    cloud = custom(mel, mat, NOISE, {'UV': uv, 'S': constant(mel, mat, .085)})
    mottle = custom(mel, mat, NOISE, {'UV': uv, 'S': constant(mel, mat, .55)})
    cloud = custom(mel, mat, 'return Cloud*.68+Mottle*.32;', {'Cloud': cloud, 'Mottle': mottle})
    code = 'return Colour.rgb*lerp(.67,1.08,Cloud.x)*lerp(.87,1.06,Grain.x);'
    if role == 'vase-slip':
        code = (
            'float z=UV.y,angle=UV.x/25.8;'
            'float worn=smoothstep(.18,.70,Cloud.x)*(1-.48*smoothstep(.57,.72,Grain.x));'
            'float rings=max(1-smoothstep(.65,1.25,abs(z-108)),1-smoothstep(.5,1.0,abs(z-73)));'
            'float wave=84+5*sin(angle*4+.18*sin(angle*7));'
            'float scroll=1-smoothstep(.65,1.25,abs(z-wave));'
            'float paint=saturate(rings+scroll)*worn*.83;'
            'float foot=1-smoothstep(3,14,z);float lower=1-smoothstep(18,65,z);'
            'float3 clay=float3(.20,.10,.042);'
            'float slipLoss=smoothstep(.50,.78,Cloud.x)*(.14+lower*.35);'
            'float3 base=lerp(Colour.rgb,clay,saturate(foot*.75+slipLoss));'
            'base*=lerp(.61,1.09,Cloud.x)*lerp(.86,1.035,Grain.x);'
            'return lerp(base,float3(.115,.027,.02)*lerp(.75,1.1,Cloud.x),paint);')
    color = custom(mel, mat, code, {'Colour': vertex, 'UV': uv, 'Cloud': cloud, 'Grain': grain})
    mel.connect_material_property(color, '', unreal.MaterialProperty.MP_BASE_COLOR)
    normal = custom(mel, mat,
        'float2 p=UV*3.7;float2 aa=1-smoothstep(.2,.9,fwidth(p));'
        'float throwing=sin(UV.y*4.1)*.018*(1-smoothstep(.2,1,fwidth(UV.y*4.1)));'
        'return normalize(float3(.034*sin(p*6.283185)*aa+float2(0,throwing),1));', {'UV': uv})
    mel.connect_material_property(normal, '', unreal.MaterialProperty.MP_NORMAL)
    rough = custom(mel, mat, 'return (.73+.13*Cloud.x).xxx;', {'Cloud': cloud})
    mel.connect_material_property(rough, '', unreal.MaterialProperty.MP_ROUGHNESS)
    for value, prop in ((0, unreal.MaterialProperty.MP_METALLIC),
                        (.22, unreal.MaterialProperty.MP_SPECULAR)):
        mel.connect_material_property(constant(mel, mat, value), '', prop)
    mel.recompile_material(mat)
    return mat


core.material = material


def ground_offset(source, _tables):
    """Close small gaps beneath vase feet using the live supporting surface."""
    if set(map(str, source.get_material_slot_names())) != core.SLOTS['tall-vase']:
        return 0
    bottom = unreal.MathLibrary.transform_location(source.get_world_transform(), unreal.Vector(0, 0, .18))
    world = unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world()
    hit = unreal.SystemLibrary.line_trace_single(world,
        unreal.Vector(bottom.x, bottom.y, bottom.z+.75),
        unreal.Vector(bottom.x, bottom.y, bottom.z-12), unreal.TraceTypeQuery.ECC_CAMERA,
        True, [source.get_owner()], unreal.DrawDebugTrace.NONE, True)
    if not hit:
        return 0
    result = hit.to_tuple()
    if not result[0] or result[1] or result[7].z < .9:
        return 0
    offset = result[4].z + .03 - bottom.z
    return offset if -12 <= offset <= 0 else 0


core.on_table = ground_offset


def preview(directory):
    core.FINISH = {}
    for role in dict.fromkeys(core.ROLES.values()):
        data = json.loads((Path(directory)/(role+'.json')).read_text(encoding='ascii'))
        core.FINISH.update({part: None for part in data['parts']})
    core.preview(directory)


if __name__ == '__main__':
    if sys.argv[1:] == ['restore']: core.restore()
    elif sys.argv[1:] == ['refresh']: core.refresh_geometry()
    elif sys.argv[1:] == ['verify']: core.verify()
    else: preview(sys.argv[1])
