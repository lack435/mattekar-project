"""Exercise the Obsidian nightly's page encoding and atomic cache refresh."""
from io import BytesIO
from pathlib import Path
import re
import struct
from tempfile import TemporaryDirectory
import unittest
from unittest.mock import patch

from PIL import Image

from tools.biome import obsidian_tier as tier


REPO = Path(__file__).resolve().parents[2]
PLAINS = REPO / "ue/SourceArt/Mattekar/Rendition/WorldArt/ObsidianPlains"


class ObsidianTierTests(unittest.TestCase):
    def test_landblock_local_instances_and_exact_surface_channels(self):
        surface = Image.new("RGBA", (1024, 1024), (19, 37, 93, 129))
        pieces = [(3, 193.5, 385.25, 95., -90., -3., 5., .5, .75)]
        data = tier.encode(surface, {0x0102, 0x0101}, pieces)
        size, = struct.unpack_from("<I", data)
        with Image.open(BytesIO(data[4:4+size])) as decoded:
            self.assertEqual(decoded.getpixel((800, 810)), (19, 37, 93, 129))
        self.assertEqual(struct.unpack_from("<5H", data, 4+size), (2, 0x0101, 0x0102, 0x0102, 1))
        self.assertEqual(tier.PIECE.unpack(data[14+size:]), (3, 300, 250, 9500., 49152, -48, 80, 2048, 3072))

    def test_refresh_skips_current_recovers_corruption_and_keeps_last_good(self):
        with TemporaryDirectory() as name, patch.object(tier, "bake", return_value=b"first bake") as bake:
            root = Path(name)
            sites = root / "landmarks.json"
            sites.write_text("{}", encoding="ascii")
            self.enterContext(patch.object(tier, "SITES", sites))
            terrain = root / "terrain_world.bin"
            terrain.write_bytes(b"terrain")
            (root / "biome_scenery_footprints_v1.acbf").write_bytes(b"scenery")
            target = root / "stage/plains.acob"
            tier.refresh(root, target)
            original = target.read_bytes()
            tier.refresh(root, target)
            bake.assert_called_once()
            target.write_bytes(original[:-1])
            tier.refresh(root, target)
            self.assertEqual(target.read_bytes(), original)
            terrain.write_bytes(b"changed terrain")
            self.assertFalse(tier.current(target, tier.source_identity(root)))
            bake.side_effect = ValueError("incomplete footprints")
            with self.assertRaisesRegex(ValueError, "incomplete footprints"):
                tier.refresh(root, target)
            self.assertEqual(target.read_bytes(), original)

    @unittest.skipUnless(PLAINS.is_dir(), "the public export has no authored sources; the full checkout job runs this")
    def test_quiet_ground_uses_the_shaders_rim_circle(self):
        # Mirror check: IsObsidianRimBlock keeps the volcanic ground whole wherever the shader's rim circle reaches.
        shader = (PLAINS / "regional_exposures.hlsl").read_text(encoding="ascii")
        code = (REPO / "ue/Plugins/AcBridge/Source/AcBridge/Private/AcWorldStreamerVolcanicGround.cpp").read_text(encoding="ascii")
        number = r"\s*(-?[\d.]+)\s*"
        rim = re.search(rf"rimArea\s*=\s*1\.?\s*-\s*smoothstep\({number},{number},\s*distance\(meters,\s*float2\({number},{number}\)", shader)
        self.assertIsNotNone(rim)
        _, outer, east, north = map(float, rim.groups())
        block_test = {name: float(re.search(rf"constexpr double {name} = ([\d.]+);", code).group(1))
                      for name in ("RimEast", "RimSouth", "RimRadius")}
        self.assertEqual(block_test, {"RimEast": east, "RimSouth": -north, "RimRadius": outer})
