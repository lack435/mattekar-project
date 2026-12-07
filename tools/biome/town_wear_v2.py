"""ACBW v2 town wear codec (ADR 0030 section 15). All payloads are validated before any block
is exposed.

v2 is the world-wide Base tier format (issue #2620): the header binds the world inputs the
producer read (world source, building apertures, town index, footprints, terrain cut,
terrain control, water masks) and the directory names its own landblocks, so no reader
needs a separate scope list.
"""

from dataclasses import dataclass
import hashlib
import math
from pathlib import Path
import struct
import zlib

MAGIC = b'ACBW'
VERSION = 2
SIDE = 256
TEXEL_CM = 75
PIXELS = SIDE * SIDE
ZERO = bytes(PIXELS)
HEADER = struct.Struct('<4sIHHIIIB3s')
ENTRY = struct.Struct('<HBBIIQ')
WORLD_INPUTS = ('source', 'apertures', 'index', 'footprints', 'cut', 'control', 'water')
STATUS_NAMES = ('complete', 'missing-terrain-cut', 'failed-footprint', 'missing-town-input', 'producer-error')
MAX_BYTES = 128 * 1024 * 1024
MAX_BLOCKS = 255 * 255
_FIXED_END = HEADER.size + len(WORLD_INPUTS) * 32


def valid_word(word):
    return type(word) is int and 0 <= word <= 0xFEFE and (word & 255) <= 254


def _fixed_codes():
    """RFC 1951 fixed literal/length codes, bit-reversed for LSB-first packing."""
    codes = []
    for symbol in range(288):
        start, length, first = ((0x30, 8, 0) if symbol < 144 else (0x190, 9, 144) if symbol < 256
                                else (0, 7, 256) if symbol < 280 else (0xC0, 8, 280))
        code = start + symbol - first
        codes.append((int(f'{code:0{length}b}'[::-1], 2), length))
    return tuple(codes)


FIXED_CODES = _fixed_codes()
LENGTH_BASE = (3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31, 35, 43, 51, 59,
               67, 83, 99, 115, 131, 163, 195, 227, 258)
LENGTH_EXTRA = (0,) * 8 + (1,) * 4 + (2,) * 4 + (3,) * 4 + (4,) * 4 + (5,) * 4 + (0,)


def deflate(raw):
    """The canonical ACBW payload stream: one fixed-Huffman block of literals and distance-1 runs.

    zlib.compress output depends on the deflate library the interpreter links (CPython 3.14 on
    Windows links zlib-ng), and the artifact hash is a content identity, so the producer
    writes its own stream (#1693). Any inflate reads it; nothing requires this exact encoding."""
    out = bytearray()
    acc = count = 0

    def put(value, bits):
        nonlocal acc, count
        acc |= value << count
        count += bits
        while count >= 8:
            out.append(acc & 255)
            acc >>= 8
            count -= 8

    put(1, 1)  # BFINAL
    put(1, 2)  # BTYPE 01, fixed Huffman
    index = 0
    while index < len(raw):
        value = raw[index]
        put(*FIXED_CODES[value])
        index += 1
        while True:
            run = 0
            while index + run < len(raw) and raw[index + run] == value and run < 258:
                run += 1
            if run < 3:  # shorter repeats go out as literals on the next iterations
                break
            slot = max(i for i, base in enumerate(LENGTH_BASE) if base <= run)
            put(*FIXED_CODES[257 + slot])
            put(run - LENGTH_BASE[slot], LENGTH_EXTRA[slot])
            put(0, 5)  # distance code 0 = distance 1; 00000 reads the same either bit order
            index += run
    put(*FIXED_CODES[256])
    if count:
        out.append(acc & 255)
    # CMF 0x78 (deflate, 32 KiB window), FLG 0x01 (fastest; 0x7801 % 31 == 0), Adler-32 trailer.
    return b'\x78\x01' + bytes(out) + struct.pack('>I', zlib.adler32(raw))


def quantize(values):
    if len(values) != PIXELS or any(not math.isfinite(v) for v in values):
        raise ValueError('wear must contain exactly 65536 finite values')
    return bytes(math.floor(max(0, min(1, value)) * 255 + .5) for value in values)


@dataclass(frozen=True)
class Block:
    status: int = 0
    pixels: bytes = ZERO


@dataclass(frozen=True)
class Artifact:
    world_hashes: tuple
    producer_revision: int
    recipe_revision: int
    road_threshold_q8: int
    blocks: dict

    def sample(self, word, x, y):
        """The material's four bilinear taps, in block-local cm; outside is zero."""
        if not (math.isfinite(x) and math.isfinite(y) and 0 <= x < 19200 and 0 <= y < 19200):
            return 0.0
        block = self.blocks.get(word)
        if block is None or block.status:
            return 0.0

        def tap(px, py):
            gx, gy = px / TEXEL_CM - .5, py / TEXEL_CM - .5
            ix, iy = math.floor(gx), math.floor(gy)
            fx, fy = gx - ix, gy - iy
            return sum(block.pixels[ty * SIDE + tx] * wx * wy / 255
                       for tx, wx in ((ix, 1 - fx), (ix + 1, fx))
                       for ty, wy in ((iy, 1 - fy), (iy + 1, fy))
                       if 0 <= tx < SIDE and 0 <= ty < SIDE)

        return sum(tap(x + dx, y + dy) for dx in (-TEXEL_CM / 2, TEXEL_CM / 2)
                   for dy in (-TEXEL_CM / 2, TEXEL_CM / 2)) / 4


