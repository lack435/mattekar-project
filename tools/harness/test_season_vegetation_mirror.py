"""Mirror check (#8578): the primitive-data slots the game writes for seasons and banners and the materials read.

The game names each slot in ue/Plugins/.../Public/AcPrimitiveDataSlots.h; the editor scripts that build the
materials keep their own copy of the index (seasonal_vegetation_material.py, import_water_lilies.py). This parses
both sides and compares them, so one cannot move without the other.
"""
from pathlib import Path
import re
import unittest

REPO = Path(__file__).resolve().parents[2]
HEADER = REPO / "ue" / "Plugins" / "AcBridge" / "Source" / "AcBridge" / "Public" / "AcPrimitiveDataSlots.h"
TOOLS = REPO / "ue" / "Tools"
# (header constant, script, script constant)
PAIRS = (
    ("AutumnCrown", "seasonal_vegetation_material.py", "AUTUMN_CROWN_INDEX"),
    ("SpringPalette", "seasonal_vegetation_material.py", "SPRING_PALETTE_INDEX"),
    ("WaterLilyAutumn", "import_water_lilies.py", "AUTUMN_INDEX"),
    ("SeasonVanishAllowed", "seasonal_vegetation_material.py", "VANISH_PERMISSION_INDEX"),
    ("SeasonVanishAllowed", "import_water_lilies.py", "VANISH_PERMISSION_INDEX"),
    ("WinterAffinity", "winter_cap_graph.py", "AFFINITY_DATA_INDEX"),
    ("WinterCapSkyFill", "winter_cap_graph.py", "SKY_FILL_DATA_INDEX"),
    ("WallSide", "hanging_cloth_motion.py", "WALL_SIDE_DATA"),
    ("OutdoorSkyShare", "outdoor_sky_share.py", "SKY_SHARE_DATA"),
)


def _value(text: str, pattern: str) -> int | None:
    match = re.search(pattern, text, re.MULTILINE)
    return int(match.group(1)) if match else None


class SeasonVegetationMirrorTests(unittest.TestCase):
    def test_streamer_and_materials_share_the_slots(self):
        header = HEADER.read_text(encoding="utf-8")
        for constant, script, name in PAIRS:
            with self.subTest(slot=constant):
                game = _value(header, r"inline constexpr int32 " + constant + r"\s*=\s*(\d+)\s*;")
                tool = _value((TOOLS / script).read_text(encoding="utf-8"), r"^" + name + r"\s*=\s*(\d+)\s*(?:#.*)?$")
                self.assertIsNotNone(game, constant)
                self.assertIsNotNone(tool, name)
                self.assertEqual(game, tool)


if __name__ == "__main__":
    unittest.main()
