"""Reversible first Arcanum audition using explicit local authored payloads.

Run in PIE near eastern Arwic: py <script> <payload-directory>. The payload is
an audition input, never a product build dependency. No assets are saved.
"""
import builtins
import json
from pathlib import Path
import sys
import time
import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
from preview_holtburg_tavern_patch import material

TOWN = '/Game/Mattekar/Rendition/Holtburg/Town/'
PLACEMENTS = (
    ('01002383', 3812400, -3253200, 4200),
    ('01002383', 3812400, -3248400, 4200),
    ('0100228B', 3812091.1, -3251011.4, 4200),
)
EXTERIOR_FINISH = {
    '08000711': 3, '08000722': 1, '08000723': 2,
    '080008E0': 5, '080008F4': 6, '08000909': 0, '08000724': 5,
    '080008DE': 1, '080008F3': 4, '08000914': 7,
}
ROOM_FINISH = {
    '0800032A': 'Remaster/M_Planks', '08000723': 'Remaster/M_Joinery',
    '08000909': 'TowerHouse/M_interior_stone',
    '08000908': 'GeneralStore/M_BasementWall', '080001A5': 'GeneralStore/M_BasementWall',
    '08000372': 'GeneralStore/M_StoneFloor',
}
# These are existing glazed surfaces. Empty apertures receive no added panes.
ROOM_SURFACE_FINISH = {'08000722': 1, '080008DE': 1, '08000724': 5, '080008E0': 5, '080008F4': 6}


def valid(obj):
    try:
        return bool(obj) and unreal.SystemLibrary.is_valid(obj)
    except (TypeError, ReferenceError):
        return False


def mesh_batches(source):
    """Keep transient meshes inside the existing helper's 20,000-vertex limit."""
    batch = dict(vertices=[], triangles=[], colors=[], uvs=[])
    remap = {}
    for offset in range(0, len(source['triangles']), 3):
        triangle = source['triangles'][offset:offset+3]
        if (len(remap)+sum(index not in remap for index in triangle) > 18000
                or len(batch['triangles'])+3 > 84000):
            yield batch
            batch = dict(vertices=[], triangles=[], colors=[], uvs=[])
            remap = {}
        for index in triangle:
            if index not in remap:
                remap[index] = len(remap)
                for key in ('vertices', 'colors', 'uvs'):
                    batch[key].append(source[key][index])
            batch['triangles'].append(remap[index])
    if batch['triangles']:
        yield batch


def mask_native_roof(finish):
    """Authored slate and underlay replace only the native roof's presentation."""
    finish.set_editor_property('blend_mode', unreal.BlendMode.BLEND_MASKED)
    zero = unreal.MaterialEditingLibrary.create_material_expression(finish, unreal.MaterialExpressionConstant)
    zero.set_editor_property('r', 0)
    if not unreal.MaterialEditingLibrary.connect_material_property(zero, '', unreal.MaterialProperty.MP_OPACITY_MASK):
        raise RuntimeError('Cannot mask covered native roof')
    unreal.MaterialEditingLibrary.recompile_material(finish)


def shop_ceiling(component):
    """Only the small shop ceiling and lobby; exclude floor and tower joinery."""
    lower, upper = component.get_local_bounds()
    return ((abs(lower.x+568) < 1 and abs(upper.z-687) < 1)
            or (abs(lower.x+225) < 1 and abs(upper.z-287) < 1))


def tower_window_joinery(component):
    """The small tower room's window rails share a slot with its upright posts."""
    lower, upper = component.get_local_bounds()
    return all(abs(actual-expected)<.2 for actual,expected in
               zip((*lower.to_tuple(),*upper.to_tuple()),(412,-435,0,902,445,1210)))


def large_door_joinery_role(component):
    """Surveyed 190 x 250 cm door tunnels; exclude walls, windows and basements."""
    slots = {str(name) for name in component.get_material_slot_names()}
    if slots != {'surface_0x08000722', 'surface_0x08000723'}:
        return None
    lower, upper = component.get_local_bounds()
    width, depth = upper.x-lower.x, upper.y-lower.y
    if (min(abs(lower.z),abs(lower.z-480))>.2 or abs(upper.z-lower.z-250)>.2
            or abs(max(width,depth)-190.46)>1 or not 20<min(width,depth)<120):
        return None
    return 16 if width>depth else 15


