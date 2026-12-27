"""How far a room cell's far level can be reduced before it stops looking like the room (#7320).

UE's reducer drops whole disconnected pieces and lets the rest drift: at 15% the Sho arcanum rooms, whose
floors are separate boards, lost up to a quarter of what a viewer inside sees, and at 50% the boards still
sank until the ground showed through them. Rays cast inside the room compare a level with LOD0; share()
returns the smallest share that is about as close to LOD0 as the authored far level it replaces."""
import math

import unreal

import section_preserving_lods

# Shares of LOD0 to try, smallest first.
SHARES = (.15, .2, .25, .35, .5, .65)
# The fewest triangles worth a reduced level. A room that saves less is a small one, whose far level shows
# from as near as 22 m, where a lost wall batten is seen.
WORTHWHILE = 2500
# The most rays, in percent, that may pass through where LOD0 stops them, stop where LOD0 lets them out (a
# doorway), stop over MOVED_CM away, or meet another finish (a batten the reducer flattened into its panel),
# and the most of the floor that may sink over SUNK_CM. The authored far level's own errors are allowed where
# they are larger.
LIMITS = dict(holes=.25, blocked=.25, moved=1., finish=3.5, sunk=4.)
MOVED_CM = 10.
SUNK_CM = 2.
# Ray origins as fractions of the bounds extent, and rays from each.
ORIGINS = ((0, 0, 0), (.5, .5, -.3), (-.5, .5, -.3), (.5, -.5, -.3), (-.5, -.5, -.3), (0, 0, .5))
RAYS = 300
# Rays straight down along each side of the floor grid.
FLOOR_RAYS = 31


def rays(bounds):
    center, extent = bounds.origin, bounds.box_extent
    result = []
    for x, y, z in ORIGINS:
        origin = unreal.Vector(center.x + x * extent.x, center.y + y * extent.y, center.z + z * extent.z)
        for index in range(RAYS):  # a Fibonacci sphere
            up = 1 - 2 * (index + .5) / RAYS
            flat, turn = math.sqrt(1 - up * up), index * math.pi * (3 - math.sqrt(5))
            result.append((origin, unreal.Vector(flat * math.cos(turn), flat * math.sin(turn), up)))
    return result


def floor_rays(bounds):
    center, extent, down = bounds.origin, bounds.box_extent, unreal.Vector(0, 0, -1)
    steps = [.95 * (2. * index / (FLOOR_RAYS - 1) - 1) for index in range(FLOOR_RAYS)]
    return [(unreal.Vector(center.x + x * extent.x, center.y + y * extent.y, center.z), down)
            for x in steps for y in steps]


def hits(asset, level, cast):
    """What each ray meets first in a level's render data: (distance, material index), or None."""
    mesh = unreal.DynamicMesh()
    _, outcome = unreal.GeometryScript_AssetUtils.copy_mesh_from_static_mesh(
        asset, mesh, unreal.GeometryScriptCopyMeshFromAssetOptions(),
        unreal.GeometryScriptMeshReadLOD(lod_type=unreal.GeometryScriptLODType.RENDER_DATA, lod_index=level))
    if outcome != unreal.GeometryScriptOutcomePins.SUCCESS:
        raise RuntimeError('Cannot read LOD%d of %s' % (level, asset.get_path_name()))
    spatial = unreal.GeometryScript_MeshSpatial
    _, tree = spatial.build_bvh_for_mesh(mesh)
    options, result = unreal.GeometryScriptSpatialQueryOptions(), []
    for origin, direction in cast:
        _, hit, _ = spatial.find_nearest_ray_intersection_with_mesh(mesh, tree, origin, direction, options)
        if hit.hit:
            material, _ = unreal.GeometryScript_Materials.get_triangle_material_id(mesh, hit.hit_triangle_id)
            result.append((hit.ray_parameter, material))
        else:
            result.append(None)
    return result


def errors(reference, level):
    """The percent of the rays LOD0 stops that a level lets through, stops elsewhere, or meets in another finish,
    and of all the rays, those only the level stops."""
    pairs = [(near, far) for near, far in zip(reference, level) if near]
    both = [(near, far) for near, far in pairs if far]
    counts = dict(holes=len(pairs) - len(both),
                  moved=sum(abs(near[0] - far[0]) > MOVED_CM for near, far in both),
                  finish=sum(near[1] != far[1] for near, far in both))
    blocked = sum(bool(far) and not near for near, far in zip(reference, level))
    return dict({name: 100. * count / max(len(pairs), 1) for name, count in counts.items()},
                blocked=100. * blocked / max(len(reference), 1))


def sunk(reference, level):
    """The percent of the floor LOD0 has that a level has over SUNK_CM lower, or not at all."""
    pairs = [(near, far) for near, far in zip(reference, level) if near]
    return 100. * sum(not far or far[0] - near[0] > SUNK_CM for near, far in pairs) / max(len(pairs), 1)


def fits(found, authored):
    return all(found[name] <= max(limit, authored[name]) for name, limit in LIMITS.items())


def share(asset, authored_file):
    """The smallest of SHARES whose reduction of LOD0 fits, or None to keep the authored far level in
    authored_file. Tries them on the asset itself: the caller builds its levels after."""
    cast, floor = rays(asset.get_bounds()), floor_rays(asset.get_bounds())
    reference, ground = hits(asset, 0, cast), hits(asset, 0, floor)

    def measure():
        return dict(errors(reference, hits(asset, 1, cast)), sunk=sunk(ground, hits(asset, 1, floor)))

    section_preserving_lods.build(asset, [(1., 1.), (1., .1)])
    editor = unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
    if editor.import_lod(asset, 1, str(authored_file)) != 1:
        raise RuntimeError('Room far level import failed: ' + str(authored_file))
    most, authored = asset.get_num_triangles(1) - WORTHWHILE, measure()
    for fraction in SHARES:
        used = section_preserving_lods.build(asset, [(1., 1.), (fraction, .1)])
        if asset.get_num_triangles(1) > most:
            return None
        if fits(measure(), authored):
            return used[1]
    return None
