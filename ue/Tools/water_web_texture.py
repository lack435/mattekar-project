"""Periodic liquid sheet for the creature water material. Runs in the editor's stock Python."""
import math
import random
import struct
import zlib


SIZE = 512


def _cells(rng, width, height):
    """Jittered sites on a torus. Keep the nearest two distances for the web."""
    sites = [[(rng.uniform(0.07, 0.93), rng.uniform(0.07, 0.93)) for _ in range(width)]
             for _ in range(height)]

    def distances(u, v):
        x, y = u * width, v * height
        i, j = math.floor(x), math.floor(y)
        first = second = 10.0
        for row in range(j - 1, j + 2):
            line = sites[row % height]
            for col in range(i - 1, i + 2):
                ox, oy = line[col % width]
                dx, dy = col + ox - x, row + oy - y
                d = dx * dx + dy * dy
                if d < first:
                    first, second = d, first
                elif d < second:
                    second = d
        return math.sqrt(first), math.sqrt(second)

    return distances


def _fields():
    rng = random.Random(202607)
    pools = _cells(rng, 9, 6)
    bubbles = _cells(rng, 34, 29)
    mist = _cells(rng, 87, 74)
    water, froth = [], []
    for y in range(SIZE):
        for x in range(SIZE):
            u, v = (x + 0.5) / SIZE, (y + 0.5) / SIZE
            a, b = u * math.tau, v * math.tau
            # Periodic domain warp bends and pinches the webs without a seam at the tile edge.
            s = u + 0.036 * math.sin(2*b + math.sin(3*a + b)) + 0.009 * math.sin(7*a - 5*b)
            t = v + 0.047 * math.sin(3*a + 2*b) + 0.013 * math.sin(5*a + 7*b)
            near, far = pools(s, t)
            small, other = bubbles(s, t)
            bead, _ = mist(s, t)
            ridge = math.exp(-4.2 * (far - near))
            cluster = 0.5 + 0.5 * math.sin(4*a - b + 2.1 * math.sin(3*b + 2*a))
            water.append(0.29 + 0.62 * ridge - 0.32 * near + 0.19 * cluster + 0.12 * (other - small))
            froth.append(0.32 * ridge + 0.28 * cluster + 0.34 * math.exp(-16 * small * small)
                         + 0.50 * math.exp(-22 * bead * bead))
    return water, froth


def _chunk(name, data):
    return struct.pack('>I', len(data)) + name + data + struct.pack('>I', zlib.crc32(name + data))


def water_web_png():
    """Linear RGBA. R is the thinning film, G is clustered foam, BA are signed slopes."""
    water, froth = _fields()
    pixels = bytearray()
    for y in range(SIZE):
        pixels.append(0)  # PNG filter
        for x in range(SIZE):
            i = y * SIZE + x
            dx = water[y * SIZE + (x + 1) % SIZE] - water[y * SIZE + (x - 1) % SIZE]
            dy = water[((y + 1) % SIZE) * SIZE + x] - water[(y - 1) * SIZE + x]
            # Keep alpha nonzero so PNG import never fills transparent RGB from neighbours.
            for value in (water[i], froth[i], 0.5 + 1.65 * dx, 0.5 + 1.65 * dy):
                pixels.append(max(1, min(255, round(255 * value))))
    header = struct.pack('>2I5B', SIZE, SIZE, 8, 6, 0, 0, 0)
    return (b'\x89PNG\r\n\x1a\n' + _chunk(b'IHDR', header) + _chunk(b'IDAT', zlib.compress(pixels))
            + _chunk(b'IEND', b''))
