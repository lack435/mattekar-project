"""Clean faceted gems built from a retail Setup's crystal parts (numpy only; blender_align.py runs it inside Blender).

Meshy models crystals as lumpy blobs and welds a floating crystal to whatever is near it, so items whose crystals
are part of their look are generated without them and the fit adds gems itself. Each gem takes its place, size and
axis from the retail crystal it replaces, so a crystal that floats in the retail item floats here too: a pointed
crystal of eight facets either side of a short girdle, at the retail crystal's widest point. A crystal retail draws
partly on another surface (the Weeping gems' dark base is the haft's stone texture) instead keeps its retail facets
exactly, base and all: its cut is deliberately uneven, which the pointed gem would lose.
"""
import numpy as np

SIDES = 8


def crystals(triangles):
    """Split a crystal surface's triangles into its separate crystals: groups of triangles that share corners."""
    return [triangles[group] for group in crystal_groups(triangles)]


def crystal_groups(triangles):
    """crystals() as index arrays into triangles, in the same order: a crystal that shares its surface with other
    parts is picked out by its index here."""
    corners = triangles.reshape(-1, 3)
    keys = np.round(corners, 6)
    _, vertex = np.unique(keys, axis=0, return_inverse=True)
    vertex = vertex.reshape(-1, 3)
    parent = list(range(int(vertex.max()) + 1))

    def find(i):
        while parent[i] != i:
            parent[i] = parent[parent[i]]
            i = parent[i]
        return i

    for a, b, c in vertex:
        for other in (b, c):
            ra, rb = find(int(a)), find(int(other))
            if ra != rb:
                parent[rb] = ra
    groups = {}
    for index, row in enumerate(vertex):
        groups.setdefault(find(int(row[0])), []).append(index)
    members = [np.array(indices) for indices in groups.values()]
    pieces = [triangles[indices] for indices in members]
    # A crystal inlaid through a blade is drawn as two open halves, one on each face (the Atlan dagger's, the
    # spear's). Each open piece pairs once, with the open piece nearest it when each is the other's nearest and
    # their centres lie closer than 60% of their size; a whole crystal is closed and never pairs.
    centres = [piece.reshape(-1, 3).mean(axis=0) for piece in pieces]
    sizes = [np.ptp(piece.reshape(-1, 3), axis=0).max() for piece in pieces]
    opened = [i for i, piece in enumerate(pieces) if is_open(piece)]
    bulges = {i: _bulge(pieces[i]) for i in opened}

    def nearest(i):
        # Opposing halves bulge out of opposite faces; two stones' halves on the same face bulge the same way.
        others = [j for j in opened if j != i and bulges[i] @ bulges[j] < 0]
        return min(others, key=lambda j: np.linalg.norm(centres[i] - centres[j])) if others else None

    paired, out = set(), []
    for i in opened:
        j = nearest(i)
        if i in paired or j is None or j in paired or nearest(j) != i:
            continue
        if np.linalg.norm(centres[i] - centres[j]) < 0.6 * max(sizes[i], sizes[j]):
            out.append(np.concatenate([members[i], members[j]]))
            paired |= {i, j}
    return out + [group for k, group in enumerate(members) if k not in paired]


def is_open(triangles):
    """Whether a triangle soup has a boundary: an edge only one of its triangles uses."""
    corners = np.round(triangles, 6)
    edges = {}
    for triangle in corners:
        for a, b in ((0, 1), (1, 2), (2, 0)):
            key = tuple(sorted((tuple(triangle[a]), tuple(triangle[b]))))
            edges[key] = edges.get(key, 0) + 1
    return any(count == 1 for count in edges.values())


def _edges(triangles):
    """Each triangle's three edges as sorted pairs of rounded corners."""
    corners = [tuple(map(tuple, triangle)) for triangle in np.round(triangles, 6)]
    return [[tuple(sorted((triangle[a], triangle[b]))) for a, b in ((0, 1), (1, 2), (2, 0))] for triangle in corners]


def closing_triangles(crystal, others):
    """Indices into others of the triangles that close an open crystal drawn partly on another surface: retail drew
    the Weeping gems' dark base with the haft's stone texture. Grows from the crystal's open edges through triangles
    sharing an edge with them, never past the crystal's bounds grown by its own size, so a haft or blade the
    crystal touches stays out. Empty for a closed crystal and for one this does not close (an inlaid half beside its
    blade); retail leaves a few slits, so closed means under a tenth of the edges still open."""
    if not len(others) or not is_open(crystal):
        return np.array([], dtype=int)
    corners = crystal.reshape(-1, 3)
    low, high = corners.min(axis=0), corners.max(axis=0)
    pad = float(np.ptp(corners, axis=0).max())
    near = np.all((others >= low - pad) & (others <= high + pad), axis=(1, 2))
    other_edges = _edges(others)
    counts = {}
    for edges in _edges(crystal):
        for edge in edges:
            counts[edge] = counts.get(edge, 0) + 1
    def closed():
        return sum(1 for count in counts.values() if count == 1) < 0.1 * len(counts)

    chosen = []
    # Stop at the first ring that closes it: growing on through the last slits would reach the haft.
    while not closed():
        rim = {edge for edge, count in counts.items() if count == 1}
        added = [i for i in np.flatnonzero(near) if i not in chosen and any(e in rim for e in other_edges[i])]
        if not added:
            return np.array([], dtype=int)
        for i in added:
            for edge in other_edges[i]:
                counts[edge] = counts.get(edge, 0) + 1
        chosen += added
    return np.array(sorted(chosen), dtype=int)


