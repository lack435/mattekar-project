"""Synthetic, NON-RETAIL terrain fixtures for portable (hosted-CI) conformance tests.

Hosted CI has no retail DATs, so the portable tests build tiny hand-authored ACTW/ACTC blobs and 9x9
height grids here. These exercise the exact format parsers + geometry/control math without any
copyrighted data. The retail known-area manifest is used only on an asset-equipped runner.
"""
import struct
import zlib

VERTEX_DIM = 9
VERTS = VERTEX_DIM * VERTEX_DIM


def synth_heights(lb_x, lb_y, seed=0):
    """A deterministic 9x9 height-index grid (column-major: index = x*9 + y) for one landblock. Edge
    rows are a pure function of the shared world-vertex coordinate so ADJACENT synthetic blocks share
    their boundary row (a real seam), just like retail CellLandblock data."""
    h = [0] * VERTS
    for x in range(VERTEX_DIM):
        for y in range(VERTEX_DIM):
            gx = lb_x * 8 + x        # global vertex coord (shared at block boundaries)
            gy = lb_y * 8 + y
            v = (gx * 3 + gy * 5 + seed * 7) % 40 + (gx * gy) % 11
            h[x * VERTEX_DIM + y] = v % 256
    return h


def synth_terrain(lb_x, lb_y, road=False):
    """9x9 terrain words: type in bits 2-6, road in bits 0-1. `road` puts a road strip down x=const."""
    t = [0] * VERTS
    for x in range(VERTEX_DIM):
        for y in range(VERTEX_DIM):
            typ = 1 + ((lb_x + x) % 3)          # a couple of types
            word = (typ & 0x1F) << 2
            if road and x == 4:
                word |= 0x1                      # road bit
            t[x * VERTEX_DIM + y] = word
    return t


def build_actw(blocks, table=None):
    """Build a terrain_world.bin (ACTW v1) from {word: (height[81], terrain[81])}, sorted by word.
    `table` defaults to a 256-entry ramp. Returns bytes."""
    if table is None:
        table = [float(i) * 2.0 for i in range(256)]
    words = sorted(blocks)
    out = bytearray()
    out += b"ACTW"
    out += struct.pack("<I", 1)              # version
    out += struct.pack("<H", VERTEX_DIM)
    out += struct.pack("<f", 24.0)
    out += struct.pack("<I", len(words))
    out += struct.pack("<I", len(table))
    out += struct.pack(f"<{len(table)}f", *table)
    for w in words:
        h, t = blocks[w]
        out += struct.pack("<BB", (w >> 8) & 0xFF, w & 0xFF)
        out += struct.pack("<81B", *h)
        out += struct.pack("<81H", *t)
    return bytes(out), table


def build_actc_v3(blocks, res):
    """Build a terrain_control.bin (ACTC v3) from {word: (idx_plane, wt_plane)} bytes. A block whose
    idx+wt planes are each constant is written as a kind-0 uniform record; otherwise kind-1 zlib.
    Returns bytes. Row-major planes, res*res*2 bytes each (RG)."""
    words = sorted(blocks)
    header = b"ACTC" + struct.pack("<IHI", 3, res, len(words))
    index = bytearray(len(words) * 20)
    payload = bytearray()
    payload_base = len(header) + len(index)
    plane = res * res * 2
    for i, w in enumerate(words):
        idx, wt = blocks[w]
        assert len(idx) == plane and len(wt) == plane
        e = i * 20
        index[e] = w & 0xFF
        index[e + 1] = (w >> 8) & 0xFF
        if _const2(idx) and _const2(wt):
            index[e + 2] = 0
            index[e + 4] = idx[0]; index[e + 5] = idx[1]
            index[e + 6] = wt[0]; index[e + 7] = wt[1]
        else:
            offset = payload_base + len(payload)
            comp = zlib.compress(bytes(idx) + bytes(wt), 9)
            payload += comp
            index[e + 2] = 1
            struct.pack_into("<I", index, e + 8, len(comp))
            struct.pack_into("<Q", index, e + 12, offset)
    return bytes(header) + bytes(index) + bytes(payload)


def _const2(plane):
    r, g = plane[0], plane[1]
    for i in range(2, len(plane), 2):
        if plane[i] != r or plane[i + 1] != g:
            return False
    return True


def synth_control_planes(word, res, uniform=False):
    """Deterministic idx/wt RG planes for one block. uniform=True -> constant planes (kind-0)."""
    idx = bytearray(res * res * 2)
    wt = bytearray(res * res * 2)
    lb_x, lb_y = (word >> 8) & 0xFF, word & 0xFF
    for py in range(res):
        for px in range(res):
            o = (py * res + px) * 2
            if uniform:
                idx[o] = 1; idx[o + 1] = 1
                wt[o] = 0; wt[o + 1] = 0
            else:
                idx[o] = 1 + ((px + lb_x) % 3)
                idx[o + 1] = 1 + ((py + lb_y) % 3)
                wt[o] = (px * 7) % 256
                wt[o + 1] = (py * 5) % 256
    return bytes(idx), bytes(wt)
