"""Apply and check the dungeon LOD rule (dungeon_lod_budget.py) on saved static meshes."""
from pathlib import Path
import sys

import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
import dungeon_lod_budget as budget

DUNGEONS = '/Game/Mattekar/Rendition/WorldArt/Dungeons/'


def kit_of(mesh):
    """The dungeon kit folder this mesh is in, or None outside WorldArt/Dungeons."""
    path = mesh.get_path_name()
    return path[len(DUNGEONS):].split('/')[0] if path.startswith(DUNGEONS) else None


def floors_for(mesh):
    kit = kit_of(mesh)
    if kit not in budget.KIT_FLOORS:
        raise RuntimeError('%s: dungeon kit %s is not registered. Add it to KIT_FLOORS or EXEMPT_KITS '
                           'in dungeon_lod_budget.py (docs/dungeon-lods.md)' % (mesh.get_name(), kit))
    return budget.KIT_FLOORS[kit]


def enforce(mesh):
    """The save-time gate: raise if a dungeon mesh would save outside the rule."""
    kit = kit_of(mesh)
    if kit is not None and kit not in budget.EXEMPT_KITS:
        check(mesh)


def read_level(mesh, level):
    """One rendered level as a list of triangles, each three (x, y, z) points."""
    dynamic = unreal.DynamicMesh()
    _, outcome = unreal.GeometryScript_AssetUtils.copy_mesh_from_static_mesh(
        mesh, dynamic, unreal.GeometryScriptCopyMeshFromAssetOptions(),
        unreal.GeometryScriptMeshReadLOD(lod_type=unreal.GeometryScriptLODType.RENDER_DATA, lod_index=level))
    if outcome != unreal.GeometryScriptOutcomePins.SUCCESS:
        raise RuntimeError('Cannot read LOD%d of %s' % (level, mesh.get_name()))
    queries = unreal.GeometryScript_MeshQueries
    triangles = []
    for triangle in range(queries.get_num_triangle_i_ds(dynamic)):
        valid, a, b, c = queries.get_triangle_positions(dynamic, triangle)
        if valid:
            triangles.append(tuple((p.x, p.y, p.z) for p in (a, b, c)))
    return triangles


def level_extents(mesh, level=0):
    """One level's own (min, max) corners.

    The mesh's reported bounds can span every level, and a reduced level overshoots by
    centimetres, so a fit check against the authored frame has to read LOD0 itself.
    """
    points = [point for triangle in read_level(mesh, level) for point in triangle]
    return ([min(point[axis] for point in points) for axis in range(3)],
            [max(point[axis] for point in points) for axis in range(3)])


def measure(mesh, refuse_broken=False):
    """The surface move at each of this mesh's swaps, in centimetres."""
    levels = [read_level(mesh, level) for level in range(mesh.get_num_lods())]
    distances = [budget.surface_distances(fine, coarse) for fine, coarse in zip(levels, levels[1:])]
    if refuse_broken and distances and len(levels[0]) >= budget.HEAVY_TRIANGLES:
        lost, added = budget.strayed_shares(distances[0], budget.STRAY_CM)
        if max(lost, added) > budget.MOST_STRAYED:
            raise RuntimeError('%s LOD1 is a broken reduction: it lost %.1f%% of LOD0, and %.1f%% of its own surface is '
                               'new, beyond %d cm (docs/dungeon-lods.md)'
                               % (mesh.get_name(), 100 * lost, 100 * added, budget.STRAY_CM))
    return [budget.typical_move(both_ways) for both_ways in distances]


def plan(mesh):
    """Moves, swap distances and thresholds this mesh should use. Raises on a broken reduction."""
    moves = measure(mesh, refuse_broken=True)
    distances = budget.swap_distances(moves, floors_for(mesh))
    return moves, distances, budget.screen_sizes(mesh.get_bounds().sphere_radius, distances)


def apply(mesh):
    """Set the mesh's thresholds from its own levels. The caller saves it."""
    moves, distances, sizes = plan(mesh)
    editor = unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
    # Setting thresholds does not dirty the package, and a clean asset would skip saving.
    mesh.modify()
    if not editor.set_lod_screen_sizes(mesh, sizes):
        raise RuntimeError('Cannot set LOD thresholds: ' + mesh.get_name())
    return dict(moves_cm=[round(move, 2) for move in moves],
                swaps_m=[round(distance / 100, 1) for distance in distances],
                sizes=[round(size, 4) for size in sizes])


def check(mesh):
    """Raise unless the saved thresholds meet the rule. Returns what they do."""
    floors = floors_for(mesh)
    moves = measure(mesh)
    radius = mesh.get_bounds().sphere_radius
    editor = unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
    sizes = list(editor.get_lod_screen_sizes(mesh))[1:mesh.get_num_lods()]
    # The engine reports no thresholds during PIE, which must not read as a pass.
    if len(sizes) != len(moves):
        raise RuntimeError('%s: cannot read its LOD thresholds. Stop PIE and retry.' % mesh.get_name())
    swaps = [budget.distance_for_size(radius, size) for size in sizes]
    wanted_swaps = budget.swap_distances(moves, floors)
    for level, (move, swap, wanted) in enumerate(zip(moves, swaps, wanted_swaps)):
        # A centimetre of slack: thresholds round-trip through float.
        if swap + 1 < wanted:
            raise RuntimeError('%s LOD%d swaps at %.1f m, the rule needs %.1f m (%.1f px at 4K). '
                               'Call dungeon_lod.apply(mesh) before saving (docs/dungeon-lods.md)'
                               % (mesh.get_name(), level + 1, swap / 100, wanted / 100,
                                  budget.move_px(move, swap)))
    return dict(swaps_m=[round(swap / 100, 1) for swap in swaps],
                px_at_4k=[round(budget.move_px(move, swap), 2) for move, swap in zip(moves, swaps)])


def meshes_under(root):
    registry = unreal.AssetRegistryHelpers.get_asset_registry()
    for data in registry.get_assets_by_path(root.rstrip('/'), recursive=True):
        if str(data.asset_class_path.asset_name) == 'StaticMesh':
            yield data.get_asset()


def apply_all():
    """Re-derive and save every covered mesh, after a kit is added or the budget is tuned."""
    from import_cottage_props import save
    report = {}
    for kit in budget.KIT_FLOORS:
        for mesh in meshes_under(DUNGEONS + kit + '/'):
            report[mesh.get_path_name()] = apply(mesh)
            save(mesh)
    print('DUNGEON_LODS_APPLIED', report)
    return report


def check_all():
    report = {}
    for kit in budget.KIT_FLOORS:
        for mesh in meshes_under(DUNGEONS + kit + '/'):
            report[mesh.get_path_name()] = check(mesh)
    print('DUNGEON_LODS_VERIFIED', len(report), 'meshes', report)
    return report


if __name__ == '__main__':
    check_all()
