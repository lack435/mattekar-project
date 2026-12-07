"""Reversible global hearth study: py <file> <exports> [connector-exports] | restore.

Original source components retain their meshes, transforms and collision.
"""
import json
import math
from pathlib import Path
import sys
import time
import zlib

import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
from preview_oak_furniture import placements, role_at, new_material
from preview_bottle_grapes import custom
from preview_holtburg_pedestal import valid, remastered, rendition_subsystem

STATE = '_stone_fireplace_audition'
ROLES = {0x01000A2F: 'fireplace', 0x01000BC8: 'connector'}
SLOTS = {'fireplace': {'surface_0x080001CB', 'surface_0x08000371', 'surface_0x080001A5',
                       'surface_0x080005E0', 'surface_0x080005E1', 'surface_0x080005E2'},
         'connector': {'surface_0x080001A5'}}


def material(role, asset_path=None):
    mat = new_material(asset_path)
    mat.set_editor_property('used_with_instanced_static_meshes', True)
    mel = unreal.MaterialEditingLibrary
    vertex = mel.create_material_expression(mat, unreal.MaterialExpressionVertexColor)
    colour = vertex
    if role in ('char', 'ember'):
        uv = mel.create_material_expression(mat, unreal.MaterialExpressionTextureCoordinate)
        clock = mel.create_material_expression(mat, unreal.MaterialExpressionTime)
        fissure = custom(mel, mat,
            'float2 p=UV*float2(11,17); '
            'p+=float2(sin(p.y*1.37)+sin(p.y*3.91)*.3,sin(p.x*1.83))*.42; '
            'float2 cell=floor(p), f=frac(p); float d1=100,d2=100; float2 nearest=0; '
            'for(int y=-2;y<=2;y++){for(int x=-2;x<=2;x++){ '
            'float2 g=float2(x,y), id=cell+g; '
            'float2 h=frac(sin(float2(dot(id,float2(127.1,311.7)), '
            'dot(id,float2(269.5,183.3))))*43758.5453); '
            'float2 r=g+.04+h*.92-f; float d=dot(r,r); '
            'if(d<d1){d2=d1;d1=d;nearest=id;}else{d2=min(d2,d);} }} '
            'float heat=frac(sin(dot(nearest,float2(41.7,289.1)))*17341.731); '
            'float edge=1-smoothstep(.018,.12,sqrt(d2)-sqrt(d1)); '
            'float broken=smoothstep(-.1,.65,sin(p.x*2.83+sin(p.y*3.2))*sin(p.y*1.7)); '
            'return float3(edge*broken,heat,saturate(sqrt(d1)));', {'UV': uv})
        colour = custom(mel, mat,
            ('return Colour.rgb*lerp(.8,1.0,Crack.z)*lerp(1,.3,Crack.x);'
             if role == 'char' else
             'return Colour.rgb*lerp(.35,1.3,Crack.y)*lerp(1,.15,Crack.x);'),
            {'Crack': fissure, 'Colour': vertex})
        flicker = custom(mel, mat,
            'float3 p=Time*float3(.8,4.7,11.3)+Crack.y*float3(71,113,173); '
            'float3 i=floor(p), f=frac(p); f=f*f*(3-2*f); '
            'float3 a=frac(sin(i*127.1+float3(3,17,43))*43758.5453); '
            'float3 b=frac(sin((i+1)*127.1+float3(3,17,43))*43758.5453); '
            'float3 n=lerp(a,b,f); '
            'return float3(.25+1.05*n.x+.55*n.y+.15*n.z,n.x,n.y);',
            {'Crack': fissure, 'Time': clock})
        glow = custom(mel, mat,
            ('float heat=smoothstep(.25,.9,Crack.y); '
             'float hot=Crack.x*(.25+.75*heat)+heat*(1-Crack.z)*.15; '
             'return lerp(float3(1,.035,.002),float3(1,.18,.012),'
             'saturate(heat*.7+Flicker.y*.3))*hot*85*Flicker.x;'
             if role == 'char' else
             'float heat=smoothstep(.18,.85,Crack.y); '
             'return lerp(float3(1,.035,.002),float3(1,.24,.018),'
             'saturate(heat*.7+Flicker.y*.3))*'
             '(Crack.x*.65+heat*(1-Crack.z)*.8)*240*Flicker.x;'),
            {'Crack': fissure, 'Flicker': flicker})
        heat_enabled = mel.create_material_expression(mat, unreal.MaterialExpressionScalarParameter)
        heat_enabled.set_editor_property('parameter_name', 'HeatEnabled')
        heat_enabled.set_editor_property('default_value', 1.)
        emission = mel.create_material_expression(mat, unreal.MaterialExpressionMultiply)
        mel.connect_material_expressions(glow, '', emission, 'A')
        mel.connect_material_expressions(heat_enabled, '', emission, 'B')
        mel.connect_material_property(emission, '', unreal.MaterialProperty.MP_EMISSIVE_COLOR)
    # Clay (the cooking stove's joints) takes the stone's grain under its own tint.
    if role in ('stone', 'hearth', 'soot', 'wood', 'clay'):
        prefix = 'T_Board_wall_' if role == 'wood' else 'T_Stone_'
        root = '/Game/Mattekar/Rendition/Holtburg/Tavern/'+prefix
        for channel in ('base', 'normal'):
            texture = unreal.load_asset(root+channel)
            if texture is None:
                raise RuntimeError('Missing authored texture: '+root+channel)
            sample = mel.create_material_expression(mat, unreal.MaterialExpressionTextureSample)
            sample.set_editor_property('texture', texture)
            sample.set_editor_property('sampler_type', unreal.MaterialSamplerType.SAMPLERTYPE_COLOR
                                      if channel == 'base' else unreal.MaterialSamplerType.SAMPLERTYPE_LINEAR_COLOR)
            if channel == 'base':
                colour = custom(mel, mat, 'return Texture.rgb*Colour.rgb;',
                                {'Texture': sample, 'Colour': vertex})
            else:
                normal = custom(mel, mat,
                    'return normalize(float3((Encoded.xy*2-1)*.4,max(.2,Encoded.z*2-1)));',
                    {'Encoded': sample})
                mel.connect_material_property(normal, '', unreal.MaterialProperty.MP_NORMAL)
    if not mel.connect_material_property(colour, '', unreal.MaterialProperty.MP_BASE_COLOR):
        raise RuntimeError('Could not connect fireplace colour')
    for value, prop in ((.9, unreal.MaterialProperty.MP_ROUGHNESS),
                        (.2, unreal.MaterialProperty.MP_SPECULAR)):
        node = mel.create_material_expression(mat, unreal.MaterialExpressionConstant)
        node.set_editor_property('r', value)
        mel.connect_material_property(node, '', prop)
    mel.recompile_material(mat)
    return mat


