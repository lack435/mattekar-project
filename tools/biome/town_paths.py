"""Offline town footpath and ground-wear experiment for Holtburg (issue #1325).

Derives pedestrian destinations from source data alone (building door apertures from
the cell DAT via datpipe, server-spawned landmarks from the ACE world database), routes
them over a 1.5 m walkability grid that prefers existing roads and avoids building
floors, statics, water and steep ground, converts shared route use into a variable-width
wear field, and writes an overlay image plus a routing report.

Run: py -m tools.biome.town_paths [holtburg|arwic]   (outputs under ue/Saved/TownPaths/<town>)

Nothing here changes production placement, materials, collision or source road
identity; it is an investigation tool whose outputs are reviewed by eye.
"""

import heapq
import json
import math
import struct
import zlib
from pathlib import Path

from tools.biome import holtburg_common

ROOT = Path(__file__).resolve().parents[2]
DATA = Path(__file__).with_name('data')
HOLTBURG = 0xA9B4
# Town name -> (landblock word, ACBS with that block and its Moore ring, or None for the
# checked-in production source). Aperture and world-instance JSON follow the town name.
TOWNS = {'holtburg': (HOLTBURG, None),
         'arwic': (0xC6A9, DATA / 'arwic_biome_production_source_v1.acbs')}
SIDE = 128                  # one node per 150 cm ACTC texel
NODE_CM = 19200 // SIDE
WEAR_SIDE = 256             # wear raster: 75 cm texels
WEAR_CM = 19200 // WEAR_SIDE

# Aperture classification (metres, straight from building_portals.json geometry).
DOOR_MIN_HEIGHT_M = 2.0
DOOR_MIN_WIDTH_M = 1.2
DOOR_SILL_MIN_M = -0.5
DOOR_SILL_MAX_M = 2.5
DOOR_RAISED_SILL_M = 1.2
VERTICAL_MAX_NORMAL_Z = 0.5
THRESHOLD_CM = 150          # approach point outward from the aperture centre

# Walkability and routing.
ROAD_NODE = 0.5             # road coverage at or above this joins the road network
ROAD_DISCOUNT = 0.65        # step cost multiplier is 1 - ROAD_DISCOUNT * coverage
MAX_SLOPE = math.tan(math.radians(35))
SLOPE_PENALTY = 6.0
WATER_COVERAGE = 0.25
BANK_PENALTY = 1.5
CLEARANCE_PENALTY = 8.0     # prefer paths whose wear survives the physical/filter mask
PAIR_MAX_CM = 9000          # destination pairs farther apart than this travel by road only
SHORTCUT_MAX_CM = 3000      # a pair route survives only if its new off-road run is short
ROAD_TRAFFIC = 2.0          # relative weight of traffic arriving from the road network
SHORTCUT_MIN_SAVING = 0.3   # ...and beats the road-only alternative by this cost fraction
SHORTCUTS_PER_DESTINATION = 2
TRAIL_DISCOUNT = 0.45       # step cost multiplier on ground an earlier route already uses
DESTINATION_WEIGHTS = {'door': 1.0, 'attended_door': 2.0, 'well': 2.0, 'lifestone': 2.0,
                       'bindstone': 1.0, 'portal': 1.5, 'forge': 1.0, 'npc': 1.0}
# A hub is reached from all over town: it also approaches the road on its far side when that
# costs at most FAR_SIDE_MAX_COST times its nearest road, carrying FAR_SIDE_SHARE of the traffic.
HUB_KINDS = ('lifestone', 'well', 'portal', 'bindstone')
FAR_SIDE_MIN_TURN = math.radians(135)
FAR_SIDE_MAX_COST = 1.5
FAR_SIDE_SHARE = .75
# A stitched grid (a town and its neighbour blocks) searches this many nodes (120 m) either way
# of each start: a trail may leave its block, at about the cost of a one-block search.
STITCHED_WINDOW_NODES = 80
DOOR_CROSSCHECK_CM = 250    # an ACE Door object this close to a DAT door aperture confirms it
GATHERING_RADIUS_CM = {'well': 330, 'lifestone': 330, 'portal': 300, 'bindstone': 250,
                       'forge': 220, 'npc': 200}
# A raised door's trail starts at the foot of its steps: the first walkable ground straight out
# from the threshold, searched this far in this stride.
STEP_RUN_MAX_CM = 900
STEP_RUN_STRIDE_CM = 50
DOOR_APRON_CM = 200
DOORWAY_CM = 170
WEAR_MIN_RADIUS_CM = 66
WEAR_MAX_RADIUS_CM = 204


