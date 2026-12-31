"""Generate Winter wood LODs from authored trees, in the editor outside PIE.

Run py <repo>/ue/Tools/build_winter_trees.py after changing tree geometry.
Pass one or more exact asset names to rebuild just those trees. Keep the
source slots and pivots so surface response and wind follow the same branches.
"""
from pathlib import Path
import sys

import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
import lod_audit_dump
import lod_budget
import seasonal_vegetation_material as seasonal

# The wetland family (M_SwampYellowLeaves, #8584). Their leaves are a material section of their own, and level zero
# carries whole fine-wood rings (art-lab wetland_wood.py), so the crown stays joined once the leaves and their
# lone petiole slivers are dropped. The forked water tree's twigs were always whole tubes.
WETLAND_TREES = (
    'temperate-swamp-yellow-tree', 'temperate-compact-yellow-wetland', 'temperate-compact-yellow-wetland-v1',
    'temperate-swamp-large-green-tree', 'temperate-swamp-large-green-tree-v1',
    'temperate-short-green-wetland', 'temperate-low-green-wetland',
    'forked-water-tree', 'forked-water-tree-v1',
    'split-fan-water-tree', 'high-fan-water-tree', 'red-bole-fork-tree')

# Minimum swap distances (cm) at High (foliage.LODDistanceScale = 1.0); lod_budget pushes any
# swap farther out when its surface move exceeds WINTER_TREE_BUDGET_PX (leaving margin under the
# 2.0 px audit bar). AcInstancedLod remaps bare trees to 0.88x at Medium and 0.82x at Low, so the
# 45 m first-swap floor and 50 m minimum gap keep High swaps near while guaranteeing Low swaps
# stay >= 36.9 m out and >= 41.0 m apart between consecutive levels (#8512).
WINTER_TREE_MIN_SWAP_CM = (4500.0, 9500.0, 15500.0, 22500.0)
WINTER_TREE_MIN_GAP_CM = 5000.0
WINTER_TREE_BUDGET_PX = 1.9
AUDIT_SAMPLES = 800


def _as_triangle_list(flat_corners):
    """Convert lod_audit_dump's flat float array (9 floats/tri) to lod_budget's nested triples."""
    return [((flat_corners[i], flat_corners[i + 1], flat_corners[i + 2]),
             (flat_corners[i + 3], flat_corners[i + 4], flat_corners[i + 5]),
             (flat_corners[i + 6], flat_corners[i + 7], flat_corners[i + 8]))
            for i in range(0, len(flat_corners), 9)]


def apply_audit_screen_sizes(bare):
    """Set per-LOD screen sizes from lod_budget.surface_move and the saved bounds radius (#8512)."""
    count = bare.get_num_lods()
    levels = [_as_triangle_list(lod_audit_dump.read_level(bare, i)[0]) for i in range(count)]
    # Measure at both lod_budget's default and tools/lod/metrics.py's AUDIT_SAMPLES so the saved
    # thresholds stay within budget under either sample count.
    moves_cm = [max(lod_budget.surface_move(fine, coarse),
                    lod_budget.surface_move(fine, coarse, samples=AUDIT_SAMPLES))
                for fine, coarse in zip(levels, levels[1:])]
    distances_cm = lod_budget.swap_distances(moves_cm, WINTER_TREE_MIN_SWAP_CM, WINTER_TREE_BUDGET_PX)
    for index in range(1, len(distances_cm)):
        distances_cm[index] = max(distances_cm[index], distances_cm[index - 1] + WINTER_TREE_MIN_GAP_CM)
    radius_cm = bare.get_bounds().sphere_radius
    sizes = lod_budget.screen_sizes(radius_cm, distances_cm)
    editor = unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
    if not editor.set_lod_screen_sizes(bare, sizes):
        raise RuntimeError('Failed to set audit LOD screen sizes on ' + bare.get_name())
    return moves_cm, [round(d / 100.0, 1) for d in distances_cm], [round(s, 4) for s in sizes]