def hearth_light(source, owner, spill=False):
    from editor_toolset.toolsets.actor import ActorTools
    light = ActorTools.add_component(owner, unreal.PointLightComponent.static_class(),
                                     'FireplaceSpillPreview' if spill else 'FireplaceGlowPreview')
    light.set_mobility(unreal.ComponentMobility.MOVABLE)
    light.set_light_color(unreal.LinearColor(1, .24, .055, 1))
    light.set_intensity_units(unreal.LightUnits.LUMENS)
    light.set_intensity(2200 if spill else 1600)
    light.set_attenuation_radius(900 if spill else 400)
    light.set_source_radius(85 if spill else 24)
    light.set_cast_shadows(True)
    light.set_editor_property('affect_translucent_lighting', False)
    update_light(light, source, spill)
    return light


def update_light(light, source, spill=False):
    position = unreal.MathLibrary.transform_location(
        source.get_world_transform(), unreal.Vector(-130, 0, -65) if spill
        else unreal.Vector(-43, 0, -98))
    light.set_world_location(position, False, False)


def smooth_noise(t, seed):
    index = math.floor(t)
    f = t-index
    f = f*f*(3-2*f)
    a = (math.sin(index*127.1+seed)*43758.5453) % 1
    b = (math.sin((index+1)*127.1+seed)*43758.5453) % 1
    return a+(b-a)*f


def light_flicker(t):
    # Slow changes in heat, irregular flutter, and a small faster shimmer.
    return (.6+.38*smooth_noise(t*.8, 3)+.3*smooth_noise(t*4.7, 17)
            +.14*smooth_noise(t*11.3, 43))


def restore():
    state = getattr(unreal, STATE, None)
    if not state:
        return
    unreal.unregister_slate_post_tick_callback(state['tick'])
    for light in state.get('lights', {}).values():
        if valid(light):
            light.destroy_component(light.get_owner())
    for light in state.get('spill_lights', {}).values():
        if valid(light):
            light.destroy_component(light.get_owner())
    for source, clones, visible, collision in state['pairs'].values():
        if valid(source):
            source.set_visibility(visible)
        for clone in clones:
            if valid(clone):
                clone.get_owner().destroy_actor()
    setattr(unreal, STATE, None)
    print('STONE_FIREPLACE_RESTORED')


def load_meshes(path, mats):
    if 'reference' in (p.lower() for p in path.parts):
        raise ValueError('Authored exports required')
    data = json.loads(path.read_text(encoding='ascii'))
    if data['schema'] != 'mattekar.authored-prop.v1' or data['spdx_license'] != 'MIT':
        raise ValueError('Expected authored prop export')
    meshes = []
    for role, group in data['parts'].items():
        if any(not math.isfinite(x) for v in group['vertices'] for x in v):
            raise ValueError('Nonfinite vertex')
        if role not in mats:
            mats[role] = material(role)
        mesh = unreal.AcHoltburgPreviewLibrary.create_grass_mesh(
            [unreal.Vector(*v) for v in group['vertices']], group['triangles'],
            [unreal.LinearColor(*v) for v in group['colors']],
            [unreal.Vector2D(*v) for v in group['uvs']], mats[role], vertex_color_encoding=unreal.AcPreviewVertexColorEncoding.LEGACY_SRGB)
        if not mesh:
            raise RuntimeError('Could not build '+role)
        meshes.append(mesh)
    return meshes