def classify_apertures(buildings):
    """Label every exported aperture from geometry alone; no DAT field names a door."""
    result = []
    for building in buildings:
        for portal in building['portals']:
            record = {'building': building['ordinal'], 'model': building['model'],
                      'index': portal['index'], 'cell': portal['other_cell']}
            if 'center' not in portal:
                record['kind'] = 'missing'
                result.append(record)
                continue
            sill = portal['bottom_z_m'] - portal['terrain_z_m']
            record.update(center_m=portal['center'], outward=portal['outward'],
                          width_m=portal['width_m'], height_m=portal['height_m'], sill_m=sill,
                          ground_access_m=portal.get('ground_access'),
                          ground_access_outward=portal.get('ground_access_outward'))
            if abs(portal['normal'][2]) >= VERTICAL_MAX_NORMAL_Z:
                kind = 'ceiling'
            elif portal['height_m'] < DOOR_MIN_HEIGHT_M or portal['width_m'] < DOOR_MIN_WIDTH_M:
                kind = 'window'
            elif DOOR_SILL_MIN_M <= sill <= DOOR_SILL_MAX_M:
                kind = 'door'
            elif sill > DOOR_SILL_MAX_M:
                kind = 'upper_door'
            else:
                kind = 'sunken'
            record['kind'] = kind
            record['raised'] = kind == 'door' and sill > DOOR_RAISED_SILL_M
            result.append(record)
    return result


def building_cells(buildings):
    """Interior cell index -> building ordinal, from the portal stab lists."""
    owners = {}
    for building in buildings:
        for portal in building['portals']:
            for cell in portal.get('stabs', ()):
                owners.setdefault(int(cell, 16), building['ordinal'])
    return owners


ELEVATED_CM = 300           # an outdoor object this far above the terrain stands on a structure


def destinations_from_sources(buildings, instances, terrain_height=None):
    """Doors from the DAT plus outdoor landmarks from the world database.

    `terrain_height(x_cm, y_cm)` lets the caller reject outdoor rows that sit on towers
    or upper floors; without it every outdoor row is taken at its ground footprint.
    """
    apertures = classify_apertures(buildings)
    owners = building_cells(buildings)
    shops = {}
    landmarks, ignored, gaps = [], [], []
    for row in instances:
        kind, cell = row['kind'], row['cell']
        if kind in ('door', 'sign', 'generator', 'container', 'decor'):
            ignored.append((row['name'], kind))
            continue
        if kind == 'unknown':
            ignored.append((row['name'], kind))
            if cell < 0x100:
                gaps.append('outdoor "%s" has no weenie class in the list; ignored, review by hand'
                            % row['name'])
            continue
        x, y = row['pos_m'][0] * 100, row['pos_m'][1] * 100
        if cell < 0x100 and terrain_height is not None and 0 <= x < 19200 and 0 <= y < 19200:
            lift = row['pos_m'][2] * 100 - terrain_height(int(x), int(y))
            if abs(lift) > ELEVATED_CM:
                gaps.append('outdoor %s "%s" is %.1f m off the terrain (tower or upper floor); '
                            'excluded' % (kind, row['name'], lift / 100))
                continue
        if cell >= 0x100:
            owner = owners.get(cell)
            if owner is None:
                gaps.append('indoor %s "%s" sits in cell 0x%04X that no building portal lists '
                            '(orphan or unlinked cell); ignored' % (kind, row['name'], cell))
            else:
                shops.setdefault(owner, []).append(row['name'])
            continue
        weight = DESTINATION_WEIGHTS[kind]
        source = 'world-db'
        if row['link_child'] and kind == 'npc':
            # A generator-linked creature stands at a fixed spawn point but may wander;
            # keep the post at half weight and say so.
            weight *= .5
            source = 'world-db spawn point'
            gaps.append('outdoor npc "%s" is generator-spawned; kept at half weight as a post that '
                        'may wander' % row['name'])
        landmarks.append({'kind': kind, 'label': row['name'], 'x': x, 'y': y,
                          'weight': weight, 'source': source})
    doors = []
    for record in apertures:
        if record['kind'] != 'door':
            continue
        cx, cy = record['center_m'][0] * 100, record['center_m'][1] * 100
        ox, oy = record['outward']
        kind = 'attended_door' if record['building'] in shops else 'door'
        label = 'building %d door %d' % (record['building'], record['index'])
        if record['building'] in shops:
            label += ' (' + ', '.join(shops[record['building']][:2]) + ')'
        door = {'kind': kind, 'label': label, 'x': cx + ox * THRESHOLD_CM,
                'y': cy + oy * THRESHOLD_CM, 'doorway': [cx, cy], 'outward': [ox, oy],
                'weight': DESTINATION_WEIGHTS[kind],
                'source': 'cell-dat aperture', 'raised': record['raised'],
                'building': record['building']}
        access = record.get('ground_access_m')
        if access is not None:
            # A raised door reached by steps (a porch deck, a stair): visitors meet the ground at
            # the foot of the steps, which datpipe found by climbing down the level faces; the
            # trail leaves straight off the bottom step, the way the steps descend. The doorway
            # itself is up on the deck, where wear could show underneath.
            door.update(x=access[0] * 100, y=access[1] * 100, source='cell-dat aperture via its steps')
            del door['doorway'], door['outward']
            down = record.get('ground_access_outward')
            if down and any(down):
                door['outward'] = list(down)
        doors.append(door)
    return doors + landmarks, apertures, ignored, gaps


