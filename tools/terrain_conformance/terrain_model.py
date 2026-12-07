"""Independent re-derivation of the terrain runtime's deterministic geometry + control math.

Every value computed here is derived from an INDEPENDENT source (raw CellLandblock records via
datfile.py, plus the region height table from the export header) by re-implementing the DOCUMENTED
runtime algorithm -- NOT by reading the runtime's own output. The UE runtime (AcWorldStreamer /
AcTerrainMath.h) and datpipe's exporter must MATCH these results; that is the whole point of the
baseline rule in the conformance spec.

Mirrors, exactly:
  * AcWorldStreamer::SpawnTerrainGenerated  -- vertex positions, UVs, seam-aware normals, topology.
  * AcSplitDir (AcTerrainMath.h)             -- AC per-cell diagonal split.
  * AcWorldStreamer::ReadControlPlanes       -- ACTC v1/v2/v3 decode.
  * The padded-control + 8-neighbor-gutter assembly + ControlScale/Offset/Texel.
  * AcUtil::AcWorldToUe                       -- landblock placement + world-origin rebasing.

Units: AC metres -> UE centimetres via AC_TO_UE = 100. A landblock is 8x8 cells of 24 m (192 m).
"""
import struct
import zlib

AC_TO_UE = 100.0
AC_LANDBLOCK_METERS = 192.0
CELL_SIZE_M = 24.0
VERTEX_DIM = 9
CELL_DIM = VERTEX_DIM - 1          # 8
VERTS = VERTEX_DIM * VERTEX_DIM    # 81
TRIS_PER_BLOCK = CELL_DIM * CELL_DIM * 2   # 128


# --------------------------------------------------------------------------------------------------
# Diagonal split -- AcSplitDir (AcTerrainMath.h), from the retail client's
# CLandBlockStruct::ConstructPolygons (0x532A50) as documented in datpipe/LandSplit.cs. The hash wraps
# as uint32; its top bit picks the diagonal.
# --------------------------------------------------------------------------------------------------
_U32 = 0xFFFFFFFF


def ac_split_dir(lb_x, lb_y, cell_x, cell_y):
    """True when the cell (lb_x*8 + cell_x, lb_y*8 + cell_y) splits NW-SE (triangles LL,LR,TL / LR,TR,TL);
    False when it splits SW-NE (LL,LR,TR / TL,LL,TR).

    Retail CLandBlockStruct::ConstructPolygons (0x532A50), as documented in datpipe/LandSplit.cs: a wrapping
    uint32 hash of the global cell whose top bit set means a SW-NE cut."""
    x = (lb_x * 8 + cell_x) & _U32
    y = (lb_y * 8 + cell_y) & _U32
    hash_value = ((x * 0x0CCAC033 + 0x6C1AC587) * y - x * 0x421BE3BD - 0x519B8F25) & _U32
    return hash_value < 0x80000000


def block_topology(lb_x, lb_y):
    """The 128-triangle index list for one landblock (vertex index = X*VERTEX_DIM + Y), using AC's
    per-cell diagonal split. Mirrors SpawnTerrainGenerated's triangle loop exactly."""
    tris = []
    for x in range(CELL_DIM):
        for y in range(CELL_DIM):
            ll = x * VERTEX_DIM + y
            lr = (x + 1) * VERTEX_DIM + y
            tl = x * VERTEX_DIM + (y + 1)
            tr = (x + 1) * VERTEX_DIM + (y + 1)
            if ac_split_dir(lb_x, lb_y, x, y):
                tris += [ll, lr, tl, lr, tr, tl]
            else:
                tris += [ll, lr, tr, tl, ll, tr]
    return tris


def split_bitmap(lb_x, lb_y):
    """8x8 bit grid of the per-cell split decision (row-major cell (x,y)), for a compact invariant."""
    return [1 if ac_split_dir(lb_x, lb_y, x, y) else 0
            for x in range(CELL_DIM) for y in range(CELL_DIM)]


