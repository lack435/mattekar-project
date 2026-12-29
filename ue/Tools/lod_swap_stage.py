"""Stage one saved mesh in the PIE world for LOD swap captures (docs/lod-audit.md "Seeing a swap").

Driven by mcp/lod_capture.py through the editor console; nothing is saved. Commands:

    py <checkout>/ue/Tools/lod_swap_stage.py stage --mesh <path> [--lod N] [--at X,Y,Z] [--ahead-m M]
                                                  [--dither asset|on|off] [--lod-scale S]
    py <checkout>/ue/Tools/lod_swap_stage.py clear
    py <checkout>/ue/Tools/lod_swap_stage.py pause on|off

stage replaces any staged copy with one instance of the mesh: --lod N draws exactly level N
(a plain instanced copy), -1 picks levels as the game does (through AcInstancedLod::NewComponent
with static mobility, so GPU-scene instancing, foliage.LODDistanceScale and static dithered LOD
match placed art). --at is absolute centimetres (the
copy's origin); without it the copy stands on the ground --ahead-m in front of the view.
--dither on/off overrides the materials' dithered LOD transition on transient instances;
asset keeps the mesh's own materials. pause on holds the play world's game time, so wind and any
other material or actor motion keeps one pose while a pair of stills is taken; rendering goes on.
Prints LOD_SWAP {json} with what the capture needs.
"""
import argparse
import json
import math
import sys

try:
    import unreal
except ImportError:  # unit tests outside the editor exercise the pure grounding helpers
    unreal = None

TAG = 'MattekarLodSwapStage'


def grounded_origin_z_offset(low_z_cm):
    """Z offset subtracted from ground when placing a staged mesh without --at.

    Models with buried geometry below Z=0 (such as trees with tapered root cones or hillside
    skirting) author their origin at grade, matching world placements. Models with no geometry
    below Z=0 keep the previous behaviour of resting their lowest point on the ground.
    """
    return 0.0 if low_z_cm < 0.0 else low_z_cm


def framed_min_z(low_z_cm, high_z_cm, grounded=True):
    """Lowest Z framed by the camera; clamp buried roots only when placed on ground."""
    return 0.0 if grounded and low_z_cm < 0.0 < high_z_cm else low_z_cm


def game_world():
    world = unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world()
    if not world:
        raise RuntimeError('start PIE first: the stage lives in the play world')
    return world


def staged(world):
    return [actor for actor in unreal.GameplayStatics.get_all_actors_with_tag(world, TAG)]


def clear(world):
    for actor in staged(world):
        actor.destroy_actor()


def origin_cm(world):
    origin = unreal.GameplayStatics.get_world_origin_location(world)
    return unreal.Vector(origin.x, origin.y, origin.z)


def ground_point(world, ahead_m):
    """The ground ahead of the current view, in world (rebased) coordinates."""
    manager = unreal.GameplayStatics.get_player_camera_manager(world, 0)
    location, rotation = manager.get_camera_location(), manager.get_camera_rotation()
    yaw = math.radians(rotation.yaw)
    target = location + unreal.Vector(math.cos(yaw), math.sin(yaw), 0.0) * (ahead_m * 100.0)
    start, end = target + unreal.Vector(0.0, 0.0, 5000.0), target - unreal.Vector(0.0, 0.0, 20000.0)
    # Terrain and placed art block the camera channel (camera collision); visibility misses terrain.
    hit = unreal.SystemLibrary.line_trace_single(
        world, start, end, unreal.TraceTypeQuery.ECC_CAMERA, True, [], unreal.DrawDebugTrace.NONE, True)
    if hit:
        return hit.to_tuple()[4], True  # FHitResult.Location
    return target, False


def dithered_override(material, enabled):
    """A transient instance of material with its dithered LOD transition forced on or off."""
    instance = unreal.new_object(unreal.MaterialInstanceConstant)  # outer: the transient package
    unreal.MaterialEditingLibrary.set_material_instance_parent(instance, material)
    overrides = instance.get_editor_property('base_property_overrides')
    overrides.set_editor_property('override_dithered_lod_transition', True)
    overrides.set_editor_property('dithered_lod_transition', enabled)
    instance.set_editor_property('base_property_overrides', overrides)
    unreal.MaterialEditingLibrary.update_material_instance(instance)
    # Finish its shaders now, so the capture never draws the default material meanwhile.
    problems = list(unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(instance))
    if problems:
        raise RuntimeError('dither override did not compile: ' + '; '.join(problems))
    return instance


