"""The dungeon LOD rule's maths, surface measurement and enforcement, without an editor."""
import importlib.util
from pathlib import Path
import random
import re
import sys
from types import SimpleNamespace
import unittest
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / 'ue' / 'Tools'))
import dungeon_lod_budget as budget
import lod_budget

KITS = ROOT / 'ue/Content/Mattekar/Rendition/WorldArt/Dungeons'


def load_dungeon_lod(thresholds, keep_measure=False):
    """dungeon_lod with an editor stub that reports these thresholds."""
    editor = SimpleNamespace(get_lod_screen_sizes=lambda mesh: thresholds)
    stub = SimpleNamespace(StaticMeshEditorSubsystem=object, get_editor_subsystem=lambda kind: editor)
    with patch.dict(sys.modules, unreal=stub):
        spec = importlib.util.spec_from_file_location('tested_dungeon_lod', ROOT / 'ue/Tools/dungeon_lod.py')
        module = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(module)
    if not keep_measure:
        module.measure = lambda mesh: [0.1, 0.1, 0.1]
    return module


def mesh_at(path, radius=300.0):
    return SimpleNamespace(get_path_name=lambda: path + '.Mesh', get_name=lambda: 'Mesh', get_num_lods=lambda: 4,
                           get_bounds=lambda: SimpleNamespace(sphere_radius=radius))


class EnforcementTests(unittest.TestCase):
    DUNGEON = '/Game/Mattekar/Rendition/WorldArt/Dungeons/'
    GOOD = budget.screen_sizes(300.0, list(budget.MIN_SWAP_CM))

    def test_a_compliant_mesh_saves(self):
        load_dungeon_lod(self.GOOD).enforce(mesh_at(self.DUNGEON + 'EarthTunnel/SM_Bend'))

    def test_a_mesh_swapping_too_close_is_refused(self):
        too_close = budget.screen_sizes(300.0, [1300.0, 3500.0, 10000.0])
        with self.assertRaisesRegex(RuntimeError, 'dungeon_lod.apply'):
            load_dungeon_lod(too_close).enforce(mesh_at(self.DUNGEON + 'EarthTunnel/SM_Bend'))

    def test_a_fixture_is_held_to_its_own_floors(self):
        fixture = budget.screen_sizes(300.0, list(budget.FIXTURE_MIN_SWAP_CM))
        load_dungeon_lod(fixture).enforce(mesh_at(self.DUNGEON + 'StoneBrazier/SM_stone'))
        with self.assertRaises(RuntimeError):
            load_dungeon_lod(fixture).enforce(mesh_at(self.DUNGEON + 'EarthTunnel/SM_Bend'))

    def test_an_unregistered_kit_is_told_to_register(self):
        with self.assertRaisesRegex(RuntimeError, 'KIT_FLOORS'):
            load_dungeon_lod(self.GOOD).enforce(mesh_at(self.DUNGEON + 'NewKit/SM_Thing'))

    def test_unreadable_thresholds_do_not_pass(self):
        # The engine reports none during PIE.
        with self.assertRaisesRegex(RuntimeError, 'Stop PIE'):
            load_dungeon_lod([]).enforce(mesh_at(self.DUNGEON + 'EarthTunnel/SM_Bend'))

    def test_exempt_kits_and_other_art_are_left_alone(self):
        module = load_dungeon_lod([])
        module.enforce(mesh_at(self.DUNGEON + 'Sanctuary/SM_Wall'))
        module.enforce(mesh_at(self.DUNGEON + 'MossGarden/SM_WallMoss'))
        module.enforce(mesh_at('/Game/Mattekar/Rendition/WorldArt/Holtburg/SM_Wall'))


class KitRegistrySanityTests(unittest.TestCase):
    def test_a_kit_is_not_both_held_and_exempt(self):
        self.assertFalse(set(budget.KIT_FLOORS) & set(budget.EXEMPT_KITS))


@unittest.skipUnless(KITS.is_dir(), 'the public export has no ue/Content; the full checkout job runs this')
class KitRegistryTests(unittest.TestCase):
    def test_every_dungeon_kit_folder_is_registered(self):
        # CI has no editor and only LFS pointers, so this is the check it can make: a
        # new kit cannot arrive without choosing its floors or stating why it is exempt.
        registered = set(budget.KIT_FLOORS) | set(budget.EXEMPT_KITS)
        folders = {folder.name for folder in KITS.iterdir() if folder.is_dir() and any(folder.rglob('SM_*.uasset'))}
        self.assertTrue(folders, 'no dungeon kits found at ' + str(KITS))
        self.assertEqual(sorted(folders - registered), [],
                         'add these to KIT_FLOORS or EXEMPT_KITS in dungeon_lod_budget.py (docs/dungeon-lods.md)')

    def test_no_registered_kit_is_stale(self):
        for kit in set(budget.KIT_FLOORS) | set(budget.EXEMPT_KITS):
            self.assertTrue((KITS / kit).is_dir(), kit)


