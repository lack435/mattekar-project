"""Local reversible forge audition: py <file> <authored-export-dir> <actor-path>.

The retained AC actor owns interaction, collision, transform and smoke. This
helper adds a reversible visual shell and a small warm glow in Remastered mode.
Use restore to undo or verify to inspect the active binding.
"""
import json
import math
from pathlib import Path
import sys
import time

import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
from preview_oak_furniture import new_material
from preview_bottle_grapes import custom
from preview_holtburg_pedestal import valid, remastered, rendition_subsystem

STATE = '_cooking_forge_audition'
# Name, local position (cm), lumens, radius (cm), source radius (cm).
# A low chamber light warms the recess; a restrained bounce just outside the
# sill reaches a nearby character without lighting the whole village.
GLOW_LIGHTS = (
    ('ForgeChamberGlow', (0, -115, 143), 160, 190, 18),
    ('ForgeMouthSpill', (0, -158, 135), 360, 300, 30),
)


def clay_maps(directory):
    textures = {}
    for channel in ('base', 'normal'):
        name = 'clay_' + channel
        task = unreal.AssetImportTask()
        for key, value in dict(filename=str(directory / (name + '.png')),
                               destination_path='/Game/_LocalArtAuditions/CookingForge',
                               destination_name=name, automated=True,
                               replace_existing=True, save=False).items():
            task.set_editor_property(key, value)
        task.set_editor_property('factory', unreal.TextureFactory())
        unreal.AssetToolsHelpers.get_asset_tools().import_asset_tasks([task])
        tex = unreal.load_asset('/Game/_LocalArtAuditions/CookingForge/' + name)
        if not tex:
            raise RuntimeError('Texture import failed: ' + name)
        tex.set_editor_property('srgb', channel == 'base')
        tex.set_editor_property('compression_settings',
            unreal.TextureCompressionSettings.TC_DEFAULT if channel == 'base'
            else unreal.TextureCompressionSettings.TC_VECTOR_DISPLACEMENTMAP)
        tex.set_editor_property('address_x', unreal.TextureAddress.TA_WRAP)
        tex.set_editor_property('address_y', unreal.TextureAddress.TA_WRAP)
        tex.set_editor_property('never_stream', True)
        textures[channel] = tex
    return textures


def material(role, clay):
    if role in ('iron', 'brace', 'fitting'):
        from preview_iron_chandelier import material as forged_iron_material
        return forged_iron_material(role)
    mat = new_material()
    mat.set_editor_property('used_with_instanced_static_meshes', True)
    mel = unreal.MaterialEditingLibrary
    vertex = mel.create_material_expression(mat, unreal.MaterialExpressionVertexColor)
    colour = vertex
    if role in ('stone', 'arch', 'wood', 'clay', 'mortar', 'soot'):
        prefix = 'T_Board_wall_' if role == 'wood' else 'T_Stone_'
        root = '/Game/Mattekar/Rendition/Holtburg/Tavern/' + prefix
        for channel in ('base', 'normal'):
            tex = clay[channel] if role == 'clay' else unreal.load_asset(root + channel)
            if not tex:
                raise RuntimeError('Missing authored material map: ' + root + channel)
            sample = mel.create_material_expression(mat, unreal.MaterialExpressionTextureSample)
            sample.set_editor_property('texture', tex)
            sample.set_editor_property('sampler_type',
                unreal.MaterialSamplerType.SAMPLERTYPE_COLOR if channel == 'base'
                else unreal.MaterialSamplerType.SAMPLERTYPE_LINEAR_COLOR)
            if channel == 'base':
                colour = custom(mel, mat, 'return Texture.rgb*Tint.rgb;',
                                {'Texture': sample, 'Tint': vertex})
            else:
                normal = custom(mel, mat,
                    'return normalize(float3((Encoded.xy*2-1)*.45,max(.2,Encoded.z*2-1)));',
                    {'Encoded': sample})
                mel.connect_material_property(normal, '', unreal.MaterialProperty.MP_NORMAL)
    mel.connect_material_property(colour, '', unreal.MaterialProperty.MP_BASE_COLOR)
    if role == 'coal':
        uv = mel.create_material_expression(mat, unreal.MaterialExpressionTextureCoordinate)
        clock = mel.create_material_expression(mat, unreal.MaterialExpressionTime)
        enabled = mel.create_material_expression(mat, unreal.MaterialExpressionScalarParameter)
        enabled.set_editor_property('parameter_name', 'HeatEnabled')
        enabled.set_editor_property('default_value', 1.)
        glow = custom(mel, mat,
            'float m=.6+.4*sin(UV.x*85+sin(UV.y*49)*2)*sin(UV.y*63); '
            'return float3(1,.105,.009)*m*(5.5+.4*sin(Time*1.3))*Enabled;',
            {'UV': uv, 'Time': clock, 'Enabled': enabled})
        mel.connect_material_property(glow, '', unreal.MaterialProperty.MP_EMISSIVE_COLOR)
    for value, prop in ((.9, unreal.MaterialProperty.MP_ROUGHNESS),
                        (.2, unreal.MaterialProperty.MP_SPECULAR),
                        (.65 if role == 'iron' else 0, unreal.MaterialProperty.MP_METALLIC)):
        constant = mel.create_material_expression(mat, unreal.MaterialExpressionConstant)
        constant.set_editor_property('r', value)
        mel.connect_material_property(constant, '', prop)
    if role == 'clay':
        from authored_roof_weather import compose
        compose(mat)
    mel.recompile_material(mat)
    return mat


