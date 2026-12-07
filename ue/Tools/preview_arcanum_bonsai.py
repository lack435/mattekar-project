"""Reversible bonsai/dais audition: py <file> <payload.json> | restore.

Exact setup identity selects native fixtures. The optional local authored payload
is not a product build dependency. Collision and Classic remain native-owned.
"""
import json
from pathlib import Path
import sys
import time

import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
from preview_oak_furniture import placements, role_at
from preview_bottle_grapes import custom
from preview_holtburg_pedestal import valid, remastered, rendition_subsystem
from preview_arcanum_buildings import mesh_batches
from preview_holtburg_tavern_patch import material as stone_material

STATE = '_arcanum_bonsai_audition'
ROLES = {0x02000227: 'bonsai', 0x02000275: 'dais'}
SLOTS = {'bonsai': {'surface_0x0800020A', 'surface_0x08000225',
                    'surface_0x08000226', 'surface_0x08000227'},
         'dais': {'surface_0x08000102', 'surface_0x080001A2'}}


def material(role):
    mat = unreal.new_object(unreal.Material)
    mat.set_editor_property('used_with_instanced_static_meshes', True)
    mat.set_editor_property('two_sided', role == 'leaf')
    mel = unreal.MaterialEditingLibrary
    vertex = mel.create_material_expression(mat, unreal.MaterialExpressionVertexColor)
    uv = mel.create_material_expression(mat, unreal.MaterialExpressionTextureCoordinate)
    noise = custom(mel, mat,
        'float2 p=UV*float2(23,29); '
        'float n=.5+.22*sin(p.x+sin(p.y*1.7))+.15*sin(p.y*2.3+p.x*.7)'
        '+.08*sin(p.x*7.1+p.y*5.7); '
        'return float3(saturate(n),.5+.5*sin(p.x*41.1+p.y*29.7),'
        '.5+.5*sin(p.x*71.3)*sin(p.y*67.7));', {'UV': uv})
    color = custom(mel, mat, 'return Colour.rgb*lerp(.65,1.15,Noise.x);',
                   {'Colour': vertex, 'Noise': noise})
    roughness = {'bark': .88, 'ceramic': .26,
                 'soil': .97, 'moss': .94, 'leaf': .62}[role]
    if role == 'bark':
        sample = mel.create_material_expression(mat, unreal.MaterialExpressionTextureSample)
        texture = unreal.load_asset('/Game/Mattekar/Rendition/Holtburg/Tavern/T_Board_wall_base')
        if not texture:
            raise RuntimeError('Missing authored oak texture')
        sample.set_editor_property('texture', texture)
        sample.set_editor_property('sampler_type', unreal.MaterialSamplerType.SAMPLERTYPE_COLOR)
        mel.connect_material_expressions(uv, '', sample, 'UVs')
        code = ('float grey=dot(Texture.rgb,float3(.2126,.7152,.0722)); '
                'return Colour.rgb*lerp(.36,1.55,pow(max(grey,.0001),.42))*lerp(.85,1.1,Noise.y);')
        color = custom(mel, mat, code, {'Texture': sample, 'Colour': vertex, 'Noise': noise})
        normal_map = mel.create_material_expression(mat, unreal.MaterialExpressionTextureSample)
        normal_map.set_editor_property('texture', unreal.load_asset('/Game/Mattekar/Rendition/Holtburg/Tavern/T_Board_wall_normal'))
        normal_map.set_editor_property('sampler_type', unreal.MaterialSamplerType.SAMPLERTYPE_LINEAR_COLOR)
        mel.connect_material_expressions(uv, '', normal_map, 'UVs')
        normal = custom(mel, mat,
            'return normalize(float3((Encoded.xy*2-1)*.35,max(.2,Encoded.z*2-1)));', {'Encoded': normal_map})
        mel.connect_material_property(normal, '', unreal.MaterialProperty.MP_NORMAL)
    elif role == 'ceramic':
        color = custom(mel, mat,
            'return Colour.rgb*lerp(.72,1.38,Noise.x)+float3(.006,.013,.010)*Noise.z;',
            {'Colour': vertex, 'Noise': noise})
    elif role == 'leaf':
        tone = custom(mel, mat, 'return Shade.xxx;', {'Shade': vertex})
        mel.connect_material_expressions(vertex, 'A', tone, 'Shade')
        color = custom(mel, mat,
            'float x=abs(UV.x-.5)*2; '
            'float midrib=1-smoothstep(.015,.048,x); '
            'float vein=1-smoothstep(.016,.065,abs(frac((UV.y-x*.34)*7)-.5)); '
            'float3 leaf=Colour.rgb*lerp(.55,1.40,Tone)*lerp(.90,1.05,Noise.y); '
            'return leaf*(1+midrib*.24+vein*.10)+float3(.007,.009,.001)*Tone;',
            {'Colour': vertex, 'UV': uv, 'Noise': noise, 'Tone': tone})
    mel.connect_material_property(color, '', unreal.MaterialProperty.MP_BASE_COLOR)
    rough = custom(mel, mat, 'return saturate('+str(roughness)+'+(Noise.x-.5)*.12).xxx;', {'Noise': noise})
    mel.connect_material_property(rough, '', unreal.MaterialProperty.MP_ROUGHNESS)
    spec = mel.create_material_expression(mat, unreal.MaterialExpressionConstant)
    spec.set_editor_property('r', .5 if role == 'ceramic' else .25)
    mel.connect_material_property(spec, '', unreal.MaterialProperty.MP_SPECULAR)
    mel.recompile_material(mat)
    errors = unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(mat)
    if errors:
        raise RuntimeError('; '.join(errors))
    return mat


