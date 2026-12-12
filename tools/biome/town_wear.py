"""World town wear generation (ADR 0030 section 15, issue #2620); routing lives in town_paths.

Every town is a landblock holding a destination of the world town index that keeps town care
(compact_coverage_v1.care_destinations): its doors (from the building apertures datpipe exports
for exactly those landblocks) and its destinations are routed to the roads and to each other,
and the shared use becomes a wear raster. The result ships as the Base `BiomeTownWear` tier.

    py -m tools.biome.town_wear scope --out ue/Saved/TownWear/town_words.txt
    datpipe --dat dat export-building-portals --words ue/Saved/TownWear/town_words.txt \\
        --out ue/Saved/TownWear
    py -m tools.biome.town_wear tier ue/Content/Mattekar/Rendition/BiomeTownWear
    py -m tools.biome.town_wear preview 0xA9B4    (network.json and wear.png for one town)

tools/setup_and_refresh.py runs the three steps.
"""

from __future__ import annotations

import argparse
import concurrent.futures
import hashlib
import json
import os
from pathlib import Path
import struct
import sys
import time
import uuid

ROOT = Path(__file__).resolve().parents[2]
if str(ROOT) not in sys.path:
    sys.path.insert(0, str(ROOT))

from tools.biome import compact_coverage_v1 as compact
from tools.biome import production_v1 as production
from tools.biome import town_index_v1 as town_index
from tools.biome import town_paths as paths
from tools.biome import town_wear_v2 as codec
from tools.biome.scenery_footprints_v1 import parse as parse_footprints
from tools.biome.town_wear_geometry import admission_masks
try:
    from tools.manifest_io import write_json_atomic  # Player bundle copy of the shared writer.
except ModuleNotFoundError as error:
    if error.name != 'tools.manifest_io':
        raise
    from ue.Tools.manifest_io import write_json_atomic

CONTENT = 'ue/Content/AcAssets/'
SAVED = 'ue/Saved/TownWear/'
# Wear stays off road coverage at or above 0.8, where the paving stones stand dense
# (AcRoadPavingPlacement places them from 0.1, thinning toward the edge): below it the trail
# reaches under the stones' ragged edge instead of stopping at a green shoulder.
ROAD_THRESHOLD_Q8 = 204
# A town is routed with this ring of neighbour blocks, so a trail can leave its landblock (a back
# door whose ground continues into the next block); the wear it leaves there is merged into
# that block, a non-town block joining the artifact for it.
RING = 1
# 4: every town of the world town index, exclusions classified from the world source, and a
# block absent from ACTX is full terrain (#2620).
# 5: wear reaches a static's footprint and a building's floor instead of eroding 1.5 m short of
# them, so a trail meets its door and a gateway between two posts carries it (Shoushi); hubs also
# approach their far-side road; door-less buildings lost their disc (ACBF v6).
# 6: a town reaching no road through its own block is routed with its neighbour ring and its
# wear merges into them; destinations no road reaches link to each other; no block-edge gutter.
RECIPE_REVISION = 6
# 3: ACBW v2, a world Base tier; payloads stay town_wear_v2.deflate streams (#1693).
PRODUCER_REVISION = 3
WORLD_PATHS = {
    'source': 'ue/Saved/BiomeCoverageSource/biome_production_source_v1.acbs',
    'apertures': SAVED + 'building_portals.json',
    'index': 'tools/biome/data/town_index_v1.json',
    'footprints': CONTENT + 'biome_scenery_footprints_v1.acbf',
    'cut': CONTENT + 'landblock_terrain_cut.bin',
    'control': CONTENT + 'terrain_control.bin',
    'water': CONTENT + 'payload/environment/water/water_masks.acwm',
}
WORDS_PATH = SAVED + 'town_words.txt'
REPORT_PATH = SAVED + 'report.json'
REFINABLE = ((1 << int(production.contracts.MaskClass.ROAD)) | (1 << int(production.contracts.MaskClass.STATIC))
             | (1 << int(production.contracts.MaskClass.SEMANTIC)))


def file_hash(path):
    with Path(path).open('rb') as stream:
        return hashlib.file_digest(stream, 'sha256').digest()


