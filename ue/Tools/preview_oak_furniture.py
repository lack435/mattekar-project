"""Reversible world-wide furniture audition, selected by source placement identity.

Console: py <this file> <oak exports> [rectangular exports] [large table exports]
         py <this file> restore

Reads the normal placement exports; no town, room, or coordinate scope. Original
components keep their meshes and collision. Added render meshes have no collision.
This is an editor art audition, not the saved runtime replacement route.
"""
import json
import math
from pathlib import Path
import struct
import sys
import time

import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
from material_graph_edit import clear_expressions
from preview_holtburg_pedestal import valid, remastered, rendition_subsystem

ROLES = {0x020002FC: 'round-table', 0x01000176: 'round-table',
         0x02000123: 'stool', 0x010006C8: 'stool',
         0x0200011F: 'rectangular-table', 0x010006BA: 'rectangular-table',
         0x020002FB: 'large-table', 0x01000D30: 'large-table'}
STATE = '_oak_furniture_audition'


def placements(root, roles=ROLES):
    """Only identity and placement metadata are read, never retail mesh/pixel data."""
    result = {}

    def add(word, record):
        _, model, x, y, z, *_ = record
        if model not in roles:
            return
        p = ((word >> 8)*19200+x*100, -((word & 255)*19200+y*100), z*100)
        key = tuple(round(v/10) for v in p)
        result.setdefault(key, []).append((p, roles[model]))

    for filename in ('landblock_objects.bin', 'landblock_scenery.bin'):
        data = (root/filename).read_bytes()
        magic, version, count = struct.unpack_from('<4sII', data)
        if magic != b'ACPL' or version != 2:
            raise ValueError('Unsupported '+filename)
        for i in range(count):
            word, size, offset = struct.unpack_from('<HIQ', data, 12+14*i)
            for j in range(size):
                add(word, struct.unpack_from('<II8f', data, offset+40*j))
    data = (root/'landblock_envcells.bin').read_bytes()
    magic, version, count = struct.unpack_from('<4sII', data)
    if magic != b'ACEC' or version != 5:
        raise ValueError('Unsupported interior placement export')
    for i in range(count):
        word, size, offset, _ = struct.unpack_from('<HIQB', data, 12+15*i)
        for _ in range(size):
            cell = struct.unpack_from('<HI7fHHB', data, offset)
            offset += 39
            for j in range(cell[-3]):
                add(word, struct.unpack_from('<II8f', data, offset))
                offset += 40
            offset += cell[-2]*2
            surfaces = struct.unpack_from('<H', data, offset)[0]
            offset += 2+surfaces*4
    return result


def role_at(location, index):
    key = tuple(round(v/10) for v in location)
    for dx in (-1, 0, 1):
        for dy in (-1, 0, 1):
            for dz in (-1, 0, 1):
                for point, role in index.get((key[0]+dx,key[1]+dy,key[2]+dz), ()):
                    if all(abs(a-b) < 1.0 for a, b in zip(point, location)):
                        return role
    return None


def new_material(asset_path=None):
    if asset_path is None:
        return unreal.new_object(unreal.Material)
    mat = unreal.load_asset(asset_path)
    if mat is None:
        folder, name = asset_path.rsplit('/', 1)
        mat = unreal.AssetToolsHelpers.get_asset_tools().create_asset(
            name, folder, unreal.Material, unreal.MaterialFactoryNew())
    if mat is None:
        raise RuntimeError('Could not create '+asset_path)
    clear_expressions(mat)
    return mat


def material(asset_path=None):
    """Reuse already-promoted oak maps; only this transient material is new."""
    root = '/Game/Mattekar/Rendition/Holtburg/Tavern/T_Board_wall_'
    mat = new_material(asset_path)
    mat.set_editor_property('two_sided', True)
    mat.set_editor_property('used_with_instanced_static_meshes', True)
    mel = unreal.MaterialEditingLibrary
    uv = mel.create_material_expression(mat, unreal.MaterialExpressionTextureCoordinate)
    vertex = mel.create_material_expression(mat, unreal.MaterialExpressionVertexColor)
    for channel, prop in (('base', unreal.MaterialProperty.MP_BASE_COLOR),
                          ('normal', unreal.MaterialProperty.MP_NORMAL)):
        texture = unreal.load_asset(root+channel)
        if texture is None:
            raise RuntimeError('Missing public oak texture: '+channel)
        sample = mel.create_material_expression(mat, unreal.MaterialExpressionTextureSample)
        sample.set_editor_property('texture', texture)
        sample.set_editor_property('sampler_type', unreal.MaterialSamplerType.SAMPLERTYPE_COLOR
                                   if channel == 'base' else unreal.MaterialSamplerType.SAMPLERTYPE_LINEAR_COLOR)
        mel.connect_material_expressions(uv, '', sample, 'UVs')
        if channel == 'base':
            # Amber stain retains the authored grain and handmade board variation.
            oak = mel.create_material_expression(mat, unreal.MaterialExpressionCustom)
            inp = unreal.CustomInput(); inp.set_editor_property('input_name', 'Oak')
            oak.set_editor_property('inputs', [inp])
            oak.set_editor_property('output_type', unreal.CustomMaterialOutputType.CMOT_FLOAT3)
            oak.set_editor_property('code',
                'float grey=dot(Oak.rgb,float3(.2126,.7152,.0722)); '
                'float3 grain=lerp(grey.xxx,Oak.rgb,.72); '
                  'return min(pow(max(grain,.0001),.82)*float3(3.15,2.25,.8),.8);')
            mel.connect_material_expressions(sample, '', oak, 'Oak')
            multiply = mel.create_material_expression(mat, unreal.MaterialExpressionMultiply)
            mel.connect_material_expressions(oak, '', multiply, 'A')
            mel.connect_material_expressions(vertex, '', multiply, 'B')
            mel.connect_material_property(multiply, '', prop)
        else:
            custom = mel.create_material_expression(mat, unreal.MaterialExpressionCustom)
            inp = unreal.CustomInput(); inp.set_editor_property('input_name', 'Encoded')
            custom.set_editor_property('inputs', [inp])
            custom.set_editor_property('output_type', unreal.CustomMaterialOutputType.CMOT_FLOAT3)
            custom.set_editor_property('code', 'return normalize(float3((Encoded.xy*2-1)*.2,max(.2,Encoded.z*2-1)));')
            mel.connect_material_expressions(sample, '', custom, 'Encoded')
            mel.connect_material_property(custom, '', prop)
    for value, prop in ((.38, unreal.MaterialProperty.MP_ROUGHNESS),
                        (.5, unreal.MaterialProperty.MP_SPECULAR)):
        node = mel.create_material_expression(mat, unreal.MaterialExpressionConstant)
        node.set_editor_property('r', value)
        mel.connect_material_property(node, '', prop)
    mel.recompile_material(mat)
    return mat