def retire(record):
    if valid(record['source']):
        record['source'].set_visibility(record['visible'])
    for part in record['parts']:
        if valid(part):
            part.get_owner().destroy_actor()


def restore():
    state = getattr(unreal, STATE, None)
    if not state:
        return
    if state['tick']:
        unreal.unregister_slate_post_tick_callback(state['tick'])
    for record in state['pairs'].values():
        retire(record)
    setattr(unreal, STATE, None)
    print('ARCANUM_BONSAI_RESTORED')


def preview(filename):
    world = unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world()
    if not world:
        raise RuntimeError('Start PIE first')
    payload = json.loads(Path(filename).read_text(encoding='ascii'))
    if payload['schema'] != 'mattekar.authored-prop.v1' or payload['spdx_license'] != 'MIT':
        raise ValueError('Expected authored prop payload')
    materials = {}
    for groups in payload['fixtures'].values():
        for role in groups:
            textures = {'stone': {channel: unreal.load_asset('/Game/Mattekar/Rendition/Holtburg/Tavern/T_Stone_'+channel)
                                   for channel in ('base', 'normal')}} if role == 'stone' else {}
            if role == 'stone' and not all(textures['stone'].values()):
                raise RuntimeError('Missing authored stone textures')
            mat = (stone_material(textures, Path(filename).with_name('dais_stone.hlsl'), 0)
                   if role == 'stone' else material(role))
            errors = unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(mat)
            if errors:
                raise RuntimeError('; '.join(errors))
            materials[role] = mat
    meshes = {}
    for fixture, groups in payload['fixtures'].items():
        meshes[fixture] = []
        for role, data in groups.items():
            for batch in mesh_batches(data):
                mesh = unreal.AcHoltburgPreviewLibrary.create_grass_mesh(
                    [unreal.Vector(*v) for v in batch['vertices']], batch['triangles'],
                    [unreal.LinearColor(*v) for v in batch['colors']],
                    [unreal.Vector2D(*v) for v in batch['uvs']], materials[role], vertex_color_encoding=unreal.AcPreviewVertexColorEncoding.LEGACY_SRGB)
                if not mesh:
                    raise RuntimeError('Could not build '+fixture+' '+role)
                meshes[fixture].append(mesh)
    index = placements(Path(unreal.Paths.project_content_dir())/'AcAssets', ROLES)
    # The shared stone dais keeps the same design at every native placement.
    restore()
    state = dict(pairs={}, meshes=meshes, materials=materials, tick=None, scan=0, update=0)
    setattr(unreal, STATE, state)
    rendition = rendition_subsystem()

    def tick(_delta):
        if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world() != world:
            restore()
            return
        now = time.monotonic()
        if now-state['update'] < 1/30:
            return
        state['update'] = now
        enabled = remastered(rendition)
        for key, record in list(state['pairs'].items()):
            source = record['source']
            if not valid(source):
                retire(record)
                del state['pairs'][key]
                continue
            source.set_visibility(False if enabled else record['visible'])
            draw = enabled and record['visible'] and not source.get_editor_property('hidden_in_game')
            draw &= not source.get_owner().get_editor_property('hidden')
            for part in record['parts']:
                part.set_visibility(draw)
                part.update_instance_transform(0, source.get_world_transform(), True, True, True)
        if now-state['scan'] < 2:
            return
        state['scan'] = now
        origin = unreal.GameplayStatics.get_world_origin_location(world)
        for actor in unreal.GameplayStatics.get_all_actors_of_class(world, unreal.Actor):
            for source in actor.get_components_by_class(unreal.StaticMeshComponent):
                if not source.static_mesh or source.get_path_name() in state['pairs']:
                    continue
                slots = set(map(str, source.get_material_slot_names()))
                if slots not in SLOTS.values():
                    continue
                p = source.get_world_location()
                role = role_at((p.x+origin.x,p.y+origin.y,p.z+origin.z), index)
                if role not in SLOTS or slots != SLOTS[role]:
                    continue
                record = dict(source=source, role=role, visible=source.is_visible(),
                              collision=source.get_collision_enabled(), parts=[])
                # Register first so a partial instantiation can also be restored.
                state['pairs'][source.get_path_name()] = record
                for mesh in meshes[role]:
                    part = unreal.AcHoltburgPreviewLibrary.create_grass_preview(world, mesh, [source.get_world_transform()])
                    if not part:
                        raise RuntimeError('Failed to create '+role)
                    part.get_owner().tags = ['ArcanumBonsaiAudition']
                    record['parts'].append(part)
                    if part.get_collision_enabled() != unreal.CollisionEnabled.NO_COLLISION:
                        raise RuntimeError('Bonsai must add no collision')
                    part.set_visibility(enabled and record['visible'])
                source.set_visibility(False if enabled else record['visible'])
                print('ARCANUM_BONSAI_BOUND', role, source.get_path_name())
    try:
        state['tick'] = unreal.register_slate_post_tick_callback(tick)
        tick(0)
        print('ARCANUM_BONSAI_READY', len(state['pairs']), 'loaded fixtures')
    except Exception:
        restore()
        raise


if __name__ == '__main__':
    restore() if sys.argv[1] == 'restore' else preview(sys.argv[1])
