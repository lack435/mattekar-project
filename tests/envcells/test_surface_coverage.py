"""Envcell surface-MIC coverage conformance (asset-gated; self-skips without an export).

Guards the dungeon-tileset-variant regression: envcell shape meshes bake only each shape's CANONICAL
representative surface per slot, but every cell carries its own Surfaces list (its tileset variant) and
the runtime retextures per cell to cell.Surfaces[i] via the shared MIC /Game/.../surface_0x{id}. A
variant surface referenced only in a cell's Surfaces list (never baked into a mesh) gets no shared MIC
unless datpipe emits it into the harvest carrier envcell_surfaces.gltf -- and a missing MIC makes the
runtime fall back to the baked CANONICAL texture (wrong tileset; e.g. a grey floor rendered as red).

This asserts the INVARIANT that makes the fix hold: EVERY surface id any cell references (from the
ACEC v4/v5 bin, landblock_envcells.bin) is defined in the harvest carrier envcell_surfaces.gltf. If it
regresses (datpipe stops collecting a surface, or the carrier isn't emitted), dungeons mistexture --
so this fails loudly instead. Point at a staged export with AC_ENVCELL_OUT.

Run: python -B -m unittest discover -s tests/envcells -p 'test_*.py'  (skips without an export).
"""

import json
import os
import struct
import unittest

OUT = os.environ.get("AC_ENVCELL_OUT",
                     os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "datpipe", "out"))
BIN = os.path.join(OUT, "landblock_envcells.bin")
CARRIER = os.path.join(OUT, "envcell_surfaces.gltf")

_LEGACY_PLACEMENT_BYTES = 4 + 3 * 4 + 4 * 4 + 4  # ModelId + pos(3f) + rot(4f) + scale.


def _bin_surface_ids(path):
    """Every distinct surface id across all cells in an ACEC v4/v5 bin.
    Header: 'ACEC' + version u32 + blockCount u32 + blockCount x {word u16, cellCount u32, offset u64,
    hasBuildings u8}. Each cell: cellIdx u16, shapeKey u32, pos 3f, rot 4f, staticCount u16,
    visibleCount u16, seenOutside u8, statics x recordBytes, visible x u16, surfaceCount u16,
    surfaces x u32. ACEC v5 prepends a stable placement id to each v4 static record."""
    with open(path, "rb") as f:
        buf = f.read()
    assert buf[:4] == b"ACEC", f"bad magic {buf[:4]!r}"
    ver, block_count = struct.unpack_from("<II", buf, 4)
    assert ver in (4, 5), f"unexpected ACEC version {ver}"
    placement_bytes = _LEGACY_PLACEMENT_BYTES + (4 if ver >= 5 else 0)
    p = 12
    offsets = []
    for _ in range(block_count):
        cell_count = struct.unpack_from("<I", buf, p + 2)[0]   # after word u16
        off = struct.unpack_from("<Q", buf, p + 6)[0]          # after word u16 + cellCount u32
        offsets.append((cell_count, off))
        p += 2 + 4 + 8 + 1                                      # + hasBuildings u8
    ids = set()
    for cell_count, off in offsets:
        q = off
        for _ in range(cell_count):
            q += 2 + 4 + 12 + 16                       # cellIdx, shapeKey, pos, rot
            static_count = struct.unpack_from("<H", buf, q)[0]
            visible_count = struct.unpack_from("<H", buf, q + 2)[0]
            q += 4 + 1                                 # staticCount, visibleCount, seenOutside u8
            q += static_count * placement_bytes
            q += visible_count * 2
            surf_count = struct.unpack_from("<H", buf, q)[0]
            q += 2
            for _s in range(surf_count):
                ids.add(struct.unpack_from("<I", buf, q)[0])
                q += 4
    return ids


@unittest.skipUnless(os.path.exists(BIN) and os.path.exists(CARRIER),
                     f"no envcell export at {OUT} (need landblock_envcells.bin + envcell_surfaces.gltf)")
class SurfaceCoverageTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.bin_ids = _bin_surface_ids(BIN)
        with open(CARRIER) as f:
            mats = [m.get("name", "") for m in json.load(f).get("materials", [])]
        cls.carrier_ids = {int(n[len("surface_0x"):], 16) for n in mats if n.startswith("surface_0x")}

    def test_carrier_covers_every_cell_surface(self):
        self.assertGreater(len(self.bin_ids), 0, "no surfaces parsed from the ACEC bin")
        missing = sorted(self.bin_ids - self.carrier_ids)
        self.assertEqual(
            missing, [],
            f"{len(missing)} envcell surface(s) referenced by cells are absent from the harvest carrier "
            f"envcell_surfaces.gltf -> they'd have no shared MIC and mistexture: "
            + ", ".join(f"0x{s:08X}" for s in missing[:12]) + (" ..." if len(missing) > 12 else ""))

    def test_carrier_surfaces_are_wellformed(self):
        # Every carrier surface is a real 0x08 surface id (harvest names them surface_0x{id:X8}).
        for s in self.carrier_ids:
            self.assertEqual(s >> 24, 0x08, f"carrier surface 0x{s:08X} is not a 0x08 surface id")


if __name__ == "__main__":
    unittest.main()