def encode(blocks, world_hashes, *, road_threshold_q8, producer_revision=1, recipe_revision=1):
    """Produce canonical directory order, uniform-zero entries, and contiguous payloads."""
    if not blocks or len(blocks) > MAX_BLOCKS or any(not valid_word(word) for word in blocks):
        raise ValueError('ACBW requires valid landblock words')
    if not 1 <= road_threshold_q8 <= 255 or not (1 <= producer_revision < 2**32
                                               and 1 <= recipe_revision < 2**32):
        raise ValueError('ACBW recipe parameters are invalid')
    if len(world_hashes) != len(WORLD_INPUTS) or any(
            type(digest) is not bytes or len(digest) != 32 for digest in world_hashes):
        raise ValueError('ACBW world identities must be 32-byte SHA-256 values')
    header = HEADER.pack(MAGIC, VERSION, SIDE, TEXEL_CM, len(blocks), producer_revision,
                         recipe_revision, road_threshold_q8, bytes(3)) + b''.join(world_hashes)
    cursor = len(header) + 32 + len(blocks) * ENTRY.size
    entries, payloads = [], []
    inflated_bytes = 0
    for word, block in sorted(blocks.items()):
        if type(block.status) is not int or block.status not in range(len(STATUS_NAMES)):
            raise ValueError('ACBW block status is invalid')
        if type(block.pixels) is not bytes or len(block.pixels) != PIXELS:
            raise ValueError('ACBW block length is invalid')
        nonzero = any(block.pixels)
        if block.status and nonzero:
            raise ValueError('ACBW failed blocks must be zero')
        if nonzero:
            inflated_bytes += PIXELS
            if inflated_bytes > MAX_BYTES:
                raise ValueError('ACBW inflated data exceeds size limit')
            compressed = deflate(block.pixels)
            entries.append(ENTRY.pack(word, 1, block.status, len(compressed), PIXELS, cursor))
            payloads.append(compressed)
            cursor += len(compressed)
        else:
            entries.append(ENTRY.pack(word, 0, block.status, 0, 0, 0))
    payload = b''.join(entries + payloads)
    result = header + hashlib.sha256(payload).digest() + payload
    if len(result) > MAX_BYTES:
        raise ValueError('ACBW exceeds size limit')
    return result


def parse(data, *, expected_words=None, expected_world_hashes=None):
    """Reject the complete artifact on malformed bytes or stale expected identities."""
    if not _FIXED_END + 32 <= len(data) <= MAX_BYTES:
        raise ValueError('ACBW header is truncated or file exceeds size limit')
    magic, version, side, texel, count, producer, recipe, road, reserved = HEADER.unpack_from(data)
    if ((magic, version, side, texel, reserved) != (MAGIC, VERSION, SIDE, TEXEL_CM, bytes(3))
            or not producer or not recipe or not road or not 1 <= count <= MAX_BLOCKS):
        raise ValueError('ACBW header is invalid')
    world = tuple(data[i:i + 32] for i in range(HEADER.size, _FIXED_END, 32))
    directory = _FIXED_END + 32
    cursor = directory + count * ENTRY.size
    if cursor > len(data):
        raise ValueError('ACBW directory is truncated')
    if expected_world_hashes is not None and tuple(expected_world_hashes) != world:
        raise ValueError('ACBW world inputs are stale')
    if hashlib.sha256(data[directory:]).digest() != data[_FIXED_END:directory]:
        raise ValueError('ACBW payload hash mismatch')
    blocks = {}
    inflated_bytes = 0
    previous = -1
    for index in range(count):
        word, kind, status, comp, raw, offset = ENTRY.unpack_from(data, directory + index * ENTRY.size)
        if (not valid_word(word) or word <= previous or kind not in (0, 1)
                or status not in range(len(STATUS_NAMES))):
            raise ValueError('ACBW directory word, kind, or status is invalid')
        previous = word
        pixels = ZERO
        if kind == 0:
            if comp or raw or offset:
                raise ValueError('ACBW uniform-zero span must be zero')
        else:
            inflated_bytes += PIXELS
            if inflated_bytes > MAX_BYTES:
                raise ValueError('ACBW inflated data exceeds size limit')
            if status or not comp or raw != PIXELS or offset != cursor or offset + comp > len(data):
                raise ValueError('ACBW payload span is invalid')
            decoder = zlib.decompressobj()
            try:
                pixels = decoder.decompress(data[offset:offset + comp], PIXELS + 1)
            except zlib.error as error:
                raise ValueError('ACBW invalid zlib stream') from error
            if (len(pixels) != PIXELS or not decoder.eof or decoder.unused_data
                    or decoder.unconsumed_tail):
                raise ValueError('ACBW inflated length or framing is invalid')
            cursor += comp
        blocks[word] = Block(status, pixels)
    if cursor != len(data):
        raise ValueError('ACBW trailing bytes')
    if expected_words is not None and set(expected_words) != set(blocks):
        raise ValueError('ACBW landblocks differ from the expected scope')
    return Artifact(world, producer, recipe, road, blocks)


def read(path, **kwargs):
    path = Path(path)
    if path.stat().st_size > MAX_BYTES:
        raise ValueError('ACBW exceeds size limit')
    return parse(path.read_bytes(), **kwargs)