# --------------------------------------------------------------------------------------------------
# Vertex positions / UVs / normals. `heights` is a dict of word -> [81] height-table INDICES (from raw
# CellLandblock). `table` is the 256-float height-index -> world-Z map (from the export header).
# --------------------------------------------------------------------------------------------------
def _height_z(heights, table, lb_x, lb_y, gx, gy):
    """Seam-aware height sampler mirroring SpawnTerrainGenerated::HeightZ: out-of-range grid coords read
    the neighbour block's shared edge row; a missing neighbour (world edge) clamps to this block."""
    bx, by, vx, vy = lb_x, lb_y, gx, gy
    if vx < 0:
        bx -= 1; vx += CELL_DIM
    elif vx >= VERTEX_DIM:
        bx += 1; vx -= CELL_DIM
    if vy < 0:
        by -= 1; vy += CELL_DIM
    elif vy >= VERTEX_DIM:
        by += 1; vy -= CELL_DIM
    nb = heights.get((bx, by)) if (bx, by) != (lb_x, lb_y) else heights.get((lb_x, lb_y))
    if nb is None and 0 <= bx <= 0xFF and 0 <= by <= 0xFF:
        nb = heights.get((bx, by))
    if nb is None:
        vx = min(max(gx, 0), CELL_DIM)
        vy = min(max(gy, 0), CELL_DIM)
        nb = heights[(lb_x, lb_y)]
    return table[nb[vx * VERTEX_DIM + vy]] * AC_TO_UE


def vertex_positions(word, height, table):
    """81 vertex positions in the actor-local C=(x,-y,z)*100 frame. `height` is this block's [81]."""
    cs = CELL_SIZE_M * AC_TO_UE
    pos = []
    for x in range(VERTEX_DIM):
        for y in range(VERTEX_DIM):
            z = table[height[x * VERTEX_DIM + y]] * AC_TO_UE
            pos.append((x * cs, -y * cs, z))
    return pos


def vertex_uvs():
    """81 UVs, (X/CD, Y/CD). Shared by all blocks."""
    return [(x / CELL_DIM, y / CELL_DIM)
            for x in range(VERTEX_DIM) for y in range(VERTEX_DIM)]


def _cross(a, b):
    return (a[1] * b[2] - a[2] * b[1],
            a[2] * b[0] - a[0] * b[2],
            a[0] * b[1] - a[1] * b[0])


def _norm(v):
    m = (v[0] * v[0] + v[1] * v[1] + v[2] * v[2]) ** 0.5
    if m < 1e-8:
        return (0.0, 0.0, 1.0)
    return (v[0] / m, v[1] / m, v[2] / m)


def vertex_normals(lb_x, lb_y, heights, table):
    """Seam-aware per-vertex normals (central difference, forced +Z up), mirroring
    SpawnTerrainGenerated. `heights` must include this block; neighbours optional (world-edge fallback)."""
    cs = CELL_SIZE_M * AC_TO_UE

    def pos_at(gx, gy):
        return (gx * cs, -gy * cs, _height_z(heights, table, lb_x, lb_y, gx, gy))

    out = []
    for x in range(VERTEX_DIM):
        for y in range(VERTEX_DIM):
            dx = tuple(a - b for a, b in zip(pos_at(x + 1, y), pos_at(x - 1, y)))
            dy = tuple(a - b for a, b in zip(pos_at(x, y + 1), pos_at(x, y - 1)))
            nv = _norm(_cross(dx, dy))
            if nv[2] < 0:
                nv = (-nv[0], -nv[1], -nv[2])
            out.append(nv)
    return out


def quantize_normals(normals, places=4):
    """Tolerance-stable normal signature: round each component so tiny FP jitter can't change the hash,
    while a real orientation change does. The runtime compares with a float tolerance against these."""
    return [tuple(round(c, places) for c in n) for n in normals]


# --------------------------------------------------------------------------------------------------
# Edge signatures + seams. An edge is the height-index row along one block boundary. Adjacent AC
# landblocks SHARE their boundary vertex row, so this block's east column == the east neighbour's
# west column, etc. -- a real cross-landblock seam contract.
# --------------------------------------------------------------------------------------------------
def edge_rows(height):
    """(west, east, south, north) height-index rows. west/east are columns X=0 / X=CD (varying Y);
    south/north are rows Y=0 / Y=CD (varying X)."""
    west = [height[0 * VERTEX_DIM + y] for y in range(VERTEX_DIM)]
    east = [height[CELL_DIM * VERTEX_DIM + y] for y in range(VERTEX_DIM)]
    south = [height[x * VERTEX_DIM + 0] for x in range(VERTEX_DIM)]
    north = [height[x * VERTEX_DIM + CELL_DIM] for x in range(VERTEX_DIM)]
    return {"west": west, "east": east, "south": south, "north": north}


def seam_pairs(word):
    """The 4 neighbour words + which edges must be equal for a shared seam. Returns list of
    (neighbour_word, this_edge, neighbour_edge)."""
    lb_x, lb_y = (word >> 8) & 0xFF, word & 0xFF
    pairs = []
    if lb_x + 1 <= 0xFF:
        pairs.append((((lb_x + 1) << 8) | lb_y, "east", "west"))
    if lb_y + 1 <= 0xFF:
        pairs.append(((lb_x << 8) | (lb_y + 1), "north", "south"))
    return pairs