def preview(directory, connector_directory=None):
    restore()
    world = unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world()
    if not world:
        raise RuntimeError('Start PIE first')
    mats = {}
    meshes = {'fireplace': load_meshes(Path(directory).resolve()/'fireplace.json', mats)}
    if connector_directory:
        meshes['connector'] = load_meshes(Path(connector_directory).resolve()/'connector.json', mats)
    roles = {key: role for key, role in ROLES.items() if role in meshes}
    index = placements(Path(unreal.Paths.project_content_dir())/'AcAssets', roles)
    state = dict(pairs={}, lights={}, spill_lights={}, phases={}, materials=mats, meshes=meshes,
                 last=0, light_last=0, tick=None, roles={},
                 placement_count=sum(len(v) for v in index.values()))
    setattr(unreal, STATE, state)
    rendition = rendition_subsystem()

    def tick(_delta):
        if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world() != world:
            restore()
            return
        now = time.monotonic()
        enabled = remastered(rendition)
        if now-state['light_last'] >= 1/30:
            state['light_last'] = now
            for key, light in state['lights'].items():
                source, clones, visible, collision = state['pairs'][key]
                if valid(light):
                    light.set_visibility(enabled and visible and valid(source))
                    light.set_intensity(1600*light_flicker(now+state['phases'][key]))
                spill = state['spill_lights'].get(key)
                if spill and valid(spill):
                    spill.set_visibility(enabled and visible and valid(source))
                    spill.set_intensity(2200*(.5+.5*light_flicker(now+state['phases'][key])))
        if now-state['last'] < 2:
            return
        state['last'] = now
        for key, (source, clones, visible, collision) in list(state['pairs'].items()):
            if not valid(source):
                light = state['lights'].pop(key, None)
                state['phases'].pop(key, None)
                if light and valid(light):
                    light.destroy_component(light.get_owner())
                spill = state['spill_lights'].pop(key, None)
                if spill and valid(spill):
                    spill.destroy_component(spill.get_owner())
                for clone in clones:
                    if valid(clone):
                        clone.get_owner().destroy_actor()
                del state['pairs'][key]
                state['roles'].pop(key, None)
                continue
            light = state['lights'].get(key)
            if light and valid(light):
                update_light(light, source)
            spill = state['spill_lights'].get(key)
            if spill and valid(spill):
                update_light(spill, source, True)
            source.set_visibility(False if enabled else visible)
            for clone in clones:
                clone.set_visibility(enabled and visible)
                clone.update_instance_transform(0, source.get_world_transform(), True, True, True)
        origin = unreal.GameplayStatics.get_world_origin_location(world)
        for actor in unreal.GameplayStatics.get_all_actors_of_class(world, unreal.Actor):
            for source in actor.get_components_by_class(unreal.StaticMeshComponent):
                if not source.static_mesh or source.get_path_name() in state['pairs']:
                    continue
                slots = {str(s) for s in source.get_material_slot_names()}
                if slots not in SLOTS.values():
                    continue
                p = source.get_world_location()
                role = role_at((p.x+origin.x, p.y+origin.y, p.z+origin.z), index)
                if role is None or slots != SLOTS[role]:
                    continue
                clones = []
                for mesh in meshes[role]:
                    clone = unreal.AcHoltburgPreviewLibrary.create_grass_preview(
                        world, mesh, [source.get_world_transform()])
                    if not clone or clone.get_collision_enabled() != unreal.CollisionEnabled.NO_COLLISION:
                        raise RuntimeError('Fireplace preview must have no collision')
                    clone.get_owner().tags = ['StoneFireplaceAudition']
                    clones.append(clone)
                visible = source.is_visible()
                state['pairs'][source.get_path_name()] = (
                    source, clones, visible, source.get_collision_enabled())
                state['roles'][source.get_path_name()] = role
                if role == 'fireplace':
                    light = hearth_light(source, clones[0].get_owner())
                    light.set_visibility(enabled and visible)
                    state['lights'][source.get_path_name()] = light
                    spill = hearth_light(source, clones[0].get_owner(), True)
                    spill.set_visibility(enabled and visible)
                    state['spill_lights'][source.get_path_name()] = spill
                    state['phases'][source.get_path_name()] = (
                        zlib.crc32(source.get_path_name().encode('utf-8'))/0xFFFFFFFF*200)
                source.set_visibility(False if enabled else visible)
                for clone in clones:
                    clone.set_visibility(enabled and visible)

    state['tick'] = unreal.register_slate_post_tick_callback(tick)
    tick(0)
    print('STONE_FIREPLACE_READY', len(state['pairs']), 'loaded;', state['placement_count'],
          'world-wide placements indexed; original collision retained')
    print('HEARTH_ROLE_COUNTS', {role: list(state['roles'].values()).count(role) for role in meshes})


if __name__ == '__main__':
    if len(sys.argv) == 2 and sys.argv[1] == 'restore':
        restore()
    else:
        preview(sys.argv[1], sys.argv[2] if len(sys.argv) > 2 else None)
