"""Town footpath experiment (issue #1325): aperture classification, routing, sources."""
import math
import json
import struct
import tempfile
import unittest
import zlib
from pathlib import Path
from types import SimpleNamespace
from unittest.mock import patch

from tools.biome import town_instances, town_paths as t


def aperture(index, cell, width, height, sill, normal_z=0.0, stabs=()):
    return {'index': index, 'other_cell': cell, 'stabs': list(stabs), 'center': [50.0, 40.0, 66.0 + sill],
            'normal': [1.0, 0.0, normal_z], 'outward': [1.0, 0.0], 'width_m': width,
            'height_m': height, 'bottom_z_m': 66.0 + sill, 'terrain_z_m': 66.0}


BUILDING = {'ordinal': 3, 'model': '0x01000830', 'portals': [
    aperture(0, '0x0124', 1.5, 2.5, 0.0, stabs=('0x0117', '0x0124')),
    aperture(1, '0x0120', 1.1, 1.5, 1.0),
    aperture(2, '0x0100', 0.0, 0.0, 5.0, normal_z=-1.0),
    aperture(3, '0x012D', 1.76, 2.5, 3.0),
    {'index': 4, 'other_cell': '0x0130', 'stabs': []},
]}


def instance(name, kind, cell, x, y, z=66.0, link=False):
    return {'name': name, 'kind': kind, 'cell': cell, 'pos_m': [x, y, z], 'link_child': link}


class ApertureTests(unittest.TestCase):
    def test_forges_and_portals_are_destinations_and_indoor_traffic_uses_doors(self):
        rows = [instance('Cooking Forge', 'forge', 0, 20, 20),
                instance('Town Portal', 'portal', 0, 30, 30),
                instance('Hall Portal', 'portal', 0x117, 50, 40)]
        destinations, _, ignored, gaps = t.destinations_from_sources(
            [BUILDING], rows, terrain_height=lambda x, y: 6600)
        self.assertEqual([(d['kind'], d['label']) for d in destinations], [
            ('attended_door', 'building 3 door 0 (Hall Portal)'),
            ('forge', 'Cooking Forge'), ('portal', 'Town Portal')])
        self.assertEqual((ignored, gaps), ([], []))

    def test_a_porch_door_is_reached_from_the_foot_of_its_steps(self):
        porch = dict(aperture(0, '0x0124', 1.5, 2.5, 1.6), ground_access=[47.0, 35.2],
                     ground_access_outward=[0.0, -1.0])
        destinations, *_ = t.destinations_from_sources(
            [{'ordinal': 0, 'model': '0x01000D67', 'portals': [porch]}], [])
        door = destinations[0]
        self.assertAlmostEqual(door['x'], 4700.0)
        self.assertAlmostEqual(door['y'], 3520.0)
        self.assertNotIn('doorway', door)  # Up on the deck: no wear under it.
        self.assertEqual(door['outward'], [0.0, -1.0])  # Off the bottom step, the way it descends.

    def test_geometry_alone_separates_doors_windows_ceilings_and_upper_doors(self):
        kinds = [r['kind'] for r in t.classify_apertures([BUILDING])]
        self.assertEqual(kinds, ['door', 'window', 'ceiling', 'upper_door', 'missing'])
        self.assertEqual(t.building_cells([BUILDING]), {0x117: 3, 0x124: 3})

    def test_destinations_join_indoor_residents_and_flag_the_gaps(self):
        rows = [instance('Well', 'well', 0, 90.1, 157.8),
                instance('Monyra', 'npc', 0x117, 100.0, 40.0),
                instance('Orphan', 'npc', 0x180, 1.0, 1.0),
                instance('Guard', 'npc', 0, 20.0, 20.0, link=True),
                instance('Lookout', 'npc', 0, 30.0, 30.0, z=71.0),
                instance('Sign', 'sign', 0, 5.0, 5.0)]
        destinations, apertures, ignored, gaps = t.destinations_from_sources(
            [BUILDING], rows, terrain_height=lambda x, y: 6600)
        by_label = {d['label']: d for d in destinations}
        door = by_label['building 3 door 0 (Monyra)']
        self.assertEqual((door['kind'], door['weight']), ('attended_door', 2.0))
        self.assertAlmostEqual(door['x'], 5000 + t.THRESHOLD_CM)
        self.assertEqual(by_label['Well']['weight'], 2.0)
        self.assertEqual((by_label['Guard']['weight'], by_label['Guard']['source']),
                         (0.5, 'world-db spawn point'))
        self.assertNotIn('Lookout', by_label)
        self.assertEqual(ignored, [('Sign', 'sign')])
        self.assertEqual(len(apertures), 5)
        self.assertTrue(any('Orphan' in g and '0x0180' in g for g in gaps))
        self.assertTrue(any('Lookout' in g and 'off the terrain' in g for g in gaps))
        self.assertTrue(any('Guard' in g for g in gaps))


