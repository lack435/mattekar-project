import json
import math
from pathlib import Path
import re
from types import SimpleNamespace
import unittest
from unittest.mock import patch

from tools.biome import corner_accents_v1 as corner
from tools.biome import production_v1 as p


class ForestAccentStreamTests(unittest.TestCase):
    """The forest-accent colonies the world kit kit/temperate-forest-accent plants where a region
    asks (ADR 0049 P4; the kit's placement is covered by test_biome_ground_cover_compositions_v1)."""

    def test_the_stream_is_seeded_per_block_and_colonies_keep_their_shape(self):
        signatures = set()
        for word in (0xADAC, 0xAEAD, 0x4040):
            rows = tuple(corner.macro_stream(word))
            self.assertEqual(rows, tuple(corner.macro_stream(word)))
            self.assertGreater(len(rows), 100)
            self.assertEqual(len({r[0] for r in rows}), len(rows))
            self.assertTrue(all(0 <= r[2] < 19200 and 0 <= r[3] < 19200 for r in rows))
            self.assertTrue(all(r[0] < 65536 for r in rows))
            signatures.add(tuple(r[2:] for r in rows))
            colonies = {}
            for ordinal, species, x, y in rows:
                colonies.setdefault(ordinal // 16, []).append((species, x, y))
            for members in colonies.values():
                self.assertEqual(len({species for species, _x, _y in members}), 1)
                species = members[0][0]
                if species == 2:
                    self.assertLessEqual(len(members), 9)
                elif species in (0, 1, 3):
                    self.assertEqual(len(members), 1)
                else:
                    self.assertLessEqual(len(members), 5)
        self.assertEqual(len(signatures), 3)

    def test_patch_field_is_continuous_across_block_boundaries(self):
        for species in range(len(corner.SPECIES)):
            self.assertAlmostEqual(corner._patch_weight(0xADAD, 19200, 9000, species),
                                   corner._patch_weight(0xAEAD, 0, 9000, species))
            self.assertAlmostEqual(corner._patch_weight(0xADAD, 9000, 19200, species),
                                   corner._patch_weight(0xADAE, 9000, 0, species))

    def test_habitat_rules_require_shelter_or_moist_ground(self):
        control = SimpleNamespace(resolution=128)
        with patch.object(p, "_position_height", return_value=1000), \
                patch.object(p, "_temperate_control_sample", return_value=(1, 1, 0, 0)):
            admit = lambda species, mask=0: corner._macro_habitat_admitted(
                species, object(), 0xADAD, 9600, 9600, control, mask)
            self.assertTrue(admit(4))  # Yarrow can occupy open ground.
            self.assertFalse(admit(7))  # Ginseng needs a shelter proxy.
            self.assertTrue(admit(7, 1 << (64*128+69)))
            self.assertFalse(admit(5))  # Flat dry ground is not comfrey habitat.
            with patch.object(p, "_temperate_control_sample", return_value=(16, 16, 0, 0)):
                self.assertTrue(admit(5))
            with patch.object(p, "_position_height", side_effect=lambda b,x,y:
                              1000 if (x,y) == (9600,9600) else 1100):
                self.assertTrue(admit(5))

    def test_grass_openings_are_wobbled_discs_per_species(self):
        fern, mushrooms = (4096, 0, 9600, 9600), (4096 + 2 * 4096, 2, 4000, 4000)
        clearings = (fern, mushrooms)
        self.assertTrue(corner.in_clearing(9600, 9600, clearings))
        self.assertTrue(corner.in_clearing(4000 + 200, 4000, clearings))  # mushrooms open wider
        self.assertFalse(corner.in_clearing(9600 + 260, 9600, clearings))
        self.assertFalse(corner.in_clearing(15000, 15000, clearings))


class ForestAccentAssetTests(unittest.TestCase):
    def test_promoted_geometry_fits_the_placement_envelopes(self):
        # The placer spaces each species by corner.RADII_CM: a mesh wider than its radius overlaps
        # its neighbours, so a changed radius or a re-promoted mesh must still agree.
        root = Path(__file__).resolve().parents[2] / "ue/SourceArt/Mattekar/Rendition/Biome/R2B/CornerAccents"
        for index, (key, radius) in enumerate(zip(corner.SPECIES, corner.RADII_CM)):
            name = key.split("/")[1]
            directory = root if index < 4 else root.parent / "SpellBotanicals"
            if name == "forest-tall-fern":
                # Authored World Art since #4234; ue/Tools/import_forest_tall_fern.py checks its
                # footprint against this radius when it imports the payload.
                continue
            vertices = json.loads((directory / f"{name}.mesh.json").read_text())["vertices"]
            for x,y,z in vertices:
                actual = math.hypot(x,y) if corner.upright(index) else math.sqrt(x*x+y*y+z*z)
                self.assertLessEqual(actual * 100, radius)

    def test_dat_exports_cover_the_same_preview_centers_as_the_producer(self):
        source = (Path(__file__).resolve().parents[2] /
                  "datpipe/BiomeProductionSource.cs").read_text(encoding="utf-8")
        centers = source.split("CenterWords = new uint[]",1)[1].split(".ToArray();",1)[0]
        words = {int(token,16) for token in re.findall(r"0x[0-9A-F]+",centers.split("}",1)[0])}
        ranges = re.findall(r"Enumerable.Range\((0x[0-9A-F]+), (\d+)\)",centers)
        (x,nx),(y,ny) = [(int(start,16),int(count)) for start,count in ranges]
        words.update((bx<<8)|by for bx in range(x,x+nx) for by in range(y,y+ny))
        self.assertEqual(tuple(sorted(words)),p.PROOF_CENTERS)


if __name__ == "__main__":
    unittest.main()