def restore():
    state = getattr(unreal, STATE, None)
    if not state:
        return
    unreal.unregister_slate_post_tick_callback(state['tick'])
    for source, clone, visible, _ in state['pairs'].values():
        if valid(source):
            source.set_visibility(visible)
        if valid(clone):
            clone.get_owner().destroy_actor()
    setattr(unreal, STATE, None)
    print('OAK_FURNITURE_RESTORED')


def preview(directory, rectangular_directory=None, large_directory=None):
    restore()
    world = unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world()
    if not world:
        raise RuntimeError('Start PIE first')
    directory = Path(directory).resolve()
    inputs = {role: directory for role in ('round-table', 'stool')}
    if rectangular_directory:
        inputs['rectangular-table'] = Path(rectangular_directory).resolve()
    if large_directory:
        inputs['large-table'] = Path(large_directory).resolve()
    if any('reference' in (p.lower() for p in folder.parts) for folder in inputs.values()):
        raise ValueError('Authored exports required')
    mat = material()
    meshes = {}
    for role, folder in inputs.items():
        data = json.loads((folder/(role+'.json')).read_text(encoding='ascii'))
        if data['schema'] != 'mattekar.authored-static-mesh.v1' or data['spdx_license'] != 'MIT':
            raise ValueError('Invalid authored mesh')
        if any(not math.isfinite(x) for v in data['vertices'] for x in v):
            raise ValueError('Nonfinite vertex')
        meshes[role] = unreal.AcHoltburgPreviewLibrary.create_grass_mesh(
            [unreal.Vector(*v) for v in data['vertices']], data['triangles'],
            [unreal.LinearColor(*v) for v in data['colors']],
            [unreal.Vector2D(*v) for v in data['uvs']], mat, vertex_color_encoding=unreal.AcPreviewVertexColorEncoding.LEGACY_SRGB)
        if not meshes[role]:
            raise RuntimeError('Mesh build failed: '+role)
    active_roles = {key: role for key, role in ROLES.items() if role in meshes}
    index = placements(Path(unreal.Paths.project_content_dir())/'AcAssets', active_roles)
    state = dict(pairs={}, meshes=meshes, material=mat, last=0, tick=None,
                 placement_count=sum(len(v) for v in index.values()))
    setattr(unreal, STATE, state)
    rendition = rendition_subsystem()

    def tick(_delta):
        if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world() != world:
            restore()
            return
        if time.monotonic()-state['last'] < 2:
            return
        state['last'] = time.monotonic()
        enabled = remastered(rendition)
        for key, (source, clone, visible, collision) in list(state['pairs'].items()):
            if not valid(source):
                if valid(clone):
                    clone.get_owner().destroy_actor()
                del state['pairs'][key]
                continue
            source.set_visibility(False if enabled else visible)
            clone.set_visibility(enabled and visible)
            clone.update_instance_transform(0, source.get_world_transform(), True, True, True)
        origin = unreal.GameplayStatics.get_world_origin_location(world)
        for actor in unreal.GameplayStatics.get_all_actors_of_class(world, unreal.Actor):
            for source in actor.get_components_by_class(unreal.StaticMeshComponent):
                if not source.static_mesh or source.get_path_name() in state['pairs']:
                    continue
                if [str(s) for s in source.get_material_slot_names()] != ['surface_0x08000130','surface_0x08000131']:
                    continue
                p = source.get_world_location()
                role = role_at((p.x+origin.x,p.y+origin.y,p.z+origin.z), index)
                if role is None:
                    continue
                clone = unreal.AcHoltburgPreviewLibrary.create_grass_preview(
                    world, meshes[role], [source.get_world_transform()])
                if not clone or clone.get_collision_enabled() != unreal.CollisionEnabled.NO_COLLISION:
                    raise RuntimeError('Furniture must have no added collision')
                clone.get_owner().tags = ['OakFurnitureAudition']
                visible = source.is_visible()
                state['pairs'][source.get_path_name()] = (source,clone,visible,source.get_collision_enabled())
                source.set_visibility(False if enabled else visible)
                clone.set_visibility(enabled and visible)
                print('OAK_FURNITURE_BOUND',role,source.get_path_name())

    state['tick'] = unreal.register_slate_post_tick_callback(tick)
    tick(0)
    print('OAK_FURNITURE_READY', len(state['pairs']), 'loaded;',state['placement_count'],
          'source placements indexed world-wide; source collision retained')


if __name__ == '__main__':
    if len(sys.argv) == 2 and sys.argv[1] == 'restore':
        restore()
    else:
        preview(*sys.argv[1:])