def add_glow(owner):
    from editor_toolset.toolsets.actor import ActorTools
    lights = []
    for name, _, lumens, radius, source_radius in GLOW_LIGHTS:
        light = ActorTools.add_component(owner, unreal.PointLightComponent.static_class(), name)
        light.set_mobility(unreal.ComponentMobility.MOVABLE)
        light.set_light_color(unreal.LinearColor(1, .22, .045, 1))
        light.set_intensity_units(unreal.LightUnits.LUMENS)
        light.set_intensity(lumens)
        light.set_attenuation_radius(radius)
        light.set_source_radius(source_radius)
        light.set_cast_shadows(True)
        light.set_editor_property('affect_translucent_lighting', False)
        lights.append(light)
    return lights


def restore():
    state = getattr(unreal, STATE, None)
    if not state:
        return
    if state['tick'] is not None:
        unreal.unregister_slate_post_tick_callback(state['tick'])
    if valid(state['source']):
        state['source'].set_visibility(state['visible'])
        state['source'].set_hidden_in_game(state.get('hidden', False), False)
    for clone in state['clones']:
        if valid(clone):
            clone.get_owner().destroy_actor()
    setattr(unreal, STATE, None)
    print('COOKING_FORGE_RESTORED')


def verify():
    state = getattr(unreal, STATE, None)
    if not state:
        raise RuntimeError('No active forge audition')
    source = state['source']
    if source.get_collision_enabled() != state['collision']:
        raise RuntimeError('Source collision changed')
    if any(c.get_collision_enabled() != unreal.CollisionEnabled.NO_COLLISION
           for c in state['clones']):
        raise RuntimeError('Audition added collision')
    if source.get_skeletal_mesh_asset() != state['original_mesh']:
        raise RuntimeError('Source mesh changed')
    if len(state['lights']) != len(GLOW_LIGHTS) or not all(valid(l) for l in state['lights']):
        raise RuntimeError('Missing forge glow')
    print('COOKING_FORGE_VERIFIED', source.get_path_name(),
          'retained collision', state['collision'], 'parts', len(state['clones']),
          'triangles', state['triangles'], 'source visible', source.is_visible(),
          'source hidden', source.hidden_in_game,
          'glow lights', len(state['lights']),
          'replacement visible', [c.is_visible() for c in state['clones']])


