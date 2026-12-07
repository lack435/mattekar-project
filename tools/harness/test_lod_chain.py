"""The LOD chain rule: which authored or reduced levels an importer keeps (#4995)."""
import importlib.util
from pathlib import Path
import unittest

SPEC = importlib.util.spec_from_file_location(
    'tested_lod_chain', Path(__file__).resolve().parents[2] / 'ue' / 'Tools' / 'lod_chain.py')
lod_chain = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(lod_chain)


class LodChainTests(unittest.TestCase):
    def test_an_lod2_that_barely_reduces_lod1_is_left_out(self):
        # The Sho scribe exterior: LOD2 keeps 86% of LOD1.
        self.assertEqual(lod_chain.kept_levels([384672, 269036, 230704, 210000]), [0, 1, 3])
        # The shared fortifications' large-mesh reduction ratios.
        self.assertEqual(lod_chain.kept_levels([1., .75, .60, .50]), [0, 1, 3])

    def test_an_lod2_that_reduces_lod1_enough_stays(self):
        self.assertEqual(lod_chain.kept_levels([1000, 600, 360, 200]), [0, 1, 2, 3])
        self.assertEqual(lod_chain.kept_levels([1000, 600, 300, 100]), [0, 1, 2, 3])

    def test_an_importer_can_also_leave_out_a_weak_lod3(self):
        # The Gharu'ndim F38 exterior: LOD3 keeps 71% of LOD2.
        self.assertEqual(lod_chain.kept_levels([622640, 314510, 181314, 128623], drop_weak_lod2=False,
                                               drop_weak_lod3=True), [0, 1, 2])
        # A room cell whose LOD3 is its LOD2.
        self.assertEqual(lod_chain.kept_levels([37038, 21812, 21808, 21808], drop_weak_lod2=False,
                                               drop_weak_lod3=True), [0, 1, 2])
        self.assertEqual(lod_chain.kept_levels([135975, 67988, 27194, 10878], drop_weak_lod2=False,
                                               drop_weak_lod3=True), [0, 1, 2, 3])
        # The Sho default keeps LOD3 however weak.
        self.assertEqual(lod_chain.kept_levels([384672, 269036, 230704, 210000]), [0, 1, 3])

    def test_a_room_can_also_leave_out_a_weak_lod1(self):
        # Sho room cells (#5005): LOD1 keeps 76% of LOD0, so LOD2 is measured against LOD0.
        self.assertEqual(lod_chain.kept_levels([31446, 24026, 18666, 15956], drop_weak_lod1=True), [0, 2, 3])
        self.assertEqual(lod_chain.kept_levels([296, 220, 212, 212], drop_weak_lod1=True), [0, 3])
        self.assertEqual(lod_chain.kept_levels([1172, 684, 388, 224], drop_weak_lod1=True), [0, 1, 2, 3])
        # Without the flag the same room keeps LOD1 and leaves out its LOD2.
        self.assertEqual(lod_chain.kept_levels([31446, 24026, 18666, 15956]), [0, 1, 3])

    def test_a_band_that_barely_draws_is_narrow(self):
        self.assertTrue(lod_chain.narrow_band(.24, .20))
        self.assertFalse(lod_chain.narrow_band(.24, .05))
        self.assertFalse(lod_chain.narrow_band(.24, 0.))

    def test_chains_other_than_four_levels_are_kept_whole(self):
        self.assertEqual(lod_chain.kept_levels([1., .65, .35]), [0, 1, 2])
        self.assertEqual(lod_chain.kept_levels([1.]), [0])


if __name__ == '__main__':
    unittest.main()
