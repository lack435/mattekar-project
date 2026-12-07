"""Dimension-only fitting of the remaining authored tavern architecture.

Rows are name, material, owner-center (None for exterior), mesh, position, yaw.
Positions use the comparison frame relative to the source placement origin.
"""
import math
import random
import runpy
from holtburg_tavern_exterior_geometry import foundation, corners, empty, append

REAR = (-205, -787.5, 155)
WEST = (-600, 0, 450)
EAST = (650, 0, 450)
UPPER = (0, 0, 625)


def build(source):
    cache = {}

    def generate(family, name, *args, **kwargs):
        key = family, name
        if key not in cache:
            cache[key] = runpy.run_path(str(source/family/(name+'.py')))['build']
        return cache[key](*args, **kwargs)

    rows = []

    def add(name, material, owner, mesh, position=(0, 0, 0), yaw=0):
        rows.append((name, material, owner, mesh, position, yaw))

    add('Foundation', 'Foundation', None, foundation(source))
    for role,data in corners(source).items():
        add('ExteriorCorners_'+role, 'Foundation' if role=='stone' else 'Mortar', None, data)
    for i, (role, data) in enumerate(generate('gable', 'gable', 1000, 650, 190, 250).items()):
        add('Gable_'+role, 'Gable_'+str(i), None, data, (-500, -508, 350))
    add('Header', 'Surface_7', REAR, generate('study', 'ceiling_beam', 2000), (-950, -448, 310))
    points = [(-850, -500), (-850, -700), (-475, -1075), (85, -1075), (440, -700), (440, -500)]
    angles = [math.atan2(b[1]-a[1], b[0]-a[0]) for a, b in zip(points, points[1:])]
    for i, (a, b) in enumerate(zip(points, points[1:])):
        sm = math.tan((angles[i]-angles[i-1])/2) if i else 0
        em = math.tan((angles[i+1]-angles[i])/2) if i+1 < len(angles) else 0
        add('RearTrim_'+str(i), 'Surface_7', REAR,
            generate('study', 'joinery', math.dist(a, b), start_miter=sm, end_miter=em),
            (*a, 0), math.degrees(angles[i]))
    regions = [((-950, -500), (100, 50), 731), ((440, -500), (100, 50), 732)]
    for x in (-250, 200):
        for y, depth in ((-500, 100), (400, 50)):
            regions.append(((x, y), (50, depth), 733+len(regions)))
    for i, ((x, y), (width, depth), seed) in enumerate(regions):
        owner = REAR if y < 0 else (WEST if x < 0 else EAST)
        add('Plinth_'+str(i), 'Surface_7', owner,
            generate('study', 'plinth', width, depth, 73, seed), (x, y, 0))
        for role, data in generate('study', 'replacement_pier', width, depth, 237, seed=seed).items():
            add('Pier_'+str(i)+'_'+role, 'Mortar' if role == 'mortar' else 'StoneRelief',
                owner, data, (x, y, 73))
    for i, x in enumerate((-250, 200)):
        owner = (-225 if i == 0 else 225, 0, 190)
        for side, position, yaw in ((0, (x, -400, 0), 90), (1, (x+50, 400, 0), -90)):
            add(f'BarBase_{i}_{side}', 'Surface_7', owner,
                generate('study', 'joinery', 800, base_only=True), position, yaw)
        add('Countertop_'+str(i), 'Countertop', owner, generate('study', 'countertop'),
            (x+54, -400, 94.2), 90)
    for i, (position, yaw) in enumerate((((-200, -450, 0), 0), ((200, -500, 0), 180))):
        add('RearBase_'+str(i), 'Surface_7', REAR,
            generate('study', 'joinery', 400, base_only=True), position, yaw)
    for role, data in generate('gable', 'interior_gable', 900, 585).items():
        for i, (position, yaw, owner) in enumerate((((1048, 450, 315), -90, EAST),
                                                    ((-948, -450, 315), 90, WEST))):
            add(f'InnerGable_{role}_{i}', 'EntryPlaster' if role == 'plaster' else 'EntryTimber',
                owner, data, position, yaw)
    for back, position, yaw in ((False, (200, -446, 350), 180), (True, (-200, 451, 350), 0)):
        for role, data in generate('gable', 'entry', depth_scale=.35 if back else 1).items():
            add(('BackEntry_' if back else 'Entry_')+role,
                'Gable_2' if role == 'iron' else 'EntryTimber', UPPER, data, position, yaw)
    rails = generate('gable', 'entry', rail_length=900, rail_roof_slope=1.25, rail_seat_lift=5)['timber']
    for i, (position, yaw) in enumerate((((-198, -450, 350), 90), ((198, 450, 350), -90))):
        add('EntryRail_'+str(i), 'EntryTimber', UPPER, rails, position, yaw)
    runs = [((1050, -450), (1050, 450), [(0, 355), (545, 900)], EAST),
            ((-950, 450), (-950, -450), [(0, 355), (545, 900)], WEST),
            ((250, -450), (1050, -450), [(190, 330), (680, 800)], EAST),
            ((-250, 450), (-950, 450), [(190, 290), (640, 700)], WEST)]
    for run, (a, b, low, owner) in enumerate(runs):
        dx, dy = b[0]-a[0], b[1]-a[1]
        length = math.hypot(dx, dy)
        for upper, spans, z in ((False, low, 72), (True, [(0, length)], 295)):
            for j, (begin, end) in enumerate(spans):
                mesh = generate('study', 'junction_trim', end-begin, upper=upper,
                                start_miter=1 if run < 2 and begin == 0 else 0,
                                end_miter=1 if run >= 2 and end == length else 0)
                add(f'Junction_{run}_{int(upper)}_{j}', 'Surface_7', owner, mesh,
                    (a[0]+begin*dx/length, a[1]+begin*dy/length, z), math.degrees(math.atan2(dy, dx)))
    rng, seed = random.Random(602), 0
    for side, x in enumerate((-250, 200)):
        # Consume the original corner-course choices so the accepted arch's
        # stones keep their sizes. Wrapped piers replace those corner courses.
        for _ in range(2):
            z = 74
            while z < 309:
                height = min(rng.uniform(28, 37), 309-z)
                if 309-z-height < 12:
                    height = 309-z
                rng.uniform(17, 23)
                rng.uniform(4, 7)
                z += height
                seed += 1
        mesh = empty()
        path = [(0, 150), (50, 230), (150, 280), (650, 280), (750, 230), (800, 150)]
        for a, b in zip(path, path[1:]):
            dy, dz = b[0]-a[0], b[1]-a[1]
            distance = math.hypot(dy, dz)
            count = math.ceil(distance/34)
            for i in range(count):
                length = distance/count
                height = rng.uniform(8, 12)
                inset = height-1.5
                depth = rng.uniform(58, 62)
                origin = (x-rng.uniform(4, 6), -400+a[0]+dy*i/count+dz/distance*inset,
                          a[1]+dz*i/count-dy/distance*inset)
                data = generate('study', 'stone_edges', length-.9, depth, height, seed)
                positions = [(origin[0]+vy, origin[1]+vx*dy/distance-vz*dz/distance,
                              origin[2]+vx*dz/distance+vz*dy/distance) for vx, vy, vz in data['vertices']]
                append(mesh, data, positions)
                seed += 1
        add('ArchEdges_'+str(side), 'StoneRelief', (-225 if side == 0 else 225, 0, 190), mesh)
    return rows


def batches(source):
    """Merge pieces sharing an owner and material to avoid a draw per trim run."""
    groups = {}
    for _, material, owner, data, position, yaw in build(source):
        mesh = groups.setdefault((material, owner), empty())
        angle = math.radians(yaw)
        co, si = math.cos(angle), math.sin(angle)
        positions = [(position[0]+x*co-y*si, position[1]+x*si+y*co, position[2]+z)
                     for x, y, z in data['vertices']]
        append(mesh, data, positions)
    rows = []
    for (material, owner), mesh in groups.items():
        suffix = 'Exterior' if owner is None else '_'.join(str(v) for v in owner).replace('-', 'm').replace('.', 'p')
        rows.append(('Architecture_'+material+'_'+suffix, material, owner, mesh, (0, 0, 0), 0))
    return rows