def sheet(columns, rows, height=lambda x, y: 0.0, size=1000.0):
    """A height field over a size x size square, as triangles."""
    def point(i, j):
        x, y = size * i / columns, size * j / rows
        return (x, y, height(x, y))
    triangles = []
    for i in range(columns):
        for j in range(rows):
            triangles.append((point(i, j), point(i + 1, j), point(i, j + 1)))
            triangles.append((point(i + 1, j), point(i + 1, j + 1), point(i, j + 1)))
    return triangles


class BrokenLevelTests(unittest.TestCase):
    """An import is refused when a heavy mesh's first reduced level lost its surface."""

    @staticmethod
    def measure(*levels, heavy=200):
        module = load_dungeon_lod([], keep_measure=True)
        module.read_level = lambda mesh, level: levels[level]
        mesh = SimpleNamespace(get_num_lods=lambda: len(levels), get_name=lambda: 'SM_Panel',
                               get_bounds=lambda: SimpleNamespace(sphere_radius=700.0),
                               get_path_name=lambda: EnforcementTests.DUNGEON + 'EarthTunnel/SM_Panel.SM_Panel')
        with patch.object(budget, 'HEAVY_TRIANGLES', heavy):
            return module.plan(mesh)[0]

    def test_a_reduced_panel_that_keeps_its_edges_is_measured(self):
        self.assertAlmostEqual(max(self.measure(sheet(12, 12), sheet(3, 3), sheet(1, 1))), 0.0, places=6)

    def test_a_panel_that_lost_its_edge_is_refused(self):
        # 40 cm off one side of 10 m: the p95 move alone reads 0.
        short = [tuple((.96 * x, y, z) for x, y, z in t) for t in sheet(3, 3)]
        self.assertAlmostEqual(budget.surface_move(sheet(12, 12), short), 0.0, places=6)
        with self.assertRaisesRegex(RuntimeError, 'SM_Panel LOD1 is a broken reduction'):
            self.measure(sheet(12, 12), short)

    def test_a_web_over_an_opening_is_refused(self):
        web = [((1000.0, 0.0, 0.0), (1500.0, 0.0, 0.0), (1000.0, 200.0, 0.0))]
        with self.assertRaisesRegex(RuntimeError, 'LOD1 is a broken reduction'):
            self.measure(sheet(12, 12), sheet(3, 3) + web)
        # A light mesh swaps later instead.
        self.measure(sheet(12, 12), sheet(3, 3) + web, heavy=1000)


class SurfaceMoveTests(unittest.TestCase):
    def test_identical_levels_do_not_move(self):
        surface = sheet(8, 8)
        self.assertAlmostEqual(budget.surface_move(surface, surface, samples=300), 0.0, places=6)

    def test_a_shifted_surface_moves_by_the_shift(self):
        self.assertAlmostEqual(budget.surface_move(sheet(8, 8), sheet(3, 3, lambda x, y: 4.0), samples=300), 4.0, places=3)

    def test_triangulation_alone_is_not_a_move(self):
        self.assertAlmostEqual(budget.surface_move(sheet(12, 12), sheet(1, 1), samples=300), 0.0, places=6)

    def test_lost_relief_is_measured_from_either_level(self):
        ridge = lambda x, y: 10.0 * (1 - abs(x - 500) / 500)
        move = budget.surface_move(sheet(40, 2, ridge), sheet(1, 1), samples=800)
        # Flattening a 10 cm ridge: p95 of a uniform 0..10 cm height is about 9.5 cm.
        self.assertGreater(move, 8.5)
        self.assertLess(move, 10.0)

    def test_an_empty_level_is_refused(self):
        # The mesh would vanish at that swap, which must never read as zero movement.
        for fine, coarse in (([], sheet(1, 1)), (sheet(1, 1), [])):
            with self.assertRaises(ValueError):
                budget.surface_move(fine, coarse)

    def test_nearest_surface_search_matches_testing_every_triangle(self):
        # The grid search prunes triangles that cannot be nearer; it must never prune the nearest.
        rng = random.Random(4303)
        def jitter(point, amount):
            return tuple(c + rng.uniform(-amount, amount) for c in point)
        meshes = {
            'rough sheet': [tuple(jitter(p, 15.0) for p in t) for t in sheet(9, 7)],
            'scattered shards': [tuple(jitter(centre, 60.0) for _ in range(3))
                                 for centre in (jitter((500.0, 500.0, 0.0), 500.0) for _ in range(120))],
            'with degenerate slivers': sheet(4, 4) + [((0.0, 0.0, 0.0),) * 3, ((10.0, 0.0, 5.0), (20.0, 0.0, 5.0), (30.0, 0.0, 5.0))],
        }
        for name, triangles in meshes.items():
            surface = lod_budget._Surface(triangles)
            # Points across the mesh and well outside its bounds on every side.
            points = [jitter((500.0, 500.0, 0.0), 900.0) for _ in range(300)]
            for point in points:
                brute = min(lod_budget._squared_distance_to_triangle(point, *t) for t in triangles) ** .5
                self.assertEqual(surface.distance(point), brute, f'{name} at {point}')

    def test_measurement_is_repeatable(self):
        ridge = lambda x, y: 5.0 * (1 - abs(y - 500) / 500)
        self.assertEqual(budget.surface_move(sheet(10, 10, ridge), sheet(2, 2), samples=200),
                         budget.surface_move(sheet(10, 10, ridge), sheet(2, 2), samples=200))


