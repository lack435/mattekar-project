"""Reversible global goblet and basin study; preserves source collision.

Console: py <file> <authored export directory>, or restore/refresh/verify.
Matches exact placement identities and complete surface signatures.
"""
import importlib.util
import json
from pathlib import Path
import sys

import unreal

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
from preview_bottle_grapes import custom
from preview_general_store_props import constant, NOISE

spec = importlib.util.spec_from_file_location('inn_tableware_core', HERE/'preview_tavern_tableware.py')
core = importlib.util.module_from_spec(spec)
spec.loader.exec_module(core)
core.STATE = '_inn_tableware_audition'
core.TAG = 'InnTablewareAudition'
core.ROLES = {0x020000E7: 'goblet', 0x020000AC: 'basin'}
core.SLOTS = {'goblet': {'surface_0x080001C2'}, 'basin': {'surface_0x08000229'}}


def material(part):
    edge = part.split('__')[0] == 'pewter-edge'
    mat = unreal.new_object(unreal.Material)
    mat.set_editor_property('used_with_instanced_static_meshes', True)
    mel = unreal.MaterialEditingLibrary
    uv = mel.create_material_expression(mat, unreal.MaterialExpressionTextureCoordinate)
    vertex = mel.create_material_expression(mat, unreal.MaterialExpressionVertexColor)
    grain = custom(mel, mat, NOISE, {'UV': uv, 'S': constant(mel, mat, 2.8)})
    cloud = custom(mel, mat, NOISE, {'UV': uv, 'S': constant(mel, mat, .34)})
    color = custom(mel, mat,
        'float tarnish=smoothstep(.38,.78,Cloud.x);'
        'return Colour.rgb*lerp(float3(.95,.98,1.0),float3(.42,.40,.34),tarnish*.65)'
        '*lerp(.91,1.03,Grain.x);', {'Colour': vertex, 'Cloud': cloud, 'Grain': grain})
    mel.connect_material_property(color, '', unreal.MaterialProperty.MP_BASE_COLOR)
    rough = custom(mel, mat,
        f'return saturate({.30 if edge else .43}+Cloud.x*.17+(Grain.x-.5)*.06).xxx;',
        {'Cloud': cloud, 'Grain': grain})
    mel.connect_material_property(rough, '', unreal.MaterialProperty.MP_ROUGHNESS)
    normal = custom(mel, mat,
        'float2 p=UV*2.4;float2 aa=1-smoothstep(.25,1.1,fwidth(p));'
        'float2 hammer=sin(p*6.283185+.65*sin(p.yx*3.7));'
        'return normalize(float3(.032*hammer*aa,1));', {'UV': uv})
    mel.connect_material_property(normal, '', unreal.MaterialProperty.MP_NORMAL)
    for value, prop in ((.92, unreal.MaterialProperty.MP_METALLIC),
                        (.32, unreal.MaterialProperty.MP_SPECULAR)):
        mel.connect_material_property(constant(mel, mat, value), '', prop)
    mel.recompile_material(mat)
    return mat


def on_table(source, tables):
    """Seat vessels on a nearby authored table without moving gameplay sources."""
    # The shared owner also passes its larger tables. These vessels additionally
    # occur on narrow bedside tables; include those owned by the same live world.
    world = unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world()
    small = [c for a in unreal.GameplayStatics.get_all_actors_of_class(world, unreal.Actor)
             for c in a.get_components_by_class(unreal.StaticMeshComponent)
             if c.static_mesh and c.static_mesh.get_name() == 'SM_small_table_small_table']
    position = source.get_world_location()
    bottom = .2 * source.get_world_scale().z
    candidates = []
    for table in tables + small:
        transform = table.get_world_transform()
        local = unreal.MathLibrary.inverse_transform_location(transform, position)
        box = table.static_mesh.get_bounding_box()
        if not (box.min.x+1 < local.x < box.max.x-1 and box.min.y+1 < local.y < box.max.y-1):
            continue
        top = unreal.MathLibrary.transform_location(transform, unreal.Vector(local.x, local.y, box.max.z)).z
        gap = position.z + bottom - top
        if -.5 <= gap <= 24:
            candidates.append(top - position.z - bottom + .03)
    return max(candidates) if candidates else 0


core.material = material
core.on_table = on_table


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