def read_terrain_cut(path, word):
    """ACTX v5 clipped grass triangles for one block (landblock-local metres), or None."""
    return read_terrain_cuts(path, (word,))[word]


def read_terrain_cuts(path, words):
    """ACTX v5 clipped grass triangles for each of `words` (None for a block the file lacks),
    reading the world file once."""
    data = Path(path).read_bytes()
    if len(data) < 12:
        raise ValueError('truncated ACTX header')
    magic, version, count = struct.unpack_from('<4sII', data, 0)
    if magic != b'ACTX' or version != 5 or count > 255 * 255 or 12 + count * 18 > len(data):
        raise ValueError('unsupported ACTX input')
    wanted = set(words)
    cursor = 12 + count * 18
    previous = -1
    selected = {}
    for index in range(count):
        entry, comp, raw_len, offset = struct.unpack_from('<HIIQ', data, 12 + index * 18)
        if (entry <= previous or offset != cursor or not comp or offset + comp > len(data)
                or not 4 <= raw_len <= 64 * 1024 * 1024):
            raise ValueError('invalid ACTX directory')
        if entry in wanted:
            selected[entry] = (offset, comp, raw_len)
        cursor = offset + comp
        previous = entry
    if cursor != len(data):
        raise ValueError('ACTX trailing bytes')
    return {word: _cut_triangles(data, *selected[word]) if word in selected else None for word in wanted}


def _cut_triangles(data, offset, comp, raw_len):
    decoder = zlib.decompressobj()
    try:
        raw = decoder.decompress(data[offset:offset + comp], raw_len + 1)
    except zlib.error as error:
        raise ValueError('invalid ACTX compressed block') from error
    if len(raw) != raw_len or not decoder.eof or decoder.unused_data or decoder.unconsumed_tail:
        raise ValueError('ACTX block length or framing mismatch')
    floats = struct.unpack_from('<I', raw, 0)[0]
    if floats % 6 or 4 + floats * 4 != raw_len:
        raise ValueError('ACTX triangle layout mismatch')
    values = struct.unpack_from('<%df' % floats, raw, 4)
    if any(not math.isfinite(v) for v in values):
        raise ValueError('non-finite ACTX triangle')
    return [values[i:i + 6] for i in range(0, floats, 6)]


def _covered_by_triangles(triangles):
    """Node centres that lie on the clipped terrain; the rest is building floor."""
    covered = bytearray(SIDE * SIDE)
    scale = 100 / NODE_CM
    for x0, y0, x1, y1, x2, y2 in triangles:
        xs, ys = (x0, x1, x2), (y0, y1, y2)
        lo_x, hi_x = max(0, int(min(xs) * scale) - 1), min(SIDE - 1, int(max(xs) * scale) + 1)
        lo_y, hi_y = max(0, int(min(ys) * scale) - 1), min(SIDE - 1, int(max(ys) * scale) + 1)
        area = (x1 - x0) * (y2 - y0) - (x2 - x0) * (y1 - y0)
        if abs(area) < 1e-9:
            continue
        for ty in range(lo_y, hi_y + 1):
            py = (ty + .5) / scale
            for tx in range(lo_x, hi_x + 1):
                px = (tx + .5) / scale
                w0 = ((x1 - px) * (y2 - py) - (x2 - px) * (y1 - py)) / area
                w1 = ((x2 - px) * (y0 - py) - (x0 - px) * (y2 - py)) / area
                if w0 >= -1e-6 and w1 >= -1e-6 and w0 + w1 <= 1 + 1e-6:
                    covered[ty * SIDE + tx] = 1
    return covered