def basement_door_reveal(component):
    """Only the two small doorway tunnels replaced by full-depth oak casings."""
    slots = {str(name) for name in component.get_material_slot_names()}
    if slots != {'surface_0x08000722', 'surface_0x08000723'}:
        return False
    lower, upper = component.get_local_bounds()
    bounds = (*lower.to_tuple(), *upper.to_tuple())
    return any(all(abs(actual-expected)<.2 for actual,expected in zip(bounds,rulers))
               for rulers in ((-102,-660.190,-480,-72,-469.731,-230),
                              (-102,-60.190,-480,-62,130.269,-230)))


def shop_tower_door_reveal(component):
    """Only the small shop/tower passage covered by the full-depth oak casing."""
    slots = {str(name) for name in component.get_material_slot_names()}
    if slots != {'surface_0x0800032A', 'surface_0x08000722'}:
        return False
    lower, upper = component.get_local_bounds()
    return all(abs(actual-expected)<.2 for actual,expected in
               zip((*lower.to_tuple(),*upper.to_tuple()),(392,-5.269,0,412,185.190,247)))


def stair_sources(world, sources):
    """Match the separate stair fixtures at the three surveyed placements."""
    result = []
    for actor in unreal.GameplayStatics.get_all_actors_of_class(world, unreal.Actor):
        for component in actor.get_components_by_class(unreal.StaticMeshComponent):
            if not component.static_mesh:
                continue
            slots = [str(name) for name in component.get_material_slot_names()]
            if slots != ['surface_0x08000131', 'surface_0x080001C8', 'surface_0x0800053C']:
                continue
            lower, upper = component.get_local_bounds()
            for source, identity in sources:
                if identity == '01002383':
                    if abs(lower.x+225)>1 or abs(upper.x-325)>1 or abs(upper.z-480)>1:
                        continue
                    origins = ((485.5,355,0),(538.7,794.95,-480))
                elif identity == '0100228B':
                    if abs(lower.x+99.5)>1 or abs(upper.x-99.5)>1 or abs(upper.z-405)>1:
                        continue
                    origins = ((801,140,-400),)
                else:
                    continue
                position = unreal.MathLibrary.inverse_transform_location(
                    source.get_world_transform(), component.get_world_location())
                if any(abs(position.x-x)<2 and abs(position.y+y)<2 and abs(position.z-z)<2
                       for x,y,z in origins):
                    result.append((component, identity))
                    break
    return result


def ceiling_material(directory):
    maps = {channel: unreal.load_asset('/Game/Mattekar/Rendition/Holtburg/Tavern/T_Board_floor_'+channel)
            for channel in ('base', 'normal', 'orm')}
    if not all(maps.values()):
        raise RuntimeError('Missing accepted Holtburg board maps')
    return material({'floor': maps}, Path(directory)/'ceiling.hlsl', 0, model_space=True)


def window_joinery_material(directory):
    maps = {channel: unreal.load_asset('/Game/Mattekar/Rendition/Holtburg/Tavern/T_Board_floor_'+channel)
            for channel in ('base', 'normal', 'orm')}
    if not all(maps.values()):
        raise RuntimeError('Missing accepted Holtburg board maps')
    return material({'floor': maps}, Path(directory)/'window_joinery.hlsl', 1, model_space=True)


def door_joinery_material(directory, kind):
    maps = {channel: unreal.load_asset('/Game/Mattekar/Rendition/Holtburg/Tavern/T_Board_floor_'+channel)
            for channel in ('base', 'normal', 'orm')}
    if not all(maps.values()):
        raise RuntimeError('Missing accepted Holtburg board maps')
    return material({'floor': maps}, Path(directory)/'door_joinery.hlsl', kind, model_space=True)


def plaster_material(directory):
    maps = {channel: unreal.load_asset('/Game/Mattekar/Rendition/Holtburg/Tavern/T_Plaster_'+channel)
            for channel in ('base', 'normal', 'orm')}
    if not all(maps.values()):
        raise RuntimeError('Missing accepted Holtburg plaster maps')
    return material({'stone': maps}, Path(directory)/'plaster.hlsl', 0)