# --------------------------------------------------------------------------------------------------
# Placement -- AcUtil::AcWorldToUe. Landblock origin at (LbX*192, LbY*192, 0) metres, C=(x,-y,z)*100,
# minus the world-origin-rebasing offset (cm). Z is never rebased.
# --------------------------------------------------------------------------------------------------
def landblock_placement(word, origin_cm=(0, 0, 0)):
    lb_x, lb_y = (word >> 8) & 0xFF, word & 0xFF
    ax = lb_x * AC_LANDBLOCK_METERS
    ay = lb_y * AC_LANDBLOCK_METERS
    return (ax * AC_TO_UE - origin_cm[0],
            -ay * AC_TO_UE - origin_cm[1],
            0.0 - origin_cm[2])


# --------------------------------------------------------------------------------------------------
# Control blob (terrain_control.bin) -- independent decoder for ACTC v1/v2/v3, mirroring
# ReadControlPlanes. Returns (idx_plane, wt_plane) each res*res*bpt bytes, row-major (row = AC +y,
# col = AC +x), always expanded to full planes (v3 uniform -> constant).
# --------------------------------------------------------------------------------------------------
class ControlBlob:
    def __init__(self, path):
        self.path = path
        self._f = open(path, "rb")
        magic, ver, res, count = struct.unpack("<4sIHI", self._f.read(14))
        if magic != b"ACTC":
            raise ValueError(f"{path}: bad control magic {magic!r}")
        self.version = ver
        self.res = res
        self.count = count
        self.bpt = 2 if ver >= 2 else 4        # bytes per texel (v2/v3 RG, v1 RGBA)
        self.plane = res * res * self.bpt
        self.index = {}                        # word -> v3 entry (kind, uniform, comp_len, offset)
        self.rec_index = {}                    # word -> record ordinal (v1/v2)
        self.rec_size = 0
        if ver == 3:
            raw = self._f.read(count * 20)
            for i in range(count):
                e = raw[i * 20:(i + 1) * 20]
                word, kind = struct.unpack_from("<HB", e)
                uniform = e[4:8]
                comp_len, offset = struct.unpack_from("<IQ", e, 8)
                self.index[word] = (kind, uniform, comp_len, offset)
        elif ver in (1, 2):
            self.rec_size = 2 + self.plane * 2
            for i in range(count):
                self._f.seek(14 + i * self.rec_size)
                (word,) = struct.unpack("<H", self._f.read(2))
                self.rec_index[word] = i
        else:
            raise ValueError(f"{path}: unsupported control version {ver}")

    def close(self):
        self._f.close()

    def __enter__(self):
        return self

    def __exit__(self, *exc):
        self.close()

    def record_kind(self, word):
        if self.version == 3:
            e = self.index.get(word)
            return e[0] if e else None
        return "fixed" if word in self.rec_index else None

    def read_planes(self, word):
        """(idx_plane, wt_plane) fully expanded, or None if the block has no record. Independent
        re-implementation of ReadControlPlanes -- v3 uniform expands to constant, zlib inflates."""
        if self.version == 3:
            e = self.index.get(word)
            if e is None:
                return None
            kind, uniform, comp_len, offset = e
            if kind == 0:
                idx = (bytes(uniform[0:2]) * (self.res * self.res))
                wt = (bytes(uniform[2:4]) * (self.res * self.res))
                return bytearray(idx), bytearray(wt)
            if kind != 1 or comp_len == 0:
                return None
            self._f.seek(offset)
            raw = zlib.decompress(self._f.read(comp_len))
            if len(raw) != self.plane * 2:
                raise ValueError(f"0x{word:04X}: inflated {len(raw)} bytes, want {self.plane * 2}")
            return bytearray(raw[:self.plane]), bytearray(raw[self.plane:])
        # v1/v2 fixed-stride
        rec = self.rec_index.get(word)
        if rec is None:
            return None
        self._f.seek(14 + rec * self.rec_size + 2)
        idx = self._f.read(self.plane)
        wt = self._f.read(self.plane)
        return bytearray(idx), bytearray(wt)


