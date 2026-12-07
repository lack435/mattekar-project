"""Reversible ancient-hearth audition: py <file> <payload-directory> | restore.

The local authored payload is an audition input, never a product dependency.
Exact setup identity selects placements; originals retain collision and Classic.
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
from preview_stone_fireplace import material, hearth_light, light_flicker

STATE = '_arcanum_fireplace_audition'
SLOTS = {'surface_0x08000167', 'surface_0x080001CB', 'surface_0x080001CC',
         'surface_0x080001CD', 'surface_0x080001CE'}


# The payload's vertex colours are the source's per-part tints times a per-stone factor; only
# that factor is used (as a per-stone hash), so each stone takes its own muted tone (#3615).
# Palettes are linear albedo, after the retail hearth: olive hood flags, a grey-lavender
# lintel over tan-grey piers, dark green hearth flags. Coordinates are the hearth's own cm.
STONE = (
    'float h=frac(sin(dot(Colour.rgb,float3(12.9898,78.233,37.719)))*43758.5453); '
    'float grey=dot(Texture.rgb,float3(.2126,.7152,.0722)); '
    # The authored stone map's own relief in value, about 1 at its mean grey.
    'float detail=min(pow(max(grey,.0001),.68)*3.3,2); '
    # Weathered grain and pitting at a few cm, in the hearth's own frame.
    'float3 q=Position*.065; float g=0, a=.55; '
    'for(int o=0;o<4;o++){float3 i=floor(q), r=frac(q); r=r*r*(3-2*r); '
    'float4 k=frac(sin(float4(dot(i,float3(127.1,311.7,74.7)),dot(i+float3(1,0,0),float3(127.1,311.7,74.7)),'
    'dot(i+float3(0,1,0),float3(127.1,311.7,74.7)),dot(i+float3(1,1,0),float3(127.1,311.7,74.7))))*43758.5453); '
    'float4 m=frac(sin(float4(dot(i+float3(0,0,1),float3(127.1,311.7,74.7)),dot(i+float3(1,0,1),float3(127.1,311.7,74.7)),'
    'dot(i+float3(0,1,1),float3(127.1,311.7,74.7)),dot(i+float3(1,1,1),float3(127.1,311.7,74.7))))*43758.5453); '
    'float4 z=lerp(k,m,r.z); float2 y=lerp(z.xy,z.zw,r.y); g+=a*lerp(y.x,y.y,r.x); q*=2.17; a*=.5;} '
    'detail*=lerp(.72,1.18,saturate(g*1.3-.12))*lerp(.75,1,smoothstep(.2,.32,g))*lerp(.82,1.14,frac(h*7.31)); '
    # Each face maps one texture patch: its centre recovers the face-local edge distance.
    'const float2 patch[5]={float2(.42,.90),float2(.55,.70),float2(.38,.50),float2(.55,.33),float2(.72,.16)}; '
    'float2 c=patch[0]; for(int i=1;i<5;i++){if(abs(UV.y-patch[i].y)<abs(UV.y-c.y)){c=patch[i];}} '
    'float2 f=abs((UV-c)/float2(.23,.12))*2; float edge=smoothstep(.78,1,max(f.x,f.y)); '
    'float up=saturate(Normal.z*2-.6); '
    'float n=.5+.3*sin(UV.x*211+sin(UV.y*157))+.2*sin(UV.y*97+UV.x*61); '
    '%s '
    'rock*=detail*lerp(1,.62,edge); '
    # Damp low on the piers; soot climbing from the mouth over the lintel and hood.
    'rock*=lerp(.78,1,smoothstep(-128,-80,Position.z)); '
    'float soot=(1-smoothstep(55,125,abs(Position.x)))*smoothstep(4,20,Position.z)*(1-smoothstep(40,135,Position.z)); '
    'rock*=1-.55*soot; '
    # Moss stays in the joints and on ledges.
    'float moss=saturate((edge*.75+up*.55)*smoothstep(.35,.8,n))*(1-soot)*%s; '
    'return lerp(rock,float3(.035,.058,.014)*lerp(.7,1.2,n),moss);')
PALETTES = {
    'hood': 'float3 rock=h<.5?lerp(float3(.135,.17,.055),float3(.165,.2,.08),h*2):'
            'h<.8?float3(.18,.185,.15):float3(.1,.135,.045);',
    'stone': 'float3 rock=Position.z>11.2?lerp(float3(.2,.19,.22),float3(.24,.225,.255),h):'
             'lerp(float3(.25,.22,.17),float3(.3,.265,.2),h);',
    'hearth': 'float3 rock=lerp(float3(.09,.11,.06),float3(.12,.14,.085),h);',
}
MOSS = {'hood': '.85', 'stone': '.45', 'hearth': '.35'}


def damp_material(role):
    mat = material('stone' if role == 'hood' else role)
    if role not in ('stone', 'hood', 'hearth', 'moss', 'mortar'):
        return mat
    mel = unreal.MaterialEditingLibrary
    vertex = mel.create_material_expression(mat, unreal.MaterialExpressionVertexColor)
    if role == 'mortar':
        # Deep, dark joints between the stones.
        colour = custom(mel, mat, 'return float3(.008,.009,.007);', {'Colour': vertex})
    elif role == 'moss':
        # Dark cushion moss; the source tint only varies it from cushion to cushion.
        colour = custom(mel, mat,
            'float h=frac(sin(dot(Colour.rgb,float3(12.9898,78.233,37.719)))*43758.5453); '
            'return lerp(float3(.022,.034,.01),float3(.034,.048,.014),h);', {'Colour': vertex})
    else:
        # The shared stone builder damps its relief for flat walls; these stones carry it fully.
        relief = mel.create_material_expression(mat, unreal.MaterialExpressionTextureSample)
        relief.set_editor_property('texture', unreal.load_asset('/Game/Mattekar/Rendition/Holtburg/Tavern/T_Stone_normal'))
        relief.set_editor_property('sampler_type', unreal.MaterialSamplerType.SAMPLERTYPE_LINEAR_COLOR)
        bump = custom(mel, mat,
            'return normalize(float3((Encoded.xy*2-1)*1.1,max(.2,Encoded.z*2-1)));', {'Encoded': relief})
        mel.connect_material_property(bump, '', unreal.MaterialProperty.MP_NORMAL)
        uv = mel.create_material_expression(mat, unreal.MaterialExpressionTextureCoordinate)
        position = mel.create_material_expression(mat, unreal.MaterialExpressionLocalPosition)
        normal = mel.create_material_expression(mat, unreal.MaterialExpressionVertexNormalWS)
        sample = mel.create_material_expression(mat, unreal.MaterialExpressionTextureSample)
        sample.set_editor_property('texture', unreal.load_asset('/Game/Mattekar/Rendition/Holtburg/Tavern/T_Stone_base'))
        sample.set_editor_property('sampler_type', unreal.MaterialSamplerType.SAMPLERTYPE_COLOR)
        colour = custom(mel, mat, STONE % (PALETTES[role], MOSS[role]),
            {'Texture': sample, 'Colour': vertex, 'UV': uv, 'Position': position, 'Normal': normal})
    mel.connect_material_property(colour, '', unreal.MaterialProperty.MP_BASE_COLOR)
    mel.recompile_material(mat)
    return mat


def retire(record):
    source = record['source']
    if valid(source):
        source.set_visibility(record['visible'])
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
    print('SWAMP_HEARTH_RESTORED')


def preview(directory):
    restore()
    world = unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world()
    if not world:
        raise RuntimeError('Start PIE first')
    payload = json.loads((Path(directory)/'swamp-fireplace.json').read_text(encoding='ascii'))
    if payload['schema'] != 'mattekar.authored-prop.v1' or payload['spdx_license'] != 'MIT':
        raise ValueError('Expected authored hearth payload')
    meshes = {}
    materials = {}
    for role, data in payload['parts'].items():
        mat = damp_material(role)
        errors = unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(mat)
        if errors:
            raise RuntimeError('; '.join(errors))
        materials[role] = mat
        meshes[role] = unreal.AcHoltburgPreviewLibrary.create_grass_mesh(
            [unreal.Vector(*v) for v in data['vertices']], data['triangles'],
            [unreal.LinearColor(*v) for v in data['colors']],
            [unreal.Vector2D(*v) for v in data['uvs']], mat, vertex_color_encoding=unreal.AcPreviewVertexColorEncoding.LEGACY_SRGB)
        if not meshes[role]:
            raise RuntimeError('Could not build '+role)
    index = placements(Path(unreal.Paths.project_content_dir())/'AcAssets', {0x02000344: 'swamp-hearth'})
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
        effects = any('EFFECTS' in str(r.family) and 'REMASTERED' in str(r.requested)
                      for r in rendition.get_status_snapshot().families)
        for key, record in list(state['pairs'].items()):
            source = record['source']
            if not valid(source):
                retire(record); del state['pairs'][key]; continue
            source.set_visibility(False if enabled else record['visible'])
            draw = enabled and record['visible'] and not source.get_editor_property('hidden_in_game')
            draw &= not source.get_owner().get_editor_property('hidden')
            for part in record['parts']:
                part.set_visibility(draw)
                part.update_instance_transform(0, source.get_world_transform(), True, True, True)
            for mat in record['heat']:
                mat.set_scalar_parameter_value('HeatEnabled', .20 if draw and effects else 0.)
            for i, light in enumerate(record['lights']):
                light.set_visibility(draw and effects)
                light.set_intensity((1700 if i else 1300)*light_flicker(now+record['phase']))
                light.set_light_color(unreal.LinearColor(1,.12,.008,1))
                point = unreal.Vector(1, 12, -88) if i else unreal.Vector(1, -35, -103)
                light.set_world_location(unreal.MathLibrary.transform_location(source.get_world_transform(), point), False, False)
        if now-state['scan'] < 2:
            return
        state['scan'] = now
        origin = unreal.GameplayStatics.get_world_origin_location(world)
        for actor in unreal.GameplayStatics.get_all_actors_of_class(world, unreal.Actor):
            for source in actor.get_components_by_class(unreal.StaticMeshComponent):
                if not source.static_mesh or source.get_path_name() in state['pairs']:
                    continue
                if set(map(str, source.get_material_slot_names())) != SLOTS:
                    continue
                p = source.get_world_location()
                if role_at((p.x+origin.x,p.y+origin.y,p.z+origin.z), index) != 'swamp-hearth':
                    continue
                record = dict(source=source, visible=source.is_visible(), collision=source.get_collision_enabled(),
                              parts=[], lights=[], heat=[], phase=len(state['pairs'])*17.3)
                for role, mesh in meshes.items():
                    part = unreal.AcHoltburgPreviewLibrary.create_grass_preview(world, mesh, [source.get_world_transform()])
                    if not part or part.get_collision_enabled() != unreal.CollisionEnabled.NO_COLLISION:
                        raise RuntimeError('Hearth must add no collision')
                    part.get_owner().tags = ['ArcanumSwampHearthAudition']
                    part.set_visibility(enabled and record['visible'])
                    record['parts'].append(part)
                    if role in ('char','ember'):
                        record['heat'].append(part.create_dynamic_material_instance(0))
                for spill in (False, True):
                    light = hearth_light(source, record['parts'][0].get_owner(), spill)
                    light.set_attenuation_radius(480 if spill else 290)
                    record['lights'].append(light)
                state['pairs'][source.get_path_name()] = record
                source.set_visibility(False if enabled else record['visible'])
                print('SWAMP_HEARTH_BOUND',source.get_path_name())
    state['tick'] = unreal.register_slate_post_tick_callback(tick)
    tick(0)
    print('SWAMP_HEARTH_READY',len(state['pairs']),'loaded placements;',sum(map(len,index.values())),'indexed')


if __name__ == '__main__':
    restore() if sys.argv[1] == 'restore' else preview(sys.argv[1])