def preview(directory, actor_path):
    restore()
    world = unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world()
    if not world:
        raise RuntimeError('Start PIE first')
    matches = [a for a in unreal.GameplayStatics.get_all_actors_of_class(world, unreal.Actor)
               if a.get_path_name() == actor_path]
    if len(matches) != 1:
        raise RuntimeError('Resolve the live cooking forge actor before auditioning')
    source = matches[0].get_component_by_class(unreal.SkeletalMeshComponent)
    # Mirrored skeletal meshes have unnamed material slots. The caller resolves
    # this exact actor from live object/setup 0x0200124B through AcBridge first.
    if not source or source.get_num_materials() != 6 or source.get_num_bones() != 2:
        raise RuntimeError('Unexpected cooking forge component layout')
    _, extent = matches[0].get_actor_bounds(False)
    scale = source.get_world_scale()
    if any(abs(actual / s - expected) > 1
           for actual, s, expected in zip((extent.x, extent.y, extent.z),
                                         (scale.x, scale.y, scale.z), (150, 150, 120))):
        raise RuntimeError('Unexpected cooking forge visual envelope')
    directory = Path(directory).resolve()
    data = json.loads((directory / 'cooking-forge.json').read_text(encoding='ascii'))
    if data['schema'] != 'mattekar.authored-prop.v1' or data['spdx_license'] != 'MIT':
        raise ValueError('Expected an original authored prop export')
    for group in data['parts'].values():
        vertices = group['vertices']
        if not vertices:
            raise ValueError('Invalid vertex count')
        if len(vertices) != len(group['uvs']) or len(vertices) != len(group['colors']):
            raise ValueError('Vertex channel length mismatch')
        if any(not math.isfinite(x) for field in ('vertices', 'uvs', 'colors')
               for row in group[field] for x in row):
            raise ValueError('Nonfinite mesh data')
        if any(not (-150 <= x <= 150 and -150 <= y <= 150 and 0 <= z <= 240)
               for x, y, z in vertices):
            raise ValueError('Replacement exceeds the source visual envelope')
        if len(group['triangles']) % 3 or any(i < 0 or i >= len(vertices)
                                             for i in group['triangles']):
            raise ValueError('Invalid triangle indices')
    clay = clay_maps(directory)
    state = dict(source=source, visible=source.is_visible(), hidden=source.hidden_in_game,
                 collision=source.get_collision_enabled(),
                 original_mesh=source.get_skeletal_mesh_asset(),
                 clones=[], meshes=[], materials=[], lights=[], textures=clay, tick=None, last=0,
                 triangles=sum(len(g['triangles']) // 3 for g in data['parts'].values()))
    setattr(unreal, STATE, state)
    try:
        for role, group in data['parts'].items():
            mat = material(role, clay)
            state['materials'].append(mat)
            mesh = unreal.AcHoltburgPreviewLibrary.create_grass_mesh(
                [unreal.Vector(*v) for v in group['vertices']], group['triangles'],
                [unreal.LinearColor(*v) for v in group['colors']],
                [unreal.Vector2D(*v) for v in group['uvs']], mat, vertex_color_encoding=unreal.AcPreviewVertexColorEncoding.LEGACY_SRGB)
            if not mesh:
                raise RuntimeError('Mesh build failed: ' + role)
            state['meshes'].append(mesh)
            clone = unreal.AcHoltburgPreviewLibrary.create_grass_preview(
                world, mesh, [source.get_world_transform()])
            if not clone:
                raise RuntimeError('Mesh placement failed: ' + role)
            state['clones'].append(clone)
            clone.get_owner().tags = ['CookingForgeAudition']
            if clone.get_collision_enabled() != unreal.CollisionEnabled.NO_COLLISION:
                raise RuntimeError('Audition must add no collision')
        state['lights'] = add_glow(state['clones'][0].get_owner())
        rendition = rendition_subsystem()

        def tick(_delta):
            if (not valid(source) or
                    unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world() != world):
                restore()
                return
            if time.monotonic() - state['last'] < .2:
                return
            state['last'] = time.monotonic()
            enabled = remastered(rendition)
            source.set_visibility(False if enabled else state['visible'])
            # Skeletal composition resets the visible flag each native tick.
            # This independent nonpropagating flag hides only the source shell.
            source.set_hidden_in_game(True if enabled else state['hidden'], False)
            visible = enabled and state['visible'] and not source.get_owner().hidden
            for clone in state['clones']:
                clone.set_visibility(visible)
                clone.update_instance_transform(0, source.get_world_transform(), True, True, True)
            shimmer = 1 + .035*math.sin(state['last']*1.7) + .025*math.sin(state['last']*2.8)
            for light, (_, position, lumens, _, _) in zip(state['lights'], GLOW_LIGHTS):
                location = unreal.MathLibrary.transform_location(
                    source.get_world_transform(), unreal.Vector(*position))
                light.set_world_location(location, False, False)
                light.set_visibility(visible)
                light.set_intensity(lumens*shimmer)

        state['tick'] = unreal.register_slate_post_tick_callback(tick)
        tick(0)
        verify()
    except Exception:
        restore()
        raise
    print('COOKING_FORGE_READY', directory)


if __name__ == '__main__':
    if sys.argv[1:] == ['restore']:
        restore()
    elif sys.argv[1:] == ['verify']:
        verify()
    else:
        preview(*sys.argv[1:])