class Grid:
    """150 cm walkability grid for one landblock, in AC-local centimetres, or several stitched
    into one (`stitch`), in centimetres from the stitched grid's south-west corner."""

    def __init__(self, block, control, fine_mask, cut_triangles):
        from tools.biome import production_v1 as p
        count = SIDE * SIDE
        self.side = SIDE
        self.window = None
        self.road = [0.0] * count
        self.blocked = [None] * count
        self.cost = [1.0] * count
        self.trail = [1.0] * count
        self.height = [0] * count
        covered = _covered_by_triangles(cut_triangles) if cut_triangles is not None else None
        for ty in range(SIDE):
            for tx in range(SIDE):
                index = ty * SIDE + tx
                x, y = int((tx + .5) * NODE_CM), int((ty + .5) * NODE_CM)
                sample = p._temperate_control_sample(control, block.word, tx, ty)
                road = sample[3] / 255
                self.road[index] = road
                self.height[index] = p._position_height(block, x, y)
                gx, gy = p._terrain_gradient(block, x, y)
                slope = math.hypot(gx, gy) / 2400
                if covered is not None and not covered[index]:
                    self.blocked[index] = 'building'
                elif fine_mask & (1 << index):
                    self.blocked[index] = 'static'
                elif p._temperate_terrain_type_coverage(sample, 0x10) >= WATER_COVERAGE:
                    self.blocked[index] = 'water'
                elif slope > MAX_SLOPE:
                    self.blocked[index] = 'steep'
                cost = (1 - ROAD_DISCOUNT * road) * (1 + SLOPE_PENALTY * slope * slope)
                if p._coverage_water_bank_masked(control, block.word, tx, ty):
                    cost *= BANK_PENALTY
                self.cost[index] = cost

    @classmethod
    def stitch(cls, parts):
        """One grid from a square of per-block grids in row-major order, the south row first
        (a block's local y grows north); a missing block (None) is wholly blocked. Searches are
        windowed around their start, so a wider grid costs no more per search than its reach."""
        span = math.isqrt(len(parts))
        if span * span != len(parts) or span % 2 == 0:
            raise ValueError('a stitched grid needs an odd square of blocks')
        grid = cls.__new__(cls)
        side = SIDE * span
        count = side * side
        grid.side = side
        grid.window = STITCHED_WINDOW_NODES
        grid.road = [0.0] * count
        grid.blocked = ['unknown'] * count
        grid.cost = [1.0] * count
        grid.trail = [1.0] * count
        grid.height = [0] * count
        for position, part in enumerate(parts):
            if part is None:
                continue
            ox, oy = position % span * SIDE, position // span * SIDE
            for ty in range(SIDE):
                row, source = (oy + ty) * side + ox, ty * SIDE
                for name in ('road', 'blocked', 'cost', 'trail', 'height'):
                    getattr(grid, name)[row:row + SIDE] = getattr(part, name)[source:source + SIDE]
        return grid

    def node(self, x, y):
        return int(y // NODE_CM) * self.side + int(x // NODE_CM)

    def center(self, index):
        return (index % self.side + .5) * NODE_CM, (index // self.side + .5) * NODE_CM

    def prefer_wear_clearance(self, clearance):
        """Discourage clipped trails without making narrow walkable passages impassable."""
        wear_side = self.side * 2
        for ty in range(self.side):
            for tx in range(self.side):
                coverage = sum(clearance[(ty * 2 + dy) * wear_side + tx * 2 + dx]
                               for dy in (0, 1) for dx in (0, 1)) / 4
                self.cost[ty * self.side + tx] *= 1 + CLEARANCE_PENALTY * (1 - coverage)

    def snap(self, x, y, radius=3):
        """Nearest walkable node to a point, searching outward a few nodes."""
        extent = self.side * NODE_CM
        if not (0 <= x < extent and 0 <= y < extent):
            return None
        tx, ty = int(x // NODE_CM), int(y // NODE_CM)
        best = None
        for dy in range(-radius, radius + 1):
            for dx in range(-radius, radius + 1):
                nx, ny = tx + dx, ty + dy
                if not (0 <= nx < self.side and 0 <= ny < self.side):
                    continue
                index = ny * self.side + nx
                if self.blocked[index]:
                    continue
                cx, cy = self.center(index)
                distance = math.hypot(cx - x, cy - y)
                if best is None or distance < best[0]:
                    best = (distance, index)
        return None if best is None else best[1]

    def neighbours(self, index):
        side = self.side
        tx, ty = index % side, index // side
        for dx, dy, length in ((1, 0, 1), (-1, 0, 1), (0, 1, 1), (0, -1, 1),
                               (1, 1, math.sqrt(2)), (-1, 1, math.sqrt(2)),
                               (1, -1, math.sqrt(2)), (-1, -1, math.sqrt(2))):
            nx, ny = tx + dx, ty + dy
            if 0 <= nx < side and 0 <= ny < side:
                other = ny * side + nx
                if (not self.blocked[other] and not (dx and dy and (
                        self.blocked[ty * side + nx] or self.blocked[ny * side + tx]))):
                    yield other, length * NODE_CM

    def dijkstra(self, start, allowed=None, windowed=True):
        """Shortest cost from start to every node within the grid's search window of it (the
        whole grid with `windowed` false); `allowed` restricts the search to a node set."""
        side = self.side
        distance = [math.inf] * (side * side)
        previous = [-1] * (side * side)
        distance[start] = 0.0
        heap = [(0.0, start)]
        sx, sy, window = start % side, start // side, self.window if windowed else None
        while heap:
            total, index = heapq.heappop(heap)
            if total > distance[index]:
                continue
            for other, length in self.neighbours(index):
                if allowed is not None and other not in allowed:
                    continue
                if window is not None and (abs(other % side - sx) > window or abs(other // side - sy) > window):
                    continue
                candidate = total + length * (self.cost[index] * self.trail[index]
                                              + self.cost[other] * self.trail[other]) * .5
                if candidate < distance[other]:
                    distance[other] = candidate
                    previous[other] = index
                    heapq.heappush(heap, (candidate, other))
        return distance, previous

    @staticmethod
    def path(previous, target):
        nodes = []
        while target != -1:
            nodes.append(target)
            target = previous[target]
        nodes.reverse()
        return nodes


def door_foot(grid, destination):
    """A door's first walkable node straight out from its threshold, or None. A raised door's
    steps are a static the grid cannot walk, and the nearest walkable node is often beside them,
    so the trail would arrive from the side; walking outward finds the foot of the steps. The
    destination moves there, so its apron wears the ground people actually stand on."""
    outward = destination.get('outward')
    if outward is None:
        return None
    for step in range(0, STEP_RUN_MAX_CM + 1, STEP_RUN_STRIDE_CM):
        x = destination['x'] + outward[0] * step
        y = destination['y'] + outward[1] * step
        node = grid.snap(x, y, radius=0)
        if node is not None:
            destination['x'], destination['y'] = x, y
            return node
    return None


def far_side_entry(grid, destination, distance, road_nodes, nearest):
    """For a hub, the cheapest road node on the far side from its nearest one, when that side is
    not much farther: a lifestone or well in the middle of a plaza is reached from both sides,
    while one beside a single road keeps its one approach. None otherwise."""
    if destination['kind'] not in HUB_KINDS:
        return None
    x, y = destination['x'], destination['y']

    def bearing(node):
        cx, cy = grid.center(node)
        return math.atan2(cy - y, cx - x)

    near = bearing(nearest)
    limit = distance[nearest] * FAR_SIDE_MAX_COST
    best = None
    for node in road_nodes:
        cost = distance[node]
        if cost > limit or (best is not None and cost >= distance[best]):
            continue
        turn = abs((bearing(node) - near + math.pi) % (2 * math.pi) - math.pi)
        if turn >= FAR_SIDE_MIN_TURN:
            best = node
    return best


def build_network(grid, destinations):
    """Approach each destination to the road network, then keep short useful shortcuts."""
    road_nodes = [i for i in range(len(grid.road)) if grid.road[i] >= ROAD_NODE and not grid.blocked[i]]
    use = [0.0] * len(grid.road)
    routes, gaps = [], []
    searches = {}
    stranded = {}
    approach_nodes = set()
    # Let later approaches join established trails so nearby sources share worn ground.
    order = sorted(range(len(destinations)), key=lambda i: (-destinations[i]['weight'], i))
    for number in order:
        destination = destinations[number]
        start = door_foot(grid, destination)
        if start is None:
            start = grid.snap(destination['x'], destination['y'])
        destination['node'] = start
        if start is None:
            gaps.append('%s has no walkable node within %d cm' % (destination['label'], 3 * NODE_CM))
            continue
        distance, previous = grid.dijkstra(start)
        target = min(road_nodes, key=lambda i: distance[i], default=None)
        if target is None or math.isinf(distance[target]):
            # No road in reach: no approach and no shortcut; it links to its neighbours below.
            gaps.append('%s cannot reach any road' % destination['label'])
            stranded[number] = (distance, previous)
            continue
        searches[number] = (distance, previous)
        nodes = grid.path(previous, target)
        destination['entry'] = target
        destination['approach_cost'] = distance[target]
        weight = destination['weight'] * ROAD_TRAFFIC
        approaches = [(nodes, weight)]
        far = far_side_entry(grid, destination, distance, road_nodes, target)
        if far is not None:
            approaches.append((grid.path(previous, far), weight * FAR_SIDE_SHARE))
        for nodes, weight in approaches:
            approach_nodes.update(nodes)
            routes.append({'kind': 'approach', 'from': number, 'to': None, 'weight': weight, 'nodes': nodes})
            for node in nodes:
                use[node] += weight
                grid.trail[node] = TRAIL_DISCOUNT
    # Pair routes see every trail; recompute the searches so they follow shared ground.
    for number in searches:
        searches[number] = grid.dijkstra(destinations[number]['node'])
    road_set = set(road_nodes)
    road_only = {}
    candidates = []
    pairs = 0
    for a in sorted(searches):
        for b in sorted(searches):
            if b <= a:
                continue
            da, db = destinations[a], destinations[b]
            if math.hypot(da['x'] - db['x'], da['y'] - db['y']) > PAIR_MAX_CM:
                continue
            distance, previous = searches[a]
            if math.isinf(distance[db['node']]):
                gaps.append('%s and %s are disconnected' % (da['label'], db['label']))
                continue
            pairs += 1
            nodes = grid.path(previous, db['node'])
            fresh = sum(1 for n in nodes if n not in road_set and n not in approach_nodes)
            if fresh * NODE_CM > SHORTCUT_MAX_CM:
                continue
            # Road-only alternative: approach a, travel the road network, approach b.
            entry_a, entry_b = da['entry'], db['entry']
            if entry_a not in road_only:
                # The road network is narrow, so the whole-grid search costs little; a windowed one
                # could miss a finite road route and make any shortcut look like a full saving.
                road_only[entry_a] = grid.dijkstra(entry_a, allowed=road_set, windowed=False)[0]
            via_road = da['approach_cost'] + road_only[entry_a][entry_b] + db['approach_cost']
            if math.isinf(via_road):
                continue  # No road baseline to compare: not a shortcut.
            saving = 1 - distance[db['node']] / via_road if via_road > 0 else 0
            if saving >= SHORTCUT_MIN_SAVING:
                candidates.append((saving, a, b, nodes))
    kept = {}
    for saving, a, b, nodes in sorted(candidates, key=lambda c: -c[0]):
        if kept.get(a, 0) >= SHORTCUTS_PER_DESTINATION or kept.get(b, 0) >= SHORTCUTS_PER_DESTINATION:
            continue
        kept[a] = kept.get(a, 0) + 1
        kept[b] = kept.get(b, 0) + 1
        weight = destinations[a]['weight'] * destinations[b]['weight'] * .5
        routes.append({'kind': 'shortcut', 'from': a, 'to': b, 'weight': weight, 'nodes': nodes,
                       'saving': round(saving, 2)})
        for node in nodes:
            use[node] += weight
    link_stranded(grid, destinations, stranded, routes, use)
    # Every connected nearby pair without a retained shortcut travels by road.
    return routes, use, gaps, pairs - sum(kept.values()) // 2


def link_stranded(grid, destinations, stranded, routes, use):
    """Destinations no road reaches (a roadless town, a walled yard) join each other by the
    cheapest links that connect them (a minimum spanning forest over pairs within PAIR_MAX_CM),
    so a town without roads still wears paths between its doors, well and lifestone."""
    numbers = sorted(stranded)
    links = []
    for position, a in enumerate(numbers):
        for b in numbers[position + 1:]:
            da, db = destinations[a], destinations[b]
            if math.hypot(da['x'] - db['x'], da['y'] - db['y']) > PAIR_MAX_CM:
                continue
            # Each search is windowed around its own start, so check both ends and keep the
            # cheaper finite route; the link does not depend on which end is numbered first.
            forward = stranded[a][0][db['node']]
            backward = stranded[b][0][da['node']]
            if not (math.isinf(forward) and math.isinf(backward)):
                links.append((min(forward, backward), a, b, forward <= backward))
    parent = {number: number for number in numbers}

    def root(number):
        while parent[number] != number:
            parent[number] = parent[parent[number]]
            number = parent[number]
        return number

    for _cost, a, b, from_a in sorted(links):
        if root(a) == root(b):
            continue
        parent[root(a)] = root(b)
        # Always a -> b, matching the route's from/to, whichever end's search found it.
        nodes = (grid.path(stranded[a][1], destinations[b]['node']) if from_a
                 else grid.path(stranded[b][1], destinations[a]['node'])[::-1])
        weight = (destinations[a]['weight'] + destinations[b]['weight']) * .5 * ROAD_TRAFFIC
        routes.append({'kind': 'link', 'from': a, 'to': b, 'weight': weight, 'nodes': nodes})
        for node in nodes:
            use[node] += weight


def wear_field(grid, use, destinations):
    """Off-road use -> 0..1 wear on a 75 cm raster (two texels per grid node, the grid's own
    extent) with irregular, noise-broken edges. The edge noise follows each texel's position in
    its own landblock (a stitched grid's blocks start at multiples of 19200 cm), so every town
    that paints a block agrees on its noise and a block routed alone looks as it always did."""
    wear_side = grid.side * 2
    wear = [0.0] * (wear_side * wear_side)
    peak = max((use[i] for i in range(len(use)) if grid.road[i] < ROAD_NODE), default=1.0)

    def splat(x, y, radius, strength=1.0):
        lo_x, hi_x = max(0, int((x - radius) // WEAR_CM)), min(wear_side - 1, int((x + radius) // WEAR_CM))
        lo_y, hi_y = max(0, int((y - radius) // WEAR_CM)), min(wear_side - 1, int((y + radius) // WEAR_CM))
        for py in range(lo_y, hi_y + 1):
            for px in range(lo_x, hi_x + 1):
                cx, cy = (px + .5) * WEAR_CM, (py + .5) * WEAR_CM
                edge = (holtburg_common.noise(cx % 19200 / 67, cy % 19200 / 67) - .5) * .35
                value = 1 - holtburg_common.smooth(.55, 1.05, math.hypot(cx - x, cy - y) / radius + edge)
                index = py * wear_side + px
                wear[index] = max(wear[index], value * strength)

    def joins_trail(index):
        """A road node a trail steps onto: it carries the trail over the road's shoulder (the
        final admission keeps the wear off the road body)."""
        return any(use[other] > 0 and grid.road[other] < ROAD_NODE for other, _ in grid.neighbours(index))

    for index in range(len(use)):
        if use[index] <= 0 or grid.blocked[index]:
            continue
        if grid.road[index] >= ROAD_NODE and not joins_trail(index):
            continue
        share = min(1.0, math.log1p(use[index]) / math.log1p(peak))
        x, y = grid.center(index)
        splat(x, y, WEAR_MIN_RADIUS_CM + (WEAR_MAX_RADIUS_CM - WEAR_MIN_RADIUS_CM) * share,
              .55 + .45 * share)
    for destination in destinations:
        if destination.get('node') is None:
            continue
        if destination['kind'] in ('door', 'attended_door'):
            splat(destination['x'], destination['y'], DOOR_APRON_CM, .9)
            if 'doorway' in destination:
                # The threshold itself is the most trodden ground: wear it right up to the door.
                splat(*destination['doorway'], DOORWAY_CM, 1.0)
        else:
            splat(destination['x'], destination['y'], GATHERING_RADIUS_CM[destination['kind']], 1.0)
    return wear


def door_crosscheck(apertures, instances):
    """DAT door apertures against the emulator's outdoor Door objects, both ways."""
    doors = [(r['center_m'][0] * 100, r['center_m'][1] * 100, r) for r in apertures if r['kind'] == 'door']
    objects = [(row['pos_m'][0] * 100, row['pos_m'][1] * 100, row) for row in instances
               if row['kind'] == 'door' and row['cell'] < 0x100]
    confirmed = [r for x, y, r in doors if any(math.hypot(x - ox, y - oy) <= DOOR_CROSSCHECK_CM
                                                for ox, oy, _ in objects)]
    open_doorways = ['building %d door %d' % (r['building'], r['index']) for x, y, r in doors
                     if r not in confirmed]
    unmatched = ['Door at (%.1f, %.1f, %.1f)' % tuple(row['pos_m']) for ox, oy, row in objects
                 if not any(math.hypot(x - ox, y - oy) <= DOOR_CROSSCHECK_CM for x, y, _ in doors)]
    return {'dat_doors': len(doors), 'confirmed_by_door_object': len(confirmed),
            'open_doorways_without_object': open_doorways,
            'door_objects_without_dat_door': unmatched}


def _png(width, height, rgb):
    def chunk(kind, payload):
        return struct.pack('>I', len(payload)) + kind + payload + struct.pack(
            '>I', zlib.crc32(kind + payload) & 0xffffffff)
    rows = b''.join(b'\x00' + bytes(rgb[y * width * 3:(y + 1) * width * 3]) for y in range(height))
    return (b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>IIBBBBB', width, height, 8, 2, 0, 0, 0))
            + chunk(b'IDAT', zlib.compress(rows, 9)) + chunk(b'IEND', b''))


def render(grid, wear, routes, destinations):
    """North-up overlay: ground classes, wear, routes, destinations and destinations."""
    size = grid.side * 2
    pixels = bytearray(size * size * 3)

    def put(px, py, color):
        if 0 <= px < size and 0 <= py < size:
            offset = ((size - 1 - py) * size + px) * 3
            pixels[offset:offset + 3] = bytes(color)

    def mix(a, b, t):
        return tuple(int(a[i] + (b[i] - a[i]) * t) for i in range(3))

    for py in range(size):
        for px in range(size):
            node = (py * WEAR_CM // NODE_CM) * grid.side + (px * WEAR_CM // NODE_CM)
            blocked = grid.blocked[node]
            color = {'building': (38, 38, 42), 'static': (92, 92, 96), 'water': (58, 92, 160),
                     'steep': (128, 108, 84)}.get(blocked)
            if color is None:
                color = mix((92, 132, 66), (176, 166, 146), grid.road[node])
                color = mix(color, (118, 84, 52), wear[py * size + px])
            put(px, py, color)
    for route in routes:
        color = (244, 150, 40) if route['kind'] == 'approach' else (236, 222, 70)
        for node in route['nodes']:
            x, y = grid.center(node)
            put(int(x // WEAR_CM), int(y // WEAR_CM), color)
    for destination in destinations:
        color = (255, 255, 255) if destination['kind'] in ('door', 'attended_door') else (230, 70, 210)
        px, py = int(destination['x'] // WEAR_CM), int(destination['y'] // WEAR_CM)
        for dx in (-1, 0, 1):
            for dy in (-1, 0, 1):
                put(px + dx, py + dy, color)
    return _png(size, size, pixels)


def load_inputs(town, root=ROOT):
    from tools.biome import production_v1 as p
    word, source_path = TOWNS[town]
    content = root / 'ue/Content/AcAssets'
    portals = json.loads((DATA / (town + '_building_portals_v1.json')).read_text(encoding='ascii'))
    instances = json.loads((DATA / (town + '_world_instances_v1.json')).read_text(encoding='ascii'))
    if source_path is None:
        source = p.read_source(content / 'biome_production_source_v1.acbs')
    else:
        # A regional datpipe export for one town: same extractor, any stream identity.
        source = p.read_source(source_path, expected_stream=None, required_centers=(word,))
    control = p.read_terrain_control(content / 'terrain_control.bin')
    scenery = p.read_scenery_footprints(content / 'biome_scenery_footprints_v1.acbf',
                                        required_targets=(word,))
    if word in scenery.failed_words:
        raise SystemExit('town paths: footprint target 0x%04X failed closed' % word)
    cut = read_terrain_cut(content / 'landblock_terrain_cut.bin', word)
    return (portals['blocks']['0x%04X' % word]['buildings'], instances['instances'],
            source.blocks[word], control, scenery.fine_masks[128][word], cut)


def run(town='holtburg', root=ROOT, output=None):
    buildings, instances, block, control, fine_mask, cut = load_inputs(town, root)
    word = block.word
    output = output or root / 'ue/Saved/TownPaths' / town
    from tools.biome import production_v1 as p
    destinations, apertures, ignored, gaps = destinations_from_sources(
        buildings, instances, lambda x, y: p._position_height(block, x, y))
    grid = Grid(block, control, fine_mask, cut)
    from tools.biome.town_wear_geometry import admission_masks
    clearance, _ = admission_masks(block, control, fine_mask, cut, [0] * 64,
                                   road_threshold_q8=128)
    grid.prefer_wear_clearance(clearance)
    if cut is None:
        gaps.append('no terrain cut for 0x%04X: building floors are unknown to the grid' % word)
    routes, use, route_gaps, pairs_by_road = build_network(grid, destinations)
    wear = wear_field(grid, use, destinations)
    off_road = [i for i in range(SIDE * SIDE) if not grid.blocked[i] and grid.road[i] < ROAD_NODE]
    # Worn ground is counted on the same footing as the walkable off-road area it is
    # compared with: a splat that spills onto a road or a blocked node does not count.
    worn = sum(1 for i in range(WEAR_SIDE * WEAR_SIDE) if wear[i] >= .5
               and not grid.blocked[grid.node((i % WEAR_SIDE + .5) * WEAR_CM, (i // WEAR_SIDE + .5) * WEAR_CM)]
               and grid.road[grid.node((i % WEAR_SIDE + .5) * WEAR_CM, (i // WEAR_SIDE + .5) * WEAR_CM)] < ROAD_NODE)
    kinds = {}
    for record in apertures:
        kinds[record['kind']] = kinds.get(record['kind'], 0) + 1
    report = {
        'town': town,
        'word': '0x%04X' % word,
        'apertures': kinds,
        'raised_sill_doors': [d['label'] for d in destinations if d.get('raised')],
        'destinations': {k: sum(1 for d in destinations if d['kind'] == k)
                         for k in sorted({d['kind'] for d in destinations})},
        'routes': {'approach': sum(1 for r in routes if r['kind'] == 'approach'),
                   'shortcut': sum(1 for r in routes if r['kind'] == 'shortcut'),
                   'nearby_pairs_without_shortcut': pairs_by_road},
        'blocked_nodes': {k: grid.blocked.count(k) for k in ('building', 'static', 'water', 'steep')},
        'off_road_walkable_m2': round(len(off_road) * NODE_CM * NODE_CM / 1e4),
        'worn_ground_m2': round(worn * WEAR_CM * WEAR_CM / 1e4),
        'door_crosscheck': door_crosscheck(apertures, instances),
        'destination_labels': [d['label'] for d in destinations],
        'ignored_instances': sorted({'%s (%s)' % pair for pair in ignored}),
        'gaps': gaps + route_gaps,
    }
    output.mkdir(parents=True, exist_ok=True)
    from tools.biome import production_v1 as p
    network = {'schema': 'mattekar.town-paths.v1', 'word': report['word'],
               'units': 'AC landblock-local centimetres; z is source terrain height',
               'destinations': [dict(d, z=p._position_height(block, int(d['x']), int(d['y'])))
                                for d in destinations if d.get('node') is not None],
               'routes': [{'kind': r['kind'], 'weight': r['weight'], 'from': r['from'], 'to': r['to'],
                           'points': [[*grid.center(n), grid.height[n], int(grid.road[n] >= ROAD_NODE)]
                                      for n in r['nodes']]}
                          for r in routes]}
    from ue.Tools.manifest_io import write_json_atomic
    write_json_atomic(output / 'network.json', network, indent=1)
    write_json_atomic(output / 'report.json', report, indent=1)
    (output / 'wear.png').write_bytes(render(grid, wear, routes, destinations))
    print(json.dumps(report, indent=1))
    return report


if __name__ == '__main__':
    import sys
    run(sys.argv[1] if len(sys.argv) > 1 else 'holtburg')
