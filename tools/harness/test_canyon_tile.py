import json
from pathlib import Path
import tempfile
import unittest
import zlib

import numpy as np

from tools.biome import canyon_tile


class CanyonTileTests(unittest.TestCase):
    def test_seek_block_preserves_fields_and_plate_seed(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            field = np.arange(128 * 128 * 4, dtype=np.uint8).reshape(128, 128, 4)
            plants = {kind: [] for kind in canyon_tile.PLANTS}
            plants["olive"] = [[10.5, 20.25, 1.25, 90., 2]]
            scenery = dict(canyon_plants=plants, chip_patches=[], grass=[],
                           wash_gravel=dict(stones=[], grass=[]),
                           plates=[[12., 20., 1., .5, .125, 16., 987654321]])
            rows = np.frombuffer(json.dumps(scenery).encode(), dtype=np.uint8)
            for name in ("217d", "1f7c"):
                np.savez(root / name, paint=field, banks=field, weight=field[:, :, 0], scenery=rows)
            output = root / "canyon.accn"
            identity = bytes(range(32))
            canyon_tile.write_chunk(output, root.glob("*.npz"), identity)
            self.assertTrue(canyon_tile.current(output, identity))
            self.assertFalse(canyon_tile.current(output, bytes(32)))
            with output.open("rb") as source:
                source.seek(canyon_tile.HEADER.size + canyon_tile.ENTRY.size)
                word, start, stored, raw = canyon_tile.ENTRY.unpack(source.read(canyon_tile.ENTRY.size))
                self.assertEqual(word, 0x217d)
                source.seek(start)
                block = zlib.decompress(source.read(stored))
            self.assertEqual(len(block), raw)
            self.assertEqual(block[:field.nbytes], field.tobytes())
            at = 128 * 128 * 9
            self.assertEqual(canyon_tile.COUNT.unpack_from(block, at + 4), (1,))
            self.assertEqual(canyon_tile.PLANT.unpack_from(block, at + 8), tuple(plants["olive"][0]))
            self.assertEqual(canyon_tile.PLATE.unpack_from(block, len(block) - canyon_tile.PLATE.size),
                             tuple(scenery["plates"][0]))
            with output.open("rb+") as stream:
                stream.truncate(output.stat().st_size - 1)
            self.assertFalse(canyon_tile.current(output, identity))