def entrance_roof_materials(directory):
    maps = {channel: unreal.load_asset('/Game/Mattekar/Rendition/Holtburg/Grocer/T_Thatch_'+channel)
            for channel in ('base', 'normal')}
    if not all(maps.values()):
        raise RuntimeError('Missing accepted cottage straw maps')
    return {12: material({'reed': maps}, Path(directory)/'straw.hlsl', 12),
            13: roof_greenery_material(directory)}


def roof_greenery_material(directory):
    leaf = unreal.load_asset('/Game/Mattekar/Rendition/WorldArt/TemperateCorner/T_BroadleafLeafAtlas')
    if not leaf:
        raise RuntimeError('Missing authored broadleaf atlas')
    return material({'leaf': {'base': leaf}}, Path(directory)/'roof_greenery.hlsl', 13)


def window_material(directory):
    finish = material({}, Path(directory)/'windows.hlsl', 5, model_space=True)
    mel = unreal.MaterialEditingLibrary
    colour = mel.get_material_property_input_node(finish, unreal.MaterialProperty.MP_BASE_COLOR)
    glow = mel.create_material_expression(finish, unreal.MaterialExpressionCustom)
    source = unreal.CustomInput()
    source.set_editor_property('input_name', 'Colour')
    glow.set_editor_property('inputs', [source])
    glow.set_editor_property('output_type', unreal.CustomMaterialOutputType.CMOT_FLOAT3)
    glow.set_editor_property('code', 'return max(Colour-float3(.045,.049,.044),0)*20.0;')
    if not mel.connect_material_expressions(colour, '', glow, 'Colour'):
        raise RuntimeError('Cannot connect warm window glass')
    if not mel.connect_material_property(glow, '', unreal.MaterialProperty.MP_EMISSIVE_COLOR):
        raise RuntimeError('Cannot connect window glow')
    mel.recompile_material(finish)
    return finish


def restore():
    state = getattr(builtins, 'arcanum_preview', None)
    if not state:
        return
    if state['tick'] is not None:
        unreal.unregister_slate_post_tick_callback(state['tick'])
    for actor in state['actors']:
        if valid(actor):
            actor.destroy_actor()
    restored = 0
    for component, slot, previous, replacement in state['originals']:
        if valid(component) and component.get_material(slot) == replacement:
            component.set_material(slot, previous)
            restored += 1
    builtins.arcanum_preview = None
    print('ARCANUM_RESTORED', restored, 'surface slots')


