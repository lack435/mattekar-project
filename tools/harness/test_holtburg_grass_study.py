import unittest
from unittest.mock import patch

from tools.biome import holtburg_grass_study as study
from tools.biome import production_v1 as p
from tools.biome.holtburg_common import density


class HoltburgGroundAdmissionTests(unittest.TestCase):
    """The admission test and road field Holtburg's props and town wear still use."""

    def test_common_field_has_connected_growth_and_open_ground(self):
        samples = [(x, y) for x in range(5500, 12000, 50)
                   for y in range(15000, 18000, 50)]
        values = [density(x, y) for x, y in samples]
        self.assertTrue(all(0 <= value <= 1 for value in values))
        self.assertGreater(sum(value < .2 for value in values), len(values)*.1)
        self.assertGreater(sum(value > .8 for value in values), len(values)*.1)
        # Neighbouring roots should belong to the same mat, rather than white noise.
        delta = sum(abs(density(x+20, y)-value)
                    for (x, y), value in zip(samples, values))/len(values)
        self.assertLess(delta, .1)

    @staticmethod
    def control(terrain=3, road=0):
        entry = p.TerrainControlEntry(0, bytes((terrain, terrain, 0, road)), 0, 0)
        return p.TerrainControl(b'', 128, {study.WORD: entry}, bytes(32))

    def test_open_grass_is_admitted(self):
        self.assertTrue(study.admitted(self.control(), 0, 9000, 17000, 70))

    def test_roads_water_and_block_edge_are_excluded(self):
        self.assertFalse(study.admitted(self.control(road=6), 0, 9000, 17000, 70))
        self.assertFalse(study.admitted(self.control(terrain=16), 0, 9000, 17000, 70))
        self.assertFalse(study.admitted(self.control(), 0, 19190, 17000, 70))

    def test_footprint_cannot_reach_occupied_neighbor(self):
        x, y = 8990, 17000
        occupied = 1 << ((y//150)*128 + (x+70)//150)
        self.assertFalse(study.admitted(self.control(), occupied, x, y, 70))

    def test_partial_diagonal_cell_overlap_is_excluded(self):
        # The circle just clips this corner between the eight compass samples.
        occupied = 1 << (114*128 + 60)
        self.assertFalse(study.admitted(self.control(), occupied, 8965, 17038, 72))

    def test_hillside_admits_rock_but_keeps_roads_water_and_scenery_out(self):
        self.assertTrue(study.admitted(self.control(terrain=14), 0, 9000, 7000, 105, hillside=True))
        for terrain, road in ((16, 0), (14, 6)):
            self.assertFalse(study.admitted(self.control(terrain, road), 0, 9000, 7000, 105, hillside=True))
        occupied = 1 << ((7000//150)*128 + 60)
        self.assertFalse(study.admitted(self.control(14), occupied, 8990, 7000, 105, hillside=True))

    def test_diagonal_road_transition_is_continuous_and_keeps_center_clear(self):
        def diagonal(control, word, x, y):
            return 3,3,0,255 if x+y >= 120 else 0
        with patch.object(p, '_temperate_control_sample', side_effect=diagonal):
            values = [study.road_coverage(None,8800+i,9000) for i in range(300)]
            self.assertTrue(all(a <= b for a,b in zip(values,values[1:])))
            self.assertLess(max(b-a for a,b in zip(values,values[1:])),.01)
            self.assertFalse(study.admitted(None,0,9300,9000,30,blended_road=True))
            occupied = 1 << (60*128+58)
            self.assertFalse(study.admitted(None,occupied,8770,9050,40,blended_road=True))


if __name__ == '__main__':
    unittest.main()