def stage(world, mesh_path, lod, at, ahead_m, dither, lod_scale=1.0):
    mesh = unreal.load_asset(mesh_path)
    if not isinstance(mesh, unreal.StaticMesh):
        raise RuntimeError('not a static mesh: ' + mesh_path)
    if lod >= mesh.get_num_lods():
        raise RuntimeError('%s has %d levels, no LOD%d' % (mesh_path, mesh.get_num_lods(), lod))
    clear(world)
    origin = origin_cm(world)
    # The reported box includes any bounds extension an import added for wind sway; the
    # geometry's own box is that minus the extensions.
    box = mesh.get_bounding_box()
    low = box.min + mesh.get_editor_property('negative_bounds_extension')
    high = box.max - mesh.get_editor_property('positive_bounds_extension')
    grounded = None
    if at:
        location = unreal.Vector(*at) - origin
    else:
        ground, grounded = ground_point(world, ahead_m)
        # Keep buried roots/skirting underground at origin=grade, matching world placements.
        location = ground - unreal.Vector(0.0, 0.0, grounded_origin_z_offset(low.z))
    transform = unreal.Transform(location=location)
    copy = unreal.AcHoltburgPreviewLibrary.create_grass_preview(world, mesh, [transform], False, lod, lod < 0)
    if not copy:
        raise RuntimeError('could not create the staged copy')
    copy.get_owner().tags = [TAG]
    if lod < 0 and lod_scale != 1.0:
        # The copy already swaps where placed art does (AcInstancedLod); this multiplies that, and
        # with it foliage.LODDistanceScale, for this copy alone.
        copy.set_lod_distance_scale(copy.get_lod_distance_scale() * lod_scale)
    materials = []
    for slot in range(len(mesh.get_editor_property('static_materials'))):
        material = mesh.get_material(slot)
        if material and dither != 'asset':
            copy.set_material(slot, dithered_override(material, dither == 'on'))
        materials.append(material.get_path_name() if material else None)
    absolute = location + origin
    view_yaw = unreal.GameplayStatics.get_player_camera_manager(world, 0).get_camera_rotation().yaw
    # radius_cm is the asset's bounds, any extension included: every copy swaps by it, the
    # hierarchical one through AcInstancedLod. geometry_* frame the camera on the mesh itself.
    # The engine reports no LOD thresholds during PIE; the capture takes them from the audit.
    framed_low = unreal.Vector(low.x, low.y, framed_min_z(low.z, high.z, grounded=bool(grounded)))
    return dict(mesh=mesh.get_path_name(), lod=lod, dither=dither, grounded=grounded, lod_scale=lod_scale,
                view_yaw_deg=round(view_yaw, 1),
                at_cm=[round(value, 1) for value in absolute.to_tuple()],
                geometry_min_cm=[round(value, 1) for value in (absolute + framed_low).to_tuple()],
                geometry_max_cm=[round(value, 1) for value in (absolute + high).to_tuple()],
                radius_cm=round(mesh.get_bounds().sphere_radius, 2), lods=mesh.get_num_lods(),
                materials=materials)


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    commands = parser.add_subparsers(dest='command', required=True)
    staging = commands.add_parser('stage')
    staging.add_argument('--mesh', required=True)
    staging.add_argument('--lod', type=int, default=-1)
    staging.add_argument('--at', help='absolute cm: x,y,z')
    staging.add_argument('--ahead-m', type=float, default=12.0)
    staging.add_argument('--dither', choices=('asset', 'on', 'off'), default='asset')
    staging.add_argument('--lod-scale', type=float, default=1.0,
                         help='with --lod -1: multiplies the copy\'s LOD distance scale (and so '
                              'foliage.LODDistanceScale) for this copy alone')
    commands.add_parser('clear')
    pausing = commands.add_parser('pause')
    pausing.add_argument('state', choices=('on', 'off'))
    args = parser.parse_args(argv)
    try:
        world = game_world()
        if args.command == 'clear':
            clear(world)
            result = dict(ok=True, cleared=True)
        elif args.command == 'pause':
            unreal.GameplayStatics.set_game_paused(world, args.state == 'on')
            result = dict(ok=True, paused=unreal.GameplayStatics.is_game_paused(world))
        else:
            at = [float(value) for value in args.at.split(',')] if args.at else None
            result = dict(ok=True, **stage(world, args.mesh, args.lod, at, args.ahead_m, args.dither,
                                           args.lod_scale))
    except Exception as error:
        result = dict(ok=False, error=str(error))
    print('LOD_SWAP ' + json.dumps(result))


if __name__ == '__main__':
    main(sys.argv[1:])