def town_words(source, index):
    """The landblocks that hold a destination keeping town care, ascending."""
    buildings = production._global_mask_cells(source, 'building_mask', 0)
    cells = compact.care_destinations(source, index, buildings)
    cell = production.GRID_SIDE
    return tuple(sorted({((x // cell) << 8) | (y // cell) for x, y in cells}))


def instance_rows(rows):
    """Index destinations in the row shape town_paths.destinations_from_sources reads."""
    return [{'kind': row.kind, 'name': row.name, 'cell': row.cell, 'link_child': row.link_child,
             'pos_m': [row.x_cm / 100, row.y_cm / 100, row.z_cm / 100]} for row in rows]


def coarse_cells(source, water_cells, water_words, shoreline, word):
    """The 64 coarse exclusion masks of one block, y-major, as ACBX would store them, or None
    where the exclusion evidence is incomplete. Wear obeys only the masks it cannot refine
    (water and bank), so the refinable classes are left out here."""
    block = source.blocks[word]
    cells, incomplete = production.classify_block(block, {}, water_cells, set(), set(), set(), shoreline)
    if incomplete or production.exclusion_dependencies_incomplete(source, word, water_words):
        return None
    return tuple(cell.exclusion_bits & ~REFINABLE for cell in cells)


def neighbourhood(word):
    """The (dx, dy) offsets and words of a town's RING of neighbour blocks, the world edge left out."""
    x, y = word >> 8, word & 255
    return {(dx, dy): ((x + dx) << 8) | (y + dy)
            for dy in range(-RING, RING + 1) for dx in range(-RING, RING + 1)
            if (dx or dy) and 0 <= x + dx <= 0xFE and 0 <= y + dy <= 0xFE}


def _routing_part(block, control, fine_mask, cut, coarse, road_threshold_q8):
    """One block's routing grid, its wear clearance applied, and its final wear admission."""
    grid = paths.Grid(block, control, fine_mask, cut)
    clearance, admitted = admission_masks(block, control, fine_mask, cut, coarse,
                                          road_threshold_q8=road_threshold_q8)
    grid.prefer_wear_clearance(clearance)
    return grid, admitted


def _block_has_road(control, word):
    """Whether the block holds any road node (ACTC road coverage at or above paths.ROAD_NODE)."""
    return any(production._temperate_control_sample(control, word, tx, ty)[3] >= paths.ROAD_NODE * 255
               for ty in range(0, paths.SIDE, 2) for tx in range(0, paths.SIDE, 2))


def _needs_ring(grid, destinations, control, neighbours):
    """Route with the ring only where it can help: a destination whose walkable pocket in its own
    block reaches no road but touches the block edge, beside a neighbour that has a road. Every
    other town is routed alone, as cheaply as before."""
    if not neighbours or not any(_block_has_road(control, entry[0].word) for entry in neighbours.values()):
        return False
    side = grid.side
    pocket = [-1] * len(grid.road)
    pockets = []
    for destination in destinations:
        start = paths.door_foot(grid, dict(destination))
        if start is None:
            start = grid.snap(destination['x'], destination['y'])
        if start is None:
            continue
        if pocket[start] < 0:
            road = edge = False
            pocket[start] = len(pockets)
            stack = [start]
            while stack:
                node = stack.pop()
                road = road or grid.road[node] >= paths.ROAD_NODE
                tx, ty = node % side, node // side
                edge = edge or tx in (0, side - 1) or ty in (0, side - 1)
                for other, _length in grid.neighbours(node):
                    if pocket[other] < 0:
                        pocket[other] = len(pockets)
                        stack.append(other)
            pockets.append((road, edge))
        road, edge = pockets[pocket[start]]
        if not road and edge:
            return True
    return False


def _shift(destination, offset):
    destination['x'] += offset
    destination['y'] += offset
    if 'doorway' in destination:
        destination['doorway'] = [destination['doorway'][0] + offset, destination['doorway'][1] + offset]


def produce_block(buildings, instances, block, control, fine_mask, cut, coarse, *,
                  road_threshold_q8=ROAD_THRESHOLD_Q8, footprint_failed=False, neighbours=None):
    """Known missing evidence is a failed zero block, never permissive admission.

    Returns the town block, its report, a preview (grid, routes, destinations, network, raw
    wear) and its spill: the quantized, admitted wear its trails leave in neighbour blocks.
    With `neighbours` ({(dx, dy): (block, fine_mask, cut, coarse)} for the usable blocks of the
    town's ring) the town is routed on the stitched grid, so a trail may leave its block; a
    neighbour absent from the mapping is a wall. Without it the town is routed alone."""
    if footprint_failed or fine_mask is None:
        return codec.Block(2), {'status': 2, 'error': 'missing or failed footprint target'}, None, {}
    if control is None or coarse is None:
        reason = 'terrain-control neighbourhood incomplete' if control is None else 'exclusion evidence incomplete'
        return codec.Block(4), {'status': 4, 'error': reason}, None, {}
    if any(value is None for value in (buildings, instances, block)):
        return codec.Block(3), {'status': 3}, None, {}
    # No ACTX entry is full terrain: datpipe writes a block's cut only where a building floor
    # meets the terrain, so a town of huts, tents or raised floors has none. (Status 1 stays
    # reserved in the format; this producer no longer emits it.)
    destinations, _apertures, ignored, gaps = paths.destinations_from_sources(
        buildings, instances, lambda x, y: production._position_height(block, x, y))
    centre, admitted = _routing_part(block, control, fine_mask, cut, coarse, road_threshold_q8)
    # Each routed block: its word, its south-west corner in the grid (75 cm texels) and admission.
    placed = {block.word: (0, 0, admitted)}
    grid, offset = centre, 0
    if neighbours is not None and not _needs_ring(centre, destinations, control, neighbours):
        neighbours = None
    if neighbours is not None:
        offset = RING * 19200
        parts, placed = [], {}
        for dy in range(-RING, RING + 1):
            for dx in range(-RING, RING + 1):
                corner = ((dx + RING) * codec.SIDE, (dy + RING) * codec.SIDE)
                if dx == 0 and dy == 0:
                    parts.append(centre)
                    placed[block.word] = (*corner, admitted)
                    continue
                entry = neighbours.get((dx, dy))
                if entry is None:
                    parts.append(None)
                    continue
                neighbour, neighbour_fine, neighbour_cut, neighbour_coarse = entry
                part, part_admitted = _routing_part(neighbour, control, neighbour_fine, neighbour_cut,
                                                    neighbour_coarse, road_threshold_q8)
                parts.append(part)
                placed[neighbour.word] = (*corner, part_admitted)
        grid = paths.Grid.stitch(parts)
        for destination in destinations:
            _shift(destination, offset)
    # Traffic can pass through semantic clearances. Its wear still obeys the final
    # admission mask; a clearance is not a wall in the authoritative game world.
    routes, use, route_gaps, pairs = paths.build_network(grid, destinations)
    wear = paths.wear_field(grid, use, destinations)
    wear_side = grid.side * 2
    quantized = {}
    for word, (ox, oy, allowed) in placed.items():
        region = [wear[(oy + ty) * wear_side + ox + tx] for ty in range(codec.SIDE) for tx in range(codec.SIDE)]
        quantized[word] = (codec.quantize([v if allowed[i] else 0 for i, v in enumerate(region)]),
                           sum(v > 0 for v in region))
    pixels, candidates = quantized.pop(block.word)
    spill = {word: values for word, (values, _count) in quantized.items() if any(values)}
    for destination in destinations:
        _shift(destination, -offset)
    report = {'status': 0, 'routes': len(routes), 'destinations': len(destinations),
              'nearby_pairs_without_shortcut': pairs, 'nonzero_texels': sum(v > 0 for v in pixels),
              'admitted_texels': sum(admitted), 'candidate_wear_texels': candidates,
              'worn_ground_m2': sum(v >= 128 for v in pixels) * codec.TEXEL_CM**2 / 1e4,
              'spill_blocks': sorted(f'0x{word:04X}' for word in spill),
              'ignored_instances': ignored, 'gaps': gaps + route_gaps}

    def local(node):
        x, y = grid.center(node)
        return [x - offset, y - offset]

    network = {'schema': 'mattekar.town-paths.v1', 'word': f'0x{block.word:04X}',
               'units': 'AC landblock-local centimetres (a trail may leave 0..19200); z is source terrain height',
               # Every routed destination, so each route endpoint is listed; a door whose foot
               # crossed the seam takes its height from the stitched grid.
               'destinations': [dict(d, z=production._position_height(block, int(d['x']), int(d['y']))
                                     if 0 <= d['x'] < 19200 and 0 <= d['y'] < 19200 else grid.height[d['node']])
                                for d in destinations if d.get('node') is not None],
               'routes': [{'kind': r['kind'], 'weight': r['weight'], 'from': r['from'], 'to': r['to'],
                           'points': [[*local(n), grid.height[n], int(grid.road[n] >= paths.ROAD_NODE)]
                                      for n in r['nodes']]} for r in routes]}
    return codec.Block(0, pixels), report, (grid, routes, destinations, network, wear), spill


class Inputs:
    """Every world input read once, with the identities the artifact binds."""

    def __init__(self, world_paths, words=None, *, allow_custom_water_source=False):
        self.paths = {key: Path(value) for key, value in world_paths.items()}
        self.hashes = tuple(file_hash(self.paths[key]) for key in codec.WORLD_INPUTS)
        self.index = town_index.TownIndex(self.paths['index'].read_bytes())
        self.source = production.read_source(self.paths['source'], expected_stream=None, required_centers=())
        self.words = tuple(sorted(words)) if words is not None else town_words(self.source, self.index)
        if (not self.words and self.index.blocks) or any(word not in self.source.blocks for word in self.words):
            raise ValueError('town wear scope is empty or outside the world source')
        apertures = json.loads(self.paths['apertures'].read_text('ascii'))
        self.exported = {int(word, 16) for word in apertures.get('words', ())}
        self.buildings = {int(key, 16): value['buildings'] for key, value in apertures['blocks'].items()}
        self.scenery = parse_footprints(self.paths['footprints'].read_bytes())
        ring = {neighbour for word in self.words for neighbour in neighbourhood(word).values()}
        self.cuts = paths.read_terrain_cuts(self.paths['cut'], tuple(sorted(
            set(self.words) | {word for word in ring if word in self.source.blocks})))
        self.water_cells, _ = production.read_water_cells(
            self.paths['water'], allow_custom_source=allow_custom_water_source)
        self.water_words = production.water_word_sets(self.water_cells)
        self.shoreline = production._global_dry_shoreline_cells(self.water_cells)
        self._coarse = {}

    def coarse(self, word):
        if word not in self._coarse:
            self._coarse[word] = coarse_cells(self.source, self.water_cells, self.water_words, self.shoreline, word)
        return self._coarse[word]

    def neighbours(self, word):
        """The usable blocks of a town's ring: (offset, word, block, fine mask, cut, coarse).
        A block with missing or failed evidence is left out, so the routing treats it as a wall."""
        usable = []
        for offset, neighbour in sorted(neighbourhood(word).items()):
            block = self.source.blocks.get(neighbour)
            fine_mask = self.scenery.fine_masks[128].get(neighbour)
            if block is None or fine_mask is None or neighbour in self.scenery.failed_words:
                continue
            coarse = self.coarse(neighbour)
            if coarse is not None:
                usable.append((offset, neighbour, block, fine_mask, self.cuts.get(neighbour), coarse))
        return tuple(usable)

    def task(self, word, road_threshold_q8):
        exported = word in self.exported
        rows = self.index.blocks.get(word, ())
        return (word, self.buildings.get(word, []) if exported else None, instance_rows(rows),
                self.source.blocks[word], self.scenery.fine_masks[128].get(word), self.cuts[word],
                self.coarse(word), word in self.scenery.failed_words, road_threshold_q8,
                self.neighbours(word))

    def unchanged(self):
        return self.hashes == tuple(file_hash(self.paths[key]) for key in codec.WORLD_INPUTS)


_WORKER_CONTROL = None


def _worker_init(control_path):
    global _WORKER_CONTROL
    _WORKER_CONTROL = production.read_terrain_control(Path(control_path))


def _produce(task, control=None, previews=False):
    word, buildings, rows, block, fine_mask, cut, coarse, failed, threshold, ring = task
    control = control or _WORKER_CONTROL
    # A neighbour whose terrain-control neighbourhood is incomplete cannot be routed: a wall.
    neighbours = {offset: (neighbour_block, neighbour_fine, neighbour_cut, neighbour_coarse)
                  for offset, neighbour, neighbour_block, neighbour_fine, neighbour_cut, neighbour_coarse in ring
                  if production._bank_neighbours_present(control, neighbour)}
    try:
        block_result, report, preview, spill = produce_block(
            buildings, rows, block, control if production._bank_neighbours_present(control, word) else None,
            fine_mask, cut, coarse, footprint_failed=failed, road_threshold_q8=threshold, neighbours=neighbours)
    except (ValueError, OSError, KeyError, struct.error, production.ProductionError) as error:
        block_result, report, preview, spill = codec.Block(4), {'status': 4, 'error': str(error)}, None, {}
    return word, block_result, report, (preview if previews else None), spill


def merge_spill(blocks, results):
    """Town blocks plus every block a town's trails reached: each block keeps the most-worn value
    any town gave it. A failed town block stays zero; a non-town block joins as produced."""
    merged = dict(blocks)
    for _word, _block, _report, _preview, spill in results:
        for word, pixels in spill.items():
            current = merged.get(word)
            if current is None:
                merged[word] = codec.Block(0, pixels)
            elif current.status == 0:
                merged[word] = codec.Block(0, bytes(map(max, current.pixels, pixels)))
    return merged


def generate(world_paths, *, words=None, road_threshold_q8=ROAD_THRESHOLD_Q8, workers=None,
             allow_custom_water_source=False):
    """(ACBW bytes, report) for every town, or for `words` only."""
    if type(road_threshold_q8) is not int or not 1 <= road_threshold_q8 <= 255:
        raise ValueError('invalid road threshold')
    if set(world_paths) != set(codec.WORLD_INPUTS):
        raise ValueError('town wear requires every world input path')
    started = time.perf_counter()
    inputs = Inputs(world_paths, words, allow_custom_water_source=allow_custom_water_source)
    tasks = [inputs.task(word, road_threshold_q8) for word in inputs.words]
    worker_count = min(max(workers or compact.default_worker_count(), 1), len(tasks))
    if not tasks:
        results = []
    elif worker_count == 1:
        control = production.read_terrain_control(inputs.paths['control'])
        results = [_produce(task, control) for task in tasks]
    else:
        with concurrent.futures.ProcessPoolExecutor(max_workers=worker_count, initializer=_worker_init,
                                                    initargs=(str(inputs.paths['control'].resolve()),)) as pool:
            results = list(pool.map(_produce, tasks, chunksize=4))
    towns = {word: block for word, block, _report, _preview, _spill in results}
    blocks = merge_spill(towns, results)
    if not blocks:
        # A server without a town catalogue produces a neutral tier. ACBW v2 requires
        # one directory entry; its zero block and all absent blocks sample the same.
        blocks[min(inputs.source.blocks)] = codec.Block(0)
    data = codec.encode(blocks, inputs.hashes, road_threshold_q8=road_threshold_q8,
                        producer_revision=PRODUCER_REVISION, recipe_revision=RECIPE_REVISION)
    codec.parse(data, expected_words=blocks, expected_world_hashes=inputs.hashes)
    # Detect an input changed during generation before publishing a result under its old identity.
    if not inputs.unchanged():
        raise ValueError('town wear inputs changed during generation')
    report = {'schema': 'mattekar.town-wear-report.v2', 'producer_revision': PRODUCER_REVISION,
              'recipe_revision': RECIPE_REVISION, 'road_threshold_q8': road_threshold_q8,
              'towns': len(towns), 'spill_blocks': len(blocks) - len(towns) if towns else 0, 'bytes': len(data),
              'statuses': {name: sum(block.status == status for block in towns.values())
                           for status, name in enumerate(codec.STATUS_NAMES)},
              'artifact_sha256': hashlib.sha256(data).hexdigest(),
              'seconds': round(time.perf_counter() - started, 3),
              'blocks': {f'0x{word:04X}': dict(report, status_name=codec.STATUS_NAMES[block.status])
                         for word, block, report, _preview, _spill in results}}
    return data, report


def build_tier(tier_directory, world_paths, *, report_path=None, workers=None, allow_custom_water_source=False):
    """Bake the shipped Base tier: every town's wear as its one chunk (`acbw_0000_255.acbw`),
    then the version marker, written last."""
    from tools.rendition import biome_town_wear_tier_v1 as tier

    data, report = generate(world_paths, workers=workers, allow_custom_water_source=allow_custom_water_source)
    side = tier.WORLD_CHUNK_SIDE
    (origin,) = tier.world_chunk_origins(side)
    chunk_name = tier.chunk_file_name(origin, side)
    tier_directory = Path(tier_directory)
    tier_directory.mkdir(parents=True, exist_ok=True)
    tier.sweep_temporaries(tier_directory)
    (tier_directory / tier.VERSION_MARKER_NAME).unlink(missing_ok=True)
    for name in tier.list_tier_files(tier_directory):
        if name != chunk_name:
            (tier_directory / name).unlink()
    temporary = tier_directory / f".{chunk_name}.{uuid.uuid4().hex}.tmp"
    try:
        temporary.write_bytes(data)
        os.replace(temporary, tier_directory / chunk_name)
    finally:
        temporary.unlink(missing_ok=True)
    index = town_index.TownIndex(Path(world_paths['index']).read_bytes())
    tier.write_version_marker(tier_directory, tier.VersionMarker(
        codec.VERSION, RECIPE_REVISION, side, 0, index.tag()))
    if report_path is not None:
        Path(report_path).parent.mkdir(parents=True, exist_ok=True)
        write_json_atomic(Path(report_path), report, indent=1)
    return report


def stale_inputs(chunk_path, world_paths):
    """The world inputs whose current bytes differ from those the baked chunk binds (a missing
    input counts as changed); empty when the chunk is current with them."""
    artifact = codec.read(chunk_path)
    return [key for key, digest in zip(codec.WORLD_INPUTS, artifact.world_hashes)
            if not Path(world_paths[key]).is_file() or file_hash(world_paths[key]) != digest]


def preview(word, world_paths, output):
    """network.json and wear.png (the town and its routed ring, unadmitted wear) for one town,
    generated in this process."""
    inputs = Inputs(world_paths, (word,))
    control = production.read_terrain_control(inputs.paths['control'])
    _word, _block, report, result, _spill = _produce(inputs.task(word, ROAD_THRESHOLD_Q8), control, previews=True)
    folder = Path(output) / f'{word:04X}'
    folder.mkdir(parents=True, exist_ok=True)
    if result is not None:
        grid, routes, destinations, network, wear = result
        write_json_atomic(folder / 'network.json', network, indent=1)
        offset = RING * 19200
        shifted = [dict(d, x=d['x'] + offset, y=d['y'] + offset) for d in destinations]
        (folder / 'wear.png').write_bytes(paths.render(grid, wear, routes, shifted))
    write_json_atomic(folder / 'report.json', report, indent=1)
    return report


def _world_paths(root):
    return {key: Path(root) / value for key, value in WORLD_PATHS.items()}


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    commands = parser.add_subparsers(dest='command', required=True)
    scope = commands.add_parser('scope', help='write the town landblocks, one hex word per line')
    scope.add_argument('--out', type=Path, default=ROOT / WORDS_PATH)
    bake = commands.add_parser('tier', help='bake the shipped Base tier into DIR (BiomeTownWear)')
    bake.add_argument('directory', type=Path)
    bake.add_argument('--workers', type=int)
    one = commands.add_parser('preview', help='network and wear image for one town landblock')
    one.add_argument('word', type=lambda value: int(value, 16))
    one.add_argument('--output', type=Path, default=ROOT / SAVED / 'preview')
    args = parser.parse_args(argv)
    world = _world_paths(ROOT)
    if args.command == 'scope':
        source = production.read_source(world['source'], expected_stream=None, required_centers=())
        words = town_words(source, town_index.load(world['index']))
        args.out.parent.mkdir(parents=True, exist_ok=True)
        args.out.write_text(''.join(f'0x{word:04X}\n' for word in words), encoding='ascii')
        print(f'town wear scope: {len(words)} landblocks -> {args.out}')
        return 0
    if args.command == 'tier':
        report = build_tier(args.directory, world, report_path=ROOT / REPORT_PATH, workers=args.workers)
    else:
        report = preview(args.word, world, args.output)
    print(json.dumps({key: value for key, value in report.items() if key != 'blocks'}, indent=2))
    return int(args.command == 'preview' and report.get('status', 0) != 0)


if __name__ == '__main__':
    raise SystemExit(main())