def enclosed_triangles(crystal, others, closing, surfaces):
    """Indices into others of the triangles wholly inside the closed crystal's bounds that connect, edge to edge, to
    its closing triangles: the rest of a dark base retail drew in more than one ring (the Weeping Wand's gem left 18 such
    faces after its closing ring). They belong to the gem, not the item, so the alignment leaves them out; the gem
    itself is built from the crystal and its closing ring alone. surfaces gives each of others' surface: only the
    surfaces the ring is drawn in count, so a gold talon inside the bounds stays out, and so does a haft or talon
    reaching past them."""
    if not len(closing):
        return np.array([], dtype=int)
    # The closed gem's bounds: an open crown alone leaves out the base its closing ring adds.
    corners = np.concatenate([crystal.reshape(-1, 3), others[np.asarray(closing)].reshape(-1, 3)])
    slack = 1e-3 * float(np.ptp(corners, axis=0).max())
    low, high = corners.min(axis=0) - slack, corners.max(axis=0) + slack
    surfaces = np.asarray(surfaces)
    base = set(surfaces[np.asarray(closing)].tolist())
    inside = np.flatnonzero(np.all((others >= low) & (others <= high), axis=(1, 2))
                            & np.isin(surfaces, list(base)))
    edges = _edges(others)
    reached = set(int(i) for i in closing)
    rim = {edge for i in reached for edge in edges[i]}
    while True:
        added = [i for i in inside if i not in reached and any(e in rim for e in edges[i])]
        if not added:
            break
        reached.update(int(i) for i in added)
        rim.update(edge for i in added for edge in edges[i])
    return np.array(sorted(reached - set(int(i) for i in closing)), dtype=int)


def centre(vertices):
    """The centre of a gem's bounds, which scaled() shrinks it about."""
    return (vertices.min(axis=0) + vertices.max(axis=0)) * 0.5


def scaled(vertices, factor, about=None):
    """Points scaled about a gem's centre (by default their own): a smaller gem floats clear of a bulkier generated
    setting (the Weeping Mace's talons) while it still sits where the retail crystal sat. Its bake source shrinks
    about the same centre, so the gem still takes the crystal's colour."""
    middle = centre(vertices) if about is None else about
    return middle + (vertices - middle) * factor


def clearance(points, gem_vertices):
    """How far the nearest of points lies outside a gem (its convex hull), to a fiftieth of a millimetre: the gap
    between a gem and the generated setting round it. 0 when a point touches or enters it; None with no points to
    measure (nothing generated near the gem). Hull planes grow apart at its corners, so near one this is a lower
    bound, which errs toward a smaller gem."""
    if not len(points):
        return None
    if inside(points, gem_vertices).any():
        return 0.0
    low, high = 0.0, float(np.ptp(np.concatenate([points, gem_vertices]), axis=0).max())
    while high - low > 2e-5:
        middle = (low + high) * 0.5
        low, high = (low, middle) if inside(points, gem_vertices, middle).any() else (middle, high)
    return low


def faceted(triangles):
    """A gem (vertices, faces) that is the retail triangles themselves, corners welded: faces keep their order."""
    keys = np.round(triangles.reshape(-1, 3), 6)
    unique, index = np.unique(keys, axis=0, return_inverse=True)
    return unique, index.reshape(-1, 3)


def _bulge(triangles):
    """The way an open half bulges: from the centre of its boundary corners to the centre of its other corners, or,
    for a half with every corner on its rim, its area-weighted face normal (retail winds faces outward)."""
    corners = np.round(triangles, 6)
    edges = {}
    for triangle in corners:
        for a, b in ((0, 1), (1, 2), (2, 0)):
            key = tuple(sorted((tuple(triangle[a]), tuple(triangle[b]))))
            edges[key] = edges.get(key, 0) + 1
    rim = {point for key, count in edges.items() if count == 1 for point in key}
    every = {tuple(point) for point in corners.reshape(-1, 3)}
    inner = every - rim
    if not inner:
        return np.cross(triangles[:, 1] - triangles[:, 0], triangles[:, 2] - triangles[:, 0]).sum(axis=0)
    return np.mean(list(inner), axis=0) - np.mean(list(rim), axis=0)