def flat_block(word=0xA9B4):
    return SimpleNamespace(word=word, heights_cm=(6600,) * 81)


def make_grid(static_nodes=(), road_columns=()):
    """A flat block: optional blocked nodes and full-coverage road columns (node x)."""
    def sample(control, word, tx, ty):
        return (1, 1, 0, 255 if tx in road_columns else 0)
    mask = 0
    for node in static_nodes:
        mask |= 1 << node
    with patch('tools.biome.production_v1._temperate_control_sample', sample), patch(
            'tools.biome.production_v1._temperate_terrain_type_coverage', return_value=0.0), patch(
            'tools.biome.production_v1._coverage_water_bank_masked', return_value=False):
        return t.Grid(flat_block(), None, mask, None)


class GridTests(unittest.TestCase):
    def test_nearby_sources_share_a_road_approach(self):
        grid = make_grid(road_columns=(100,))
        destinations = [
            {'label': 'tavern', 'kind': 'attended_door', 'x': 6075, 'y': 9075, 'weight': 2.0},
            {'label': 'cottage', 'kind': 'door', 'x': 3075, 'y': 7575, 'weight': 1.0}]
        start = grid.snap(destinations[1]['x'], destinations[1]['y'])
        distance, previous = grid.dijkstra(start)
        target = min((n for n, road in enumerate(grid.road) if road >= t.ROAD_NODE),
                     key=lambda n: distance[n])
        direct = grid.path(previous, target)
        routes, _, gaps, _ = t.build_network(grid, destinations)
        approach = next(r for r in routes if r['kind'] == 'approach' and r['from'] == 1)
        established = next(r for r in routes if r['kind'] == 'approach' and r['from'] == 0)
        self.assertNotEqual(approach['nodes'], direct)
        self.assertEqual(approach['nodes'][-1], established['nodes'][-1])
        self.assertGreater(len(set(approach['nodes']) & set(established['nodes'])), 10)
        self.assertEqual(gaps, [])

    def test_routes_prefer_visible_clearance_around_buildings_but_keep_narrow_passages(self):
        from tools.biome.town_wear_geometry import erode
        # A building between a door and its road. Centre-only routing hugs its wall,
        # where the final filter clearance would remove the resulting trail (#1779).
        building = [y * t.SIDE + x for y in range(40, 81) for x in range(60, 81)]
        grid = make_grid(static_nodes=building, road_columns=(100,))
        physical = bytearray([1]) * t.WEAR_SIDE**2
        for node in building:
            x, y = node % t.SIDE * 2, node // t.SIDE * 2
            for dy in (0, 1):
                for dx in (0, 1):
                    physical[(y + dy) * t.WEAR_SIDE + x + dx] = 0
        clearance = erode(physical)
        start, end = 60 * t.SIDE + 50, 60 * t.SIDE + 100

        def visible(node):
            x, y = node % t.SIDE * 2, node // t.SIDE * 2
            return all(clearance[(y + dy) * t.WEAR_SIDE + x + dx]
                       for dy in (0, 1) for dx in (0, 1))

        _, previous = grid.dijkstra(start)
        self.assertTrue(any(not visible(n) for n in grid.path(previous, end)))
        grid.prefer_wear_clearance(clearance)
        _, previous = grid.dijkstra(start)
        route = grid.path(previous, end)
        self.assertTrue(all(visible(n) and not grid.blocked[n] for n in route))
        # Clearance is a preference, not a new collision wall. If the only route is
        # narrow, it still reaches the road even though the wear will be clipped there.
        wall = [y * t.SIDE + 60 for y in range(t.SIDE) if y != 64]
        narrow = make_grid(static_nodes=wall, road_columns=(100,))
        narrow.prefer_wear_clearance(clearance)
        distance, previous = narrow.dijkstra(start)
        self.assertTrue(math.isfinite(distance[end]))
        self.assertIn(64 * t.SIDE + 60, narrow.path(previous, end))

    def test_floor_triangles_block_the_building_and_walls_route_through_the_gap(self):
        wall = [ty * t.SIDE + 60 for ty in range(t.SIDE) if ty != 64]
        grid = make_grid(static_nodes=wall, road_columns=(100,))
        self.assertEqual(grid.blocked[10 * t.SIDE + 60], 'static')
        start = grid.node(3000, 3000)
        distance, previous = grid.dijkstra(start)
        path = grid.path(previous, grid.node(15000, 3000))
        self.assertIn(64 * t.SIDE + 60, path)
        self.assertFalse(any(grid.blocked[n] for n in path))
        # A road-restricted search from the road column cannot leave it.
        restricted = grid.dijkstra(grid.node(15000, 3000), allowed=set(path))[0]
        self.assertTrue(math.isinf(restricted[grid.node(3000, 15000)]))
        self.assertLess(distance[grid.node(15600, 15000)], distance[grid.node(15000, 15000)]
                        + t.NODE_CM * 4)

    def test_terrain_cut_coverage_marks_uncut_ground_as_building(self):
        # Triangles cover the block except a 30 m square at its origin.
        big = [(30.0, 0.0, 192.0, 0.0, 192.0, 192.0), (30.0, 0.0, 192.0, 192.0, 30.0, 192.0),
               (0.0, 30.0, 30.0, 30.0, 30.0, 192.0), (0.0, 30.0, 30.0, 192.0, 0.0, 192.0)]
        covered = t._covered_by_triangles(big)
        self.assertEqual(covered[5 * t.SIDE + 5], 0)
        self.assertEqual(covered[64 * t.SIDE + 64], 1)
        payload = zlib.compress(struct.pack('<I6f', 6, *big[0]))
        blob = (b'ACTX' + struct.pack('<II', 5, 1) + struct.pack('<HIIQ', 0xA9B4, len(payload), 28, 30)
                + payload)
        with tempfile.TemporaryDirectory() as folder:
            path = Path(folder) / 'cut.bin'
            path.write_bytes(blob)
            self.assertEqual(t.read_terrain_cut(path, 0xA9B4), [big[0]])
            self.assertIsNone(t.read_terrain_cut(path, 0xA9B3))

    def test_isolated_pocket_destinations_are_gaps_that_link_each_other(self):
        # A closed static ring walls off two destinations from the road column; they reach no
        # road (a gap) and link to each other, never across the wall to the outside well.
        ring = [ty * t.SIDE + tx for ty in range(10, 41) for tx in range(10, 41)
                if ty in (10, 40) or tx in (10, 40)]
        grid = make_grid(static_nodes=ring, road_columns=(100,))
        destinations = [
            {'label': 'inside-a', 'kind': 'door', 'x': 3000, 'y': 3000, 'weight': 1.0},
            {'label': 'inside-b', 'kind': 'door', 'x': 4500, 'y': 4500, 'weight': 1.0},
            {'label': 'outside', 'kind': 'well', 'x': 12000, 'y': 3000, 'weight': 2.0}]
        routes, use, gaps, without = t.build_network(grid, destinations)
        self.assertEqual([(r['kind'], r['from'], r['to']) for r in routes],
                         [('approach', 2, None), ('link', 0, 1)])
        self.assertEqual(sorted(gaps), ['inside-a cannot reach any road', 'inside-b cannot reach any road'])
        self.assertEqual(without, 0)

    def test_a_hub_between_two_roads_is_approached_from_both_sides(self):
        grid = make_grid(road_columns=(30, 100))
        destinations = [
            {'label': 'plaza well', 'kind': 'well', 'x': 9675, 'y': 9075, 'weight': 2.0},
            {'label': 'roadside stone', 'kind': 'lifestone', 'x': 14175, 'y': 3075, 'weight': 2.0},
            {'label': 'plaza door', 'kind': 'door', 'x': 9675, 'y': 15075, 'weight': 1.0}]
        routes, _, gaps, _ = t.build_network(grid, destinations)

        def entries(number):
            return sorted(r['nodes'][-1] % t.SIDE for r in routes
                          if r['kind'] == 'approach' and r['from'] == number)

        self.assertEqual(entries(0), [30, 100])  # Within 1.5x on the far side: both roads.
        self.assertEqual(entries(1), [100])      # The far road is too far: one approach.
        self.assertEqual(len(entries(2)), 1)     # Only hubs get a second approach.
        self.assertEqual(gaps, [])

    def test_a_stitched_grid_places_blocks_south_row_first_and_walls_off_missing_ones(self):
        east_road = make_grid(road_columns=(5,))
        parts = [None] * 9
        parts[4] = make_grid()        # the town, in the middle
        parts[5] = east_road          # its east neighbour
        grid = t.Grid.stitch(parts)
        self.assertEqual(grid.side, 3 * t.SIDE)
        self.assertEqual(grid.road[t.SIDE * grid.side + 2 * t.SIDE + 5], 1.0)  # east block's road
        self.assertEqual(grid.blocked[0], 'unknown')                         # a missing block
        start = grid.node(1.5 * 19200, 1.5 * 19200)
        distance, _ = grid.dijkstra(start)
        # Searches stay within the window: the far edge of the east block is out of reach.
        self.assertFalse(math.isinf(distance[start + 40]))
        self.assertTrue(math.isinf(distance[start + t.STITCHED_WINDOW_NODES + 1]))

    def test_a_raised_door_is_approached_from_the_foot_of_its_steps(self):
        # Steps (a static) fill nodes x 58-62, y 50-53 in front of a door facing -y; the hall
        # stands behind it from y 54.
        steps = [y * t.SIDE + x for y in range(50, 54) for x in range(58, 63)]
        hall = [y * t.SIDE + x for y in range(54, 64) for x in range(54, 67)]
        grid = make_grid(static_nodes=steps + hall, road_columns=(100,))
        x, y = grid.center(53 * t.SIDE + 60)
        door = {'label': 'hall', 'kind': 'attended_door', 'x': x, 'y': y, 'outward': [0, -1],
                'weight': 2.0}
        routes, _, gaps, _ = t.build_network(grid, [door])
        self.assertEqual(gaps, [])
        # Straight down the steps, not the nearest node beside them.
        self.assertEqual(routes[0]['nodes'][0], 49 * t.SIDE + 60)
        self.assertEqual(grid.node(door['x'], door['y']), 49 * t.SIDE + 60)

    def test_a_roadless_town_links_its_destinations_into_one_tree(self):
        grid = make_grid()  # no road anywhere
        destinations = [
            {'label': 'well', 'kind': 'well', 'x': 9675, 'y': 9675, 'weight': 2.0},
            {'label': 'door a', 'kind': 'door', 'x': 6675, 'y': 9675, 'weight': 1.0},
            {'label': 'door b', 'kind': 'door', 'x': 12675, 'y': 9675, 'weight': 1.0},
            {'label': 'far hut', 'kind': 'door', 'x': 9675, 'y': 375, 'weight': 1.0}]
        routes, use, gaps, _ = t.build_network(grid, destinations)
        links = [(r['from'], r['to']) for r in routes if r['kind'] == 'link']
        # The well joins both doors (the cheapest links); the hut 93 m away is past PAIR_MAX_CM.
        self.assertEqual(sorted(tuple(sorted(link)) for link in links), [(0, 1), (0, 2)])
        self.assertEqual(sum('cannot reach any road' in g for g in gaps), 4)
        wear = t.wear_field(grid, use, destinations)
        between = int(9675 // t.WEAR_CM) * t.WEAR_SIDE + int(8175 // t.WEAR_CM)
        self.assertGreater(wear[between], .5)  # worn between the well and door a

    def test_no_shortcut_without_a_road_route_to_compare(self):
        # Two road columns the road network never joins: the road-only baseline is infinite,
        # which must not read as a full saving.
        grid = make_grid(road_columns=(30, 60))
        destinations = [
            {'label': 'a', 'kind': 'door', 'x': 40 * t.NODE_CM + 75, 'y': 9075, 'weight': 1.0},
            {'label': 'b', 'kind': 'door', 'x': 50 * t.NODE_CM + 75, 'y': 9075, 'weight': 1.0}]
        routes, *_ = t.build_network(grid, destinations)
        self.assertEqual([r['kind'] for r in routes], ['approach', 'approach'])

    def test_stranded_links_do_not_depend_on_which_end_reached_the_other(self):
        grid = make_grid()
        a, b = 60 * t.SIDE + 40, 60 * t.SIDE + 50
        destinations = [{'label': 'a', 'kind': 'door', 'x': 6075, 'y': 9075, 'weight': 1.0, 'node': a},
                        {'label': 'b', 'kind': 'door', 'x': 7575, 'y': 9075, 'weight': 1.0, 'node': b}]
        unreached = ([math.inf] * len(grid.road), [-1] * len(grid.road))
        # Only b's search reaches a, then only a's reaches b: one link either way.
        for stranded in ({0: unreached, 1: grid.dijkstra(b)}, {0: grid.dijkstra(a), 1: unreached}):
            routes, use = [], [0.0] * len(grid.road)
            t.link_stranded(grid, destinations, stranded, routes, use)
            self.assertEqual([(r['from'], r['to']) for r in routes], [(0, 1)])
            # The path runs from its 'from' destination to its 'to' destination.
            self.assertEqual((routes[0]['nodes'][0], routes[0]['nodes'][-1]), (a, b))

    def test_trail_wear_carries_onto_the_road_node_it_joins(self):
        grid = make_grid(road_columns=(100,))
        destinations = [{'label': 'cottage', 'kind': 'door', 'x': 9075, 'y': 9075, 'weight': 1.0}]
        routes, use, _, _ = t.build_network(grid, destinations)
        wear = t.wear_field(grid, use, destinations)
        entry = routes[0]['nodes'][-1]
        ex, ey = grid.center(entry)
        # The far half of the road node: past the reach of the last off-road node's splat.
        self.assertGreater(wear[int(ey // t.WEAR_CM) * t.WEAR_SIDE + int((ex + 40) // t.WEAR_CM)], .5)
        # Road nodes no trail joins stay clear.
        self.assertEqual(wear[10 * t.WEAR_SIDE + int(ex // t.WEAR_CM)], 0.0)

    def test_network_reaches_the_road_and_keeps_only_a_paying_shortcut(self):
        grid = make_grid(road_columns=(100,))
        destinations = [
            {'label': 'a', 'kind': 'door', 'x': 3000, 'y': 3000, 'weight': 1.0},
            {'label': 'b', 'kind': 'door', 'x': 3000, 'y': 5000, 'weight': 1.0},
            {'label': 'c', 'kind': 'well', 'x': 15600, 'y': 12000, 'weight': 2.0},
            {'label': 'off', 'kind': 'door', 'x': -50, 'y': 3000, 'weight': 1.0}]
        routes, use, gaps, by_road = t.build_network(grid, destinations)
        kinds = [(r['kind'], r['from'], r['to']) for r in routes]
        self.assertIn(('approach', 0, None), kinds)
        self.assertIn(('shortcut', 0, 1), kinds)
        self.assertNotIn(('shortcut', 0, 2), kinds)
        self.assertTrue(all(grid.road[r['nodes'][-1]] >= t.ROAD_NODE for r in routes if r['kind'] == 'approach'))
        self.assertFalse(any(grid.blocked[n] for r in routes for n in r['nodes']))
        self.assertEqual(gaps, ['off has no walkable node within %d cm' % (3 * t.NODE_CM)])
        self.assertGreater(max(use), 0)
        wear = t.wear_field(grid, use, destinations)
        self.assertGreaterEqual(wear[int(3000 // t.WEAR_CM) * t.WEAR_SIDE + int(3000 // t.WEAR_CM)], .5)
        self.assertEqual(wear[0], 0.0)
        png = t.render(grid, wear, routes, destinations)
        self.assertEqual(png[:8], b'\x89PNG\r\n\x1a\n')
        self.assertEqual(struct.unpack('>II', png[16:24]), (t.WEAR_SIDE, t.WEAR_SIDE))


class InstanceTests(unittest.TestCase):
    SQL = ("DELETE FROM `landblock_instance` WHERE `landblock` = 0xA9B4;\n"
           "INSERT INTO `landblock_instance` (`guid`) VALUES (0x7A9B4000,   412, 0xA9B40100, 84.1, "
           "131.5, 66, -0.7, 0, 0, -0.7, False, '2005-02-09 10:00:00'); /* Door */\n"
           "VALUES (0x7A9B4001, 174, 0xA9B40000, 90.1, 157.8, 66, 1, 0, 0, 0, True, 'x'); /* Well */\n")

    def test_rows_parse_with_kinds_from_class_names(self):
        rows = town_instances.parse_rows(self.SQL, {412: 'door-aluvian-house', 174: 'well'})
        self.assertEqual([(r['kind'], r['cell'], r['link_child']) for r in rows],
                         [('door', 0x100, False), ('well', 0, True)])
        self.assertEqual(rows[1]['pos_m'], [90.1, 157.8, 66.0])
        self.assertEqual(town_instances.kind_of('doorpedestal', 'Pedestal'), 'decor')
        self.assertEqual(town_instances.kind_of('aluvianpathwardenchest', 'Chest'), 'container')
        self.assertEqual(town_instances.kind_of('', 'Cow Generator'), 'generator')
        self.assertEqual(town_instances.kind_of('royalguard', 'Royal Guard'), 'npc')
        self.assertEqual(town_instances.kind_of('', 'Royal Guard'), 'unknown')
        rows = town_instances.parse_rows(self.SQL, {})
        self.assertEqual([r['kind'] for r in rows], ['unknown', 'unknown'])
        destinations, _, ignored, gaps = t.destinations_from_sources([], rows)
        self.assertEqual(destinations, [])
        self.assertEqual(ignored, [('Door', 'unknown'), ('Well', 'unknown')])
        self.assertTrue(any('Well' in g for g in gaps))

    def test_checked_in_holtburg_sources_agree_on_doors(self):
        portals = json.loads((t.DATA / 'holtburg_building_portals_v1.json').read_text('ascii'))
        instances = json.loads((t.DATA / 'holtburg_world_instances_v1.json').read_text('ascii'))
        apertures = t.classify_apertures(portals['blocks']['0xA9B4']['buildings'])
        check = t.door_crosscheck(apertures, instances['instances'])
        self.assertEqual(check['dat_doors'], 21)
        self.assertGreaterEqual(check['confirmed_by_door_object'], 15)
        self.assertLessEqual(len(check['door_objects_without_dat_door']), 2)


if __name__ == '__main__':
    unittest.main()
