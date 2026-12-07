"""Import and verify accepted Sanctuary pillars from public authored inputs.

Arguments: build|verify|live|classic [PortalPillars|PillarVariants].
"""
import json
from pathlib import Path
import sys
import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
from import_cragstone_structures import payload, save_mesh
from material_graph_edit import require_no_play_session
from preview_sanctuary_watchtower import batches
import collision_lod
import dungeon_lod
import dungeon_lod_budget as budget

FAMILY = 'PortalPillars'
ROOT = '/Game/Mattekar/Rendition/WorldArt/CragstoneStructures'
IDENTITIES = {'PortalPillars': {'pillar': '02000410'},
              'PillarVariants': {'short': '02000414', 'tall': '02000416'}}
FINISH = '/Game/Mattekar/Rendition/WorldArt/CragstoneStructures/Shelter/M_Moss'


def source(family=FAMILY):
    parts = payload(family)
    if set(parts) != set(IDENTITIES[family]):
        raise ValueError('Unexpected Sanctuary pillar parts: '+family)
    for name,part in parts.items():
        if part['identity'] != IDENTITIES[family][name] or part['material'] != FINISH or len(part['lods']) != 3:
            raise ValueError('Invalid pillar identity, finish or LOD count: '+name)
        counts = []
        for geometry in [part['geometry'], *part['lods']]:
            list(batches(geometry))
            if not geometry['vertices'] or len(geometry['vertices']) > 20000 or len(geometry['triangles']) > 90000:
                raise ValueError('Pillar exceeds its mesh budget: '+name)
            counts.append(len(geometry['triangles'])//3)
        if any(a <= b for a, b in zip(counts, counts[1:])):
            raise ValueError('Pillar LODs must reduce: '+name)
    return parts


def build(family=FAMILY):
    require_no_play_session('Saving Sanctuary pillars')
    parts = source(family)
    finish = unreal.load_asset(FINISH)
    if not finish or unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(finish):
        raise RuntimeError('Missing or invalid shared Sanctuary finish')
    unreal.load_module('StaticMeshEditor')
    editor = unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
    for name,part in parts.items():
        # Match the accepted preview's model-space stone texture density metadata.
        mesh = save_mesh(family, name, part, finish, 83.0)
        editor.remove_collisions(mesh)
        mesh.set_editor_property('generate_mesh_distance_field', True)
        # Standalone props use the shared 4K surface-move budget and fixture floors.
        moves = dungeon_lod.measure(mesh)
        distances = budget.swap_distances(moves, budget.FIXTURE_MIN_SWAP_CM)
        sizes = budget.screen_sizes(mesh.get_bounds().sphere_radius, distances)
        mesh.modify()
        if not editor.set_lod_screen_sizes(mesh, sizes):
            raise RuntimeError('Cannot set measured pillar LOD thresholds: '+name)
        collision_lod.apply(mesh)
        if not unreal.EditorAssetLibrary.save_loaded_asset(mesh, only_if_is_dirty=False):
            raise RuntimeError('Cannot save pillar: '+name)
    return saved(family)


def check_mesh(family, name, part):
    mesh = unreal.load_asset(f'{ROOT}/{family}/SM_{name}.SM_{name}')
    editor = unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
    expected = [len(row['triangles'])//3 for row in [part['geometry'], *part['lods']]]
    if not mesh or mesh.get_num_lods() != 4:
        raise RuntimeError('Missing portal pillar LOD chain')
    counts = [mesh.get_num_triangles(i) for i in range(4)]
    if counts != expected or any(mesh.get_num_sections(i) != 1 for i in range(4)):
        raise RuntimeError('Saved portal pillar topology changed')
    if mesh.get_material(0) != unreal.load_asset(FINISH) or mesh.get_editor_property('nanite_settings').enabled:
        raise RuntimeError('Saved portal pillar finish or render mode changed')
    if editor.get_simple_collision_count(mesh) or editor.get_convex_collision_count(mesh):
        raise RuntimeError('Portal pillar must retain native gameplay collision')
    if mesh.get_editor_property('lod_for_collision') != unreal.AcAuthoredMeshCollisionLibrary.get_wanted_collision_lod(mesh):
        raise RuntimeError('Wrong portal pillar presentation collision level')
    low, high = dungeon_lod.level_extents(mesh)
    points = part['geometry']['vertices']
    for axis in range(3):
        if abs(low[axis]-min(p[axis] for p in points)) > .05 or abs(high[axis]-max(p[axis] for p in points)) > .05:
            raise RuntimeError('Saved portal pillar bounds changed')
    moves = dungeon_lod.measure(mesh)
    sizes = list(editor.get_lod_screen_sizes(mesh))
    swaps = [budget.distance_for_size(mesh.get_bounds().sphere_radius, size) for size in sizes[1:]]
    if len(swaps) != 3 or any(a+1 < b for a,b in zip(swaps, budget.swap_distances(moves, budget.FIXTURE_MIN_SWAP_CM))):
        raise RuntimeError('Saved portal pillar LODs leave the measured budget')
    report = dict(triangles=counts, screens=sizes, swaps_m=[d/100 for d in swaps],
                  pixels_at_4k=[budget.move_px(m,d) for m,d in zip(moves,swaps)],
                  collision_lod=mesh.get_editor_property('lod_for_collision'), bounds_cm=[low,high])
    return report


def saved(family=FAMILY):
    require_no_play_session('Verifying saved Sanctuary pillars')
    report = {name:check_mesh(family,name,part) for name,part in source(family).items()}
    print('SANCTUARY_PILLARS_SAVED_PASS', family, json.dumps(report))
    return report


def live(classic=False, family=FAMILY):
    from art_preview_session import TAG, source_tag
    world = unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world()
    if not world:
        raise RuntimeError('Start fresh PIE at the portal pillars')
    seen = {identity:[] for identity in IDENTITIES[family].values()}
    tags = {source_tag(int(identity,16)):(name,identity) for name,identity in IDENTITIES[family].items()}
    for actor in unreal.GameplayStatics.get_all_actors_of_class(world, unreal.Actor):
        if TAG in {str(tag) for tag in actor.tags}:
            raise RuntimeError('Temporary art preview remains active')
        for component in actor.get_components_by_class(unreal.StaticMeshComponent):
            matches = {str(tag) for tag in component.component_tags} & tags.keys()
            if not matches:
                continue
            name,identity = tags[matches.pop()]
            mesh_path = f'{ROOT}/{family}/SM_{name}.SM_{name}'
            if not component.static_mesh or component.static_mesh.get_path_name() == mesh_path:
                raise RuntimeError('Native portal pillar source mesh was replaced')
            if component.get_collision_enabled() != unreal.CollisionEnabled.QUERY_ONLY:
                raise RuntimeError('Native portal pillar collision changed')
            pieces = [child for child in component.get_children_components(True)
                      if isinstance(child, unreal.StaticMeshComponent) and child.static_mesh
                      and child.static_mesh.get_path_name() == mesh_path and child.is_visible()]
            if classic:
                if not component.is_visible() or pieces:
                    raise RuntimeError('Classic did not restore native portal pillar')
            else:
                if component.is_visible() or len(pieces) != 1:
                    raise RuntimeError('Portal pillar did not select one saved replacement')
                if pieces[0].get_editor_property('forced_lod_model') != 0:
                    raise RuntimeError('Saved portal pillar has a forced preview level')
            seen[identity].append(component.get_path_name())
    if not all(seen.values()):
        raise RuntimeError('A native pillar identity is not resident: '+str(seen))
    print('SANCTUARY_PILLARS_LIVE_PASS', family, json.dumps(dict(classic=classic, sources=seen)))


if __name__ == '__main__':
    mode = sys.argv[1] if len(sys.argv) > 1 else 'build'
    family = sys.argv[2] if len(sys.argv) > 2 else FAMILY
    {'build': lambda: build(family), 'verify': lambda: saved(family),
     'live': lambda: live(False,family), 'classic': lambda: live(True,family)}[mode]()