def build(triangles):
    """A faceted gem (vertices, faces) filling the retail crystal given as triangles: its apexes are the crystal's
    two tips (its farthest-apart corners), so it points exactly where the retail crystal points; the girdle sits
    at the other corners' mean height along that line, with an elliptical section matching their spread, or, for
    a crystal whose side corners form two rings, the gem keeps both rings as a prism. A principal-axis fit would
    tilt the gem whenever the retail girdle is uneven."""
    points = np.unique(np.round(triangles.reshape(-1, 3), 7), axis=0)
    distance = np.linalg.norm(points[:, None] - points[None], axis=2)
    tip, base = np.unravel_index(int(np.argmax(distance)), distance.shape)
    # A crystal drawn as two halves has a tip on each face; each end's tip is the mean of the corners at that end
    # (within the outer tenth of the tip-to-tip line).
    along = (points - points[base]) @ ((points[tip] - points[base]) / distance[tip, base]) / distance[tip, base]
    ends = [along > 0.9, along < 0.1]
    top, bottom = (points[mask].mean(axis=0) for mask in ends)
    axis = (top - bottom) / np.linalg.norm(top - bottom)
    rest = points[~(ends[0] | ends[1])]
    if len(rest) < 2:
        rest = points
    offsets = rest - bottom
    heights = offsets @ axis
    across = offsets - np.outer(heights, axis)
    values, vectors = np.linalg.eigh(np.cov(across.T) if len(rest) > 1 else np.eye(3))
    first = vectors[:, np.argmax(values)]
    first = first - axis * (first @ axis)
    first /= np.linalg.norm(first)
    second = np.cross(axis, first)
    axes = np.array([axis, first, second])
    centre = bottom
    low, high = 0.0, float(np.linalg.norm(top - bottom))
    width = np.array([np.ptp(across @ first), np.ptp(across @ second)]) * 0.5
    rings = _prism_rings(heights, high - low)
    if rings is None:
        # Keep the girdle off the apexes, so a crystal measured as a flat point still gets a crown and a pavilion.
        girdle = float(np.clip(heights.mean(), low + 0.2 * (high - low), high - 0.2 * (high - low)))
        band = 0.03 * (high - low)
        rings = (girdle + band, girdle - band)
    angles = np.arange(SIDES) * 2 * np.pi / SIDES + np.pi / SIDES
    ring = np.stack([np.cos(angles) * width[0], np.sin(angles) * width[1]], axis=1) / np.cos(np.pi / SIDES)
    vertices = [(high, 0.0, 0.0), (low, 0.0, 0.0)]
    for height in rings:
        vertices += [(height, y, z) for y, z in ring]
    vertices = np.array(vertices)
    top, upper, lower = 0, 2, 2 + SIDES
    faces = []
    for j in range(SIDES):
        k = (j + 1) % SIDES
        faces.append((top, upper + j, upper + k))
        faces.append((upper + j, lower + j, lower + k))
        faces.append((upper + j, lower + k, upper + k))
        faces.append((1, lower + k, lower + j))
    return vertices @ axes + centre, np.array(faces)


def _prism_rings(heights, length):
    """(upper, lower) ring heights when the retail crystal's side corners form two separate rings, a prism with
    pointed ends (the Taulandoi's: rings at a quarter and three quarters of its length), else None for a single
    girdle, even an uneven one (the Atlan sword's spreads over a sixth of its length). Two rings are two tight
    groups of at least three corners (the fewest that go round a crystal) with a wide gap between them: the gap is
    over a fifth of the length and each group spans under half of it. A lone stray corner is never a ring, even
    when a crystal drawn as two open halves repeats it on each face."""
    ordered = np.sort(heights)
    if len(ordered) < 4:
        return None
    gaps = np.diff(ordered)
    split = int(np.argmax(gaps))
    gap = float(gaps[split])
    lower, upper = ordered[:split + 1], ordered[split + 1:]
    if min(len(lower), len(upper)) < 3 or gap < 0.2 * length or max(np.ptp(lower), np.ptp(upper)) >= 0.5 * gap:
        return None
    return float(upper.mean()), float(lower.mean())


def inside(points, gem_vertices, margin=0.0):
    """Which points lie inside a gem (a convex hull given by its vertices), grown by margin."""
    from itertools import combinations
    centre = gem_vertices.mean(axis=0)
    planes = []
    for a, b, c in combinations(range(len(gem_vertices)), 3):
        normal = np.cross(gem_vertices[b] - gem_vertices[a], gem_vertices[c] - gem_vertices[a])
        length = np.linalg.norm(normal)
        if length < 1e-12:
            continue
        normal /= length
        offset = normal @ gem_vertices[a]
        side = gem_vertices @ normal - offset
        if (side <= 1e-9).all() or (side >= -1e-9).all():
            if normal @ centre - offset > 0:
                normal, offset = -normal, -offset
            planes.append((normal, offset))
    result = np.ones(len(points), dtype=bool)
    for normal, offset in planes:
        result &= points @ normal - offset <= margin
    return result