class SwapRuleTests(unittest.TestCase):
    def test_a_large_move_swaps_where_it_fits_the_budget(self):
        distances = budget.swap_distances([10.0, 40.0, 200.0])
        for move, distance in zip((10.0, 40.0, 200.0), distances):
            self.assertLessEqual(budget.move_px(move, distance), budget.BUDGET_PX + 1e-9)

    def test_a_small_move_still_holds_through_room_distances(self):
        self.assertEqual(budget.swap_distances([0.0, 0.0, 0.0]), list(budget.MIN_SWAP_CM))

    def test_fixture_floors_are_lower_but_the_budget_is_not(self):
        # A fixture's small move swaps sooner than architecture, but a large one still has to fit.
        self.assertEqual(budget.swap_distances([0.0, 0.0, 0.0], budget.FIXTURE_MIN_SWAP_CM),
                         list(budget.FIXTURE_MIN_SWAP_CM))
        self.assertLess(budget.FIXTURE_MIN_SWAP_CM[0], budget.MIN_SWAP_CM[0])
        for distance in budget.swap_distances([40.0], budget.FIXTURE_MIN_SWAP_CM):
            self.assertLessEqual(budget.move_px(40.0, distance), budget.BUDGET_PX + 1e-9)

    def test_swaps_always_move_outward(self):
        distances = budget.swap_distances([400.0, 1.0, 1.0])
        for near, far in zip(distances, distances[1:]):
            self.assertGreaterEqual(far, near * budget.MINIMUM_STEP)

    def test_extra_levels_keep_the_last_floor(self):
        self.assertEqual(len(budget.swap_distances([0.0] * 5)), 5)

    def test_thresholds_round_trip_to_the_distance(self):
        distances = [3000.0, 7000.0, 20000.0]
        sizes = budget.screen_sizes(331.0, distances)
        self.assertEqual(sizes[0], 1.0)
        for size, distance in zip(sizes[1:], distances):
            self.assertAlmostEqual(budget.distance_for_size(331.0, size), distance)

    def test_thresholds_only_fall_even_for_a_huge_mesh(self):
        sizes = budget.screen_sizes(4000.0, [2500.0, 6000.0, 15000.0])
        self.assertGreater(sizes[0], sizes[1])
        self.assertTrue(all(a > b for a, b in zip(sizes, sizes[1:])))

    def test_a_mesh_is_fitted_outward_only(self):
        def panel(z):
            return [((0, 0, z), (100, 0, z), (100, 100, z)), ((0, 0, z), (100, 100, z), (0, 100, z))]
        levels = [panel(0), panel(2), panel(2.1)]
        near = lod_budget.screen_sizes(200.0, [300.0, 9000.0])
        fitted = lod_budget.fitted_screen_sizes(levels, 200.0, near)
        self.assertAlmostEqual(lod_budget.distance_for_size(200.0, fitted[1]), lod_budget.distance_for_move(2), delta=1)
        self.assertAlmostEqual(fitted[2], near[2])
        # A chain already inside the budget keeps the sizes it has, to the last digit.
        self.assertEqual(lod_budget.fitted_screen_sizes(levels, 200.0, fitted), fitted)

    def test_reference_camera_matches_a_measured_engine_switch(self):
        # The earth inlet (radius 333 cm) at threshold .35 reached LOD1 at about 13 m at 16:9.
        self.assertAlmostEqual(budget.distance_for_size(333.0, .35) / 100, 13.0, delta=.1)

    def test_reference_fov_mirrors_the_camera_default(self):
        source = (ROOT / 'ue/Plugins/AcBridge/Source/AcBridge/Private/AcCameraDomain.cpp').read_text(encoding='utf-8')
        default = re.search(r'TEXT\("ac\.CameraFOV"\),\s*([0-9.]+)f', source)
        self.assertEqual(float(default.group(1)), budget.CAMERA_FOV_DEGREES)


if __name__ == '__main__':
    unittest.main()