def build_padded_control(blob, word):
    """Independently re-derive SpawnTerrainGenerated's padded (res+2)^2 control plane with 1-texel
    gutters copied from the 8 neighbours (missing neighbour -> this block's own edge). Returns
    (padded_idx, padded_wt, M) or None. Row-major, row = AC +y, col = AC +x -- matching the runtime."""
    center = blob.read_planes(word)
    if center is None:
        return None
    n = blob.res
    bpt = blob.bpt
    m = n + 2
    c_idx, c_wt = center
    p_idx = bytearray(m * m * bpt)
    p_wt = bytearray(m * m * bpt)

    def get(src, sx, sy):
        o = (sy * n + sx) * bpt
        return src[o:o + bpt]

    def put(dst, dx, dy, val):
        o = (dy * m + dx) * bpt
        dst[o:o + bpt] = val

    # Center -> interior [1..n]
    for row in range(n):
        so = row * n * bpt
        do = ((row + 1) * m + 1) * bpt
        p_idx[do:do + n * bpt] = c_idx[so:so + n * bpt]
        p_wt[do:do + n * bpt] = c_wt[so:so + n * bpt]

    lb_x, lb_y = (word >> 8) & 0xFF, word & 0xFF
    for dy in (-1, 0, 1):
        for dx in (-1, 0, 1):
            if dx == 0 and dy == 0:
                continue
            nb_x, nb_y = lb_x + dx, lb_y + dy
            nb = None
            if 0 <= nb_x <= 255 and 0 <= nb_y <= 255:
                nb = blob.read_planes((nb_x << 8) | nb_y)
            have = nb is not None
            s_idx, s_wt = nb if have else (c_idx, c_wt)
            dst_x0 = 0 if dx < 0 else (m - 1 if dx > 0 else 1)
            dst_y0 = 0 if dy < 0 else (m - 1 if dy > 0 else 1)
            src_ex = (n - 1 if dx < 0 else 0) if have else (0 if dx < 0 else n - 1)
            src_ey = (n - 1 if dy < 0 else 0) if have else (0 if dy < 0 else n - 1)
            if dx != 0 and dy != 0:
                put(p_idx, dst_x0, dst_y0, get(s_idx, src_ex, src_ey))
                put(p_wt, dst_x0, dst_y0, get(s_wt, src_ex, src_ey))
            elif dy == 0:
                for row in range(n):
                    put(p_idx, dst_x0, row + 1, get(s_idx, src_ex, row))
                    put(p_wt, dst_x0, row + 1, get(s_wt, src_ex, row))
            else:
                for col in range(n):
                    put(p_idx, col + 1, dst_y0, get(s_idx, col, src_ey))
                    put(p_wt, col + 1, dst_y0, get(s_wt, col, src_ey))
    return p_idx, p_wt, m


def uniform_island(blob, word):
    """Mirror SpawnTerrainGenerated's `bUniformIsland` test: a v3 kind-0 block ALL of whose in-bounds
    neighbours are kind-0 with identical uniform bytes. When true the runtime skips the padded gutter
    and uploads a 1x1 clamped control texture (padded=False), so the control UV params differ. A
    world-border neighbour (out of [0,255]) is ignored (clamp is fine there), matching the runtime."""
    if blob.version != 3:
        return False
    e = blob.index.get(word)
    if e is None or e[0] != 0:
        return False
    lb_x, lb_y = (word >> 8) & 0xFF, word & 0xFF
    for dy in (-1, 0, 1):
        for dx in (-1, 0, 1):
            if dx == 0 and dy == 0:
                continue
            nx, ny = lb_x + dx, lb_y + dy
            if nx < 0 or nx > 255 or ny < 0 or ny > 255:
                continue
            n = blob.index.get((nx << 8) | ny)
            # A neighbour that is in-bounds by the <=255 test but has NO control record (absent, e.g.
            # coord 255 in a 0..254 grid) does NOT disqualify -- the runtime's check is guarded on
            # `N != nullptr`, so a null neighbour leaves bUniformIsland set. Only a PRESENT neighbour
            # that is non-uniform or has different bytes breaks the island.
            if n is None:
                continue
            if n[0] != 0 or n[1] != e[1]:
                return False
    return True


def control_uv_params(word, res, padded):
    """ControlScale / ControlOffset / ControlTexel exactly as SpawnTerrainGenerated sets them.
    Returns dict of 3 (x,y) tuples. `padded` True for the gutter path, False for the 1x1 uniform fast
    path (block spans [0,1])."""
    lb_x, lb_y = (word >> 8) & 0xFF, word & 0xFF
    block_cm = AC_LANDBLOCK_METERS * AC_TO_UE
    k = (res / (res + 2)) if padded else 1.0
    b = (1.0 / (res + 2)) if padded else 0.0
    tex = (res + 2) if padded else 1
    return {
        "control_scale": (k / block_cm, -k / block_cm),
        "control_offset": (-lb_x * k + b, -lb_y * k + b),
        "control_texel": (1.0 / tex, 1.0 / tex),
    }