# Swamp trees rebuilt for #9856 seat every secondary/twig root >= 14 cm inside the watertight core
# wood and assert zero floating components via exact triangle-triangle BVH overlap during export.
# The vertex-only 8 cm attachment check can false-prune limbs whose deep-seated root ring lies
# > 8 cm inside a thick bough, so keep every authored wood vertex intact (#9856).
SWAMP_BVH_SEATED_TREES = (
    'temperate-swamp-yellow-tree', 'temperate-compact-yellow-wetland', 'temperate-compact-yellow-wetland-v1',
    'temperate-swamp-large-green-tree', 'temperate-swamp-large-green-tree-v1',
    'temperate-short-green-wetland', 'temperate-low-green-wetland',
    'forked-water-tree', 'forked-water-tree-v1',
    'split-fan-water-tree', 'high-fan-water-tree', 'red-bole-fork-tree')

TALL_FORK_TREES = ('split-fan-water-tree', 'high-fan-water-tree', 'red-bole-fork-tree')
AUTHORED_WEEPING_TREES = ('temperate-forked-weeping-tree', 'temperate-forked-weeping-tree-v1')


def build(name):
    from painted_broadleaf import FORMS, verify_bark_channels
    painted = name in FORMS or name in FORMS.values()
    weeping = name in AUTHORED_WEEPING_TREES
    oak = name in ('temperate-wind-broadleaf', 'temperate-wind-broadleaf-west')
    if oak:
        family = 'TemperateBroadleaf'
    elif name in TALL_FORK_TREES:
        family = 'TallForks'
    else:
        family = 'TemperateCorner'
    source = unreal.load_asset(f'/Game/Mattekar/Rendition/WorldArt/{family}/{name}/StaticMeshes/{name}')
    if not isinstance(source, unreal.StaticMesh):
        raise RuntimeError('Missing source tree ' + name)
    # For authored chains the interim shell supplies material bindings and collision.
    # The first authored winter mesh replaces it with the complete bare geometry.
    level = 0
    if oak or painted or weeping:
        level = 2
    elif name in seasonal.UV_LEAF_BROADLEAF and name != 'temperate-forked-weeping-tree':
        level = 1
    # Authored chains retain their own taper. Swamp and water trees need
    # only slight thickening to keep the fine twigs visible at distance.
    if oak or painted or weeping:
        # Do not offset the thin two-sided twig tips away from their parent.
        radius_cm = 0.0
    elif name in SWAMP_BVH_SEATED_TREES:
        radius_cm = 0.15
    else:
        radius_cm = 2.5 if '-twin-' in name else 0.85
    # Orchard twigs are seated in the shader. Authored and BVH-seated
    # trees already preserve attachment, including across bark charts.
    seated = oak or painted or weeping or name == 'yaraq-apple-tree' or name in SWAMP_BVH_SEATED_TREES
    attachment_cm = 0.0 if seated else 8.0
    bare = unreal.AcHoltburgPreviewLibrary.build_bare_tree(
        source, level, painted or weeping or name in seasonal.UV_LEAF_BROADLEAF, name in WETLAND_TREES, radius_cm, attachment_cm)
    if not bare:
        raise RuntimeError('No wood for ' + name)
    if oak or painted or weeping:
        # Preserve the parent stems when thinning the crown from the tips in.
        from temperate_conifer_authored_lods import install
        install(bare, winter=name)
        if painted:
            owner = next((base for base in FORMS if FORMS[base] == name), name)
            verify_bark_channels(bare, owner)
    counts = [bare.get_num_triangles(i) for i in range(bare.get_num_lods())]
    if not counts or min(counts) <= 0 or max(counts) >= source.get_num_triangles(0):
        raise RuntimeError(f'Check Winter LODs for {name}: {counts}')
    moves_cm, distances_m, sizes = apply_audit_screen_sizes(bare)
    if not unreal.EditorAssetLibrary.save_loaded_asset(bare, only_if_is_dirty=False):
        raise RuntimeError('Save failed for ' + name)
    unreal.log(f'WINTER_TREE {name} {source.get_num_triangles(0)} -> {counts} '
               f'moves_cm={[round(m, 1) for m in moves_cm]} dist_m={distances_m} screens={sizes}')


def main():
    if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world() is not None:
        raise RuntimeError('Stop PIE before rebuilding trees')
    from painted_broadleaf import FORMS
    names = tuple(FORMS.values()) + seasonal.VERTEX_LEAF_BROADLEAF + seasonal.UV_LEAF_BROADLEAF + WETLAND_TREES + (
        'temperate-wind-broadleaf-west', 'temperate-forked-weeping-tree-v1')
    for name in sys.argv[1:] or names:
        if name not in names:
            raise ValueError('Unknown tree ' + name)
        build(name)


if __name__ == '__main__':
    main()