def preview(directory):
    restore()
    directory = Path(directory)
    data = json.loads((directory/'architecture.json').read_text(encoding='ascii'))
    world = unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world()
    if not world:
        raise RuntimeError('Start PIE near eastern Arwic first')
    origin = unreal.GameplayStatics.get_world_origin_location(world)
    candidates, sources = [], []
    for actor in unreal.GameplayStatics.get_all_actors_of_class(world, unreal.Actor):
        for component in actor.get_components_by_class(unreal.StaticMeshComponent):
            if not component.static_mesh:
                continue
            location = component.get_world_location()
            identity = next((model for model, x, y, z in PLACEMENTS
                             if abs(location.x+origin.x-x) < 3
                             and abs(location.y+origin.y-y) < 3
                             and abs(location.z+origin.z-z) < 3), None)
            if not identity:
                continue
            slots = [str(n) for n in component.get_material_slot_names()]
            if not slots or not all(s.startswith('surface_0x') for s in slots):
                continue
            lower, upper = component.get_local_bounds()
            exterior = ((identity == '01002383' and abs(upper.z-1325.7) < 1
                         and abs(lower.x+1172) < 1)
                        or (identity == '0100228B' and abs(upper.z-1240) < 1
                            and abs(lower.x+630) < 1))
            candidates.append((component, slots, exterior))
            if exterior:
                sources.append((component, identity))
    if len(sources) != 3:
        raise RuntimeError(f'Expected three surveyed exterior owners, found {len(sources)}')
    textures = {name: {'base': unreal.load_asset('/Game/Mattekar/Rendition/Holtburg/Tavern/T_'+asset+'_base')}
                for name, asset in (('floor', 'Board_floor'), ('stone', 'Plaster'))}
    textures['rock'] = {'base': unreal.load_asset('/Game/Mattekar/Rendition/Holtburg/Fixtures/Props/T_OpenWell_Stone')}
    textures['reed'] = {'base': unreal.load_asset('/Game/Mattekar/Rendition/Holtburg/Grocer/T_Thatch_base')}
    if not all(m['base'] for m in textures.values()):
        raise RuntimeError('Missing accepted shared oak/plaster/rough-stone/reed maps')
    # Reuse the accepted warm plaster, including its normal and roughness maps.
    # Timber stays in the authored framing rather than painted into the walls.
    plaster = unreal.load_asset('/Game/Mattekar/Rendition/Holtburg/Tavern/M_ExteriorPlaster')
    foundation = unreal.load_asset(TOWN+'TowerHouse/M_mortar')
    if not plaster or not foundation:
        raise RuntimeError('Missing accepted Holtburg plaster or foundation')
    finishes = {role: material(textures, directory/'finishes.hlsl', role, model_space=True)
                for role in range(9) if role not in (1, 4, 5)}
    finishes[1] = plaster
    finishes[4] = foundation
    finishes[5] = window_material(directory)
    finishes[9] = material(textures, directory/'reeds.hlsl', 9, model_space=True)
    finishes[10] = ceiling_material(directory)
    finishes[11] = plaster_material(directory)
    finishes.update(entrance_roof_materials(directory))
    finishes[14] = window_joinery_material(directory)
    finishes[15] = door_joinery_material(directory, 1)
    finishes[16] = door_joinery_material(directory, 2)
    mask_native_roof(finishes[3])
    mask_native_roof(finishes[7])
    rooms = {name: unreal.load_asset(TOWN+name) for name in set(ROOM_FINISH.values())}
    geometry_finishes = {name: unreal.load_asset(TOWN+'TowerHouse/M_'+name)
                         for name in ('oak', 'stone', 'slate', 'footing', 'mortar')}
    geometry_finishes['brick'] = finishes[8]
    geometry_finishes['reed'] = finishes[9]
    geometry_finishes['straw'] = finishes[12]
    geometry_finishes['foliage'] = finishes[13]
    if not all(rooms.values()) or not all(geometry_finishes.values()):
        raise RuntimeError('Missing accepted room or joinery materials')
    for finish in finishes.values():
        errors = unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(finish)
        if errors:
            raise RuntimeError('Arcanum shader: '+'; '.join(errors))
    meshes = {}
    for identity, parts in data['models'].items():
        meshes[identity] = []
        for finish_name in ('oak', 'stone', 'brick', 'slate', 'reed', 'footing', 'mortar', 'straw', 'foliage'):
            merged = dict(vertices=[], triangles=[], colors=[], uvs=[])
            for part in parts:
                if part['finish'] != finish_name:
                    continue
                offset = len(merged['vertices'])
                merged['triangles'].extend(i+offset for i in part['triangles'])
                for key in ('vertices', 'colors', 'uvs'):
                    merged[key].extend(part[key])
            if not merged['vertices']:
                continue
            for batch in mesh_batches(merged):
                mesh = unreal.AcHoltburgPreviewLibrary.create_grass_mesh(
                    [unreal.Vector(*v) for v in batch['vertices']], batch['triangles'],
                    [unreal.LinearColor(*v) for v in batch['colors']],
                    [unreal.Vector2D(*v) for v in batch['uvs']], geometry_finishes[finish_name], '', vertex_color_encoding=unreal.AcPreviewVertexColorEncoding.LEGACY_SRGB)
                if not mesh:
                    raise RuntimeError('Failed to build authored '+identity+' '+finish_name)
                meshes[identity].append(mesh)
    game = unreal.GameplayStatics.get_game_instance(world)
    rendition = next(r for r in unreal.ObjectIterator(unreal.MattekarRenditionSubsystem) if r.get_outer() == game)
    state = dict(originals=[], actors=[], tick=None, sources=sources, materials=finishes,
                 meshes=meshes, restore=restore, last_check=time.monotonic())
    builtins.arcanum_preview = state
    has_basement_casings = any(part['name'] == 'large_interior_basement_door_surrounds'
                              for part in data['models']['01002383'])
    has_tower_casing = any(part['name'] == 'shop_tower_passage_surround'
                          for part in data['models']['0100228B'])
    try:
        for component, slots, exterior in candidates:
            for slot, name in enumerate(slots):
                key = name[-8:]
                replacement = finishes.get(EXTERIOR_FINISH.get(key)) if exterior else rooms.get(ROOM_FINISH.get(key))
                if not exterior and key in ROOM_SURFACE_FINISH:
                    replacement = finishes[ROOM_SURFACE_FINISH[key]]
                if (has_basement_casings and not exterior and key == '08000722'
                        and basement_door_reveal(component)):
                    # The new casing owns the side and head reveals. Keeping
                    # their native plaster visible causes coplanar flicker.
                    # The tunnel's separate floor slot and collision stay live.
                    replacement = finishes[3]
                if (has_tower_casing and not exterior and key == '08000722'
                        and shop_tower_door_reveal(component)):
                    replacement = finishes[3]
                if not exterior and key == '08000723' and shop_ceiling(component):
                    replacement = finishes[10]
                if not exterior and key == '08000723' and tower_window_joinery(component):
                    replacement = finishes[14]
                if not exterior and key == '08000722':
                    door_role = large_door_joinery_role(component)
                    if door_role is not None:
                        replacement = finishes[door_role]
                if exterior and (component, '0100228B') in sources and key in ('08000722', '080008DE'):
                    replacement = finishes[11]
                if not replacement:
                    continue
                previous = component.get_material(slot)
                state['originals'].append((component, slot, previous, replacement))
                component.set_material(slot, replacement)
        for source, identity in sources:
            for mesh in meshes[identity]:
                component = unreal.AcHoltburgPreviewLibrary.create_grass_preview(world, mesh, [unreal.Transform()])
                if not component:
                    raise RuntimeError('Cannot attach Arcanum joinery')
                actor = component.get_owner()
                # The grass helper replaces actors carrying its shared preview tag.
                actor.set_editor_property('tags', [unreal.Name('ArcanumOpeningPreview')])
                state['actors'].append(actor)
                actor.set_actor_transform(source.get_world_transform(), False, False)
                actor.attach_to_actor(source.get_owner(), unreal.Name('None'), unreal.AttachmentRule.KEEP_WORLD,
                                      unreal.AttachmentRule.KEEP_WORLD, unreal.AttachmentRule.KEEP_WORLD, False)
                assert component.get_collision_enabled() == unreal.CollisionEnabled.NO_COLLISION
        stair_models = {identity for identity, parts in data['models'].items()
                        if any(part['name'] in ('large_authored_upper_stair',
                                               'shop_authored_basement_stair') for part in parts)}
        for component, identity in stair_sources(world, sources):
            if identity not in stair_models:
                continue
            for slot in range(component.get_num_materials()):
                previous = component.get_material(slot)
                state['originals'].append((component, slot, previous, finishes[3]))
                component.set_material(slot, finishes[3])
        if not all(valid(actor) for actor in state['actors']):
            raise RuntimeError('An Arcanum joinery batch was destroyed during creation')

        def tick(_):
            if time.monotonic()-state['last_check'] < .5:
                return
            state['last_check'] = time.monotonic()
            if not valid(world) or any(not valid(c) for c, _ in sources):
                restore()
                return
            row = next((r for r in rendition.get_status_snapshot().families if 'WORLD_ART' in str(r.family)), None)
            if row and 'REMASTERED' not in str(row.effective):
                restore()

        state['tick'] = unreal.register_slate_post_tick_callback(tick)
        print('ARCANUM_PREVIEW_APPLIED', len(sources), 'exteriors;', len(state['originals']),
              'surface slots;', len(state['actors']), 'joinery batches; shader maps complete')
    except Exception:
        restore()
        raise


if __name__ == '__main__':
    if len(sys.argv) != 2:
        raise RuntimeError('Expected payload-directory or restore')
    restore() if sys.argv[1] == 'restore' else preview(sys.argv[1])
