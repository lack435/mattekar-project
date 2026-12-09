"""Minimal Asheron's Call DAT reader -- the INDEPENDENT source of truth for terrain conformance.

This deliberately does NOT go through datpipe's DAT reader: the conformance suite must derive its
expected terrain records from a path that is independent of the code under test (the datpipe export
AND the UE runtime), so a shared bug cannot make a broken export "pass". We parse the retail cell DAT's
B-tree directly and unpack CellLandblock records (per-vertex height indices + terrain type/road words).

DAT on-disk format (little-endian), verified empirically against client_cell_1.dat:
  * A 0x140-byte preamble, then DatDatabaseHeader at offset 0x140:
      uint32 magic (0x5442), blockSize, fileSize, dataSet, dataSubset,
      freeHead, freeTail, freeCount, btree (root directory-node offset), ...
  * The file is a chain of fixed `blockSize` blocks; the first 4 bytes of every block are the
    offset of the NEXT block (0 = end), leaving (blockSize-4) payload bytes. A logical object
    (a directory node or a file) is the concatenation of its block chain's payloads.
  * A directory node's logical buffer is: uint32 branches[0x3E] (62 child-node offsets),
    uint32 entryCount, then entryCount DatFile entries of 6 uint32 each
    (bitFlags, objectId, fileOffset, fileSize, date, iteration). branches[0]==0 marks a leaf.

CellLandblock (cell-DAT file id = (landblockWord<<16)|0xFFFF):
  uint32 Id, uint32 HasObjects, ushort Terrain[81], byte Height[81]   (81 = 9x9 vertex grid).
Terrain word bits: 0-1 road, 2-6 type (see TerrainBaker.BuildPcode). Height is a byte index into the
region LandHeightTable (256 floats -> world Z metres). Column-major: index = x*9 + y.
"""
import os
import struct

HEADER_OFFSET = 0x140
DAT_MAGIC = 0x5442
BRANCHES = 0x3E          # 62 child pointers per directory node
DIR_ENTRY_SIZE = 24      # 6 * uint32
VERTEX_DIM = 9
VERTS = VERTEX_DIM * VERTEX_DIM  # 81


class DatFile:
    """The AC cell DAT (or any AC dat) as a flat objectId -> (offset, size) map plus block reader."""

    def __init__(self, path):
        self.path = path
        self._f = open(path, "rb")
        self._f.seek(HEADER_OFFSET)
        hdr = struct.unpack("<9I", self._f.read(36))
        (self.magic, self.block_size, self.file_size, self.data_set,
         self.data_subset, self.free_head, self.free_tail, self.free_count,
         self.btree) = hdr
        if self.magic != DAT_MAGIC:
            raise ValueError(f"{path}: bad DAT magic 0x{self.magic:04X} (expected 0x{DAT_MAGIC:04X})")
        actual = os.path.getsize(path)
        if self.file_size != actual:
            raise ValueError(f"{path}: header fileSize {self.file_size} != actual {actual}")
        self.entries = {}          # objectId -> (fileOffset, fileSize)
        self._read_directory(self.btree)

    def close(self):
        self._f.close()

    def __enter__(self):
        return self

    def __exit__(self, *exc):
        self.close()

    def _read_object(self, start_offset, length):
        """Concatenate a block chain's payloads: each block is block_size bytes; the first 4 are the
        next-block offset, the rest is payload. Read until `length` payload bytes are gathered."""
        out = bytearray()
        payload = self.block_size - 4
        pos = start_offset
        remaining = length
        while remaining > 0 and pos != 0:
            self._f.seek(pos)
            block = self._f.read(self.block_size)
            if len(block) < 4:
                break
            nxt = struct.unpack_from("<I", block, 0)[0]
            take = min(remaining, payload)
            out += block[4:4 + take]
            remaining -= take
            pos = nxt
        return bytes(out)

    def _read_directory(self, node_offset):
        # Max directory-node logical size: 62 branches + count + up to 61 entries.
        dir_bytes = BRANCHES * 4 + 4 + (BRANCHES - 1) * DIR_ENTRY_SIZE
        buf = self._read_object(node_offset, dir_bytes)
        branches = struct.unpack_from(f"<{BRANCHES}I", buf, 0)
        entry_count = struct.unpack_from("<I", buf, BRANCHES * 4)[0]
        base = BRANCHES * 4 + 4
        for i in range(entry_count):
            off = base + i * DIR_ENTRY_SIZE
            _flags, obj_id, f_off, f_size = struct.unpack_from("<4I", buf, off)
            self.entries[obj_id] = (f_off, f_size)
        # branches[0]==0 marks a leaf; otherwise recurse the entry_count+1 used child pointers.
        # Some DAT tools write a leaf's child slots as 0xCDCDCDCD (MSVC debug fill) instead of zero
        # (#7538); retail only searches the tree, so a slot outside the file is a miss: skip it.
        if branches[0] != 0:
            for i in range(entry_count + 1):
                if branches[i] and branches[i] + 4 <= self.file_size:
                    self._read_directory(branches[i])

    def read_file(self, object_id):
        rec = self.entries.get(object_id)
        if rec is None:
            return None
        off, size = rec
        return self._read_object(off, size)


class CellLandblock:
    """Unpacked CellLandblock: the 9x9 per-vertex height indices and terrain type/road words."""

    __slots__ = ("word", "has_objects", "terrain", "height")

    def __init__(self, word, has_objects, terrain, height):
        self.word = word
        self.has_objects = has_objects
        self.terrain = terrain      # list[int] length 81 (ushort)
        self.height = height        # list[int] length 81 (byte)

    @staticmethod
    def file_id(word):
        return ((word & 0xFFFF) << 16) | 0xFFFF

    @classmethod
    def unpack(cls, word, data):
        if data is None or len(data) < 8 + VERTS * 2 + VERTS:
            raise ValueError(f"0x{word:04X}: CellLandblock too short ({0 if data is None else len(data)} bytes)")
        _id, has_objects = struct.unpack_from("<II", data, 0)
        terrain = list(struct.unpack_from(f"<{VERTS}H", data, 8))
        height = list(struct.unpack_from(f"<{VERTS}B", data, 8 + VERTS * 2))
        return cls(word, has_objects == 1, terrain, height)


def load_landblock(dat, word):
    """Read + unpack one landblock (0xXXYY word) from an open DatFile. None if absent."""
    raw = dat.read_file(CellLandblock.file_id(word))
    if raw is None:
        return None
    return CellLandblock.unpack(word, raw)


def all_landblock_words(dat):
    """Every landblock word (0xXXYY) that has a CellLandblock (fileId low16 == 0xFFFF), sorted --
    the exact set + order datpipe's TerrainWorld.Export iterates."""
    words = sorted((oid >> 16) for oid in dat.entries if (oid & 0xFFFF) == 0xFFFF)
    return words
