import math
from types import SimpleNamespace
import unittest
from unittest.mock import patch

from tools.biome import volcanic_outcrops as outcrops


class VolcanicOutcropTests(unittest.TestCase):
    def test_triangle_height_and_normal(self):
        word = 0xB9F1
        heights = [1000+x*600+y*1200 for x in range(9) for y in range(9)]
        blocks = {word: SimpleNamespace(word=word, heights_cm=heights)}
        for split in (False, True):
            for x, y in ((300, 900), (1200, 600), (1900, 2100)):
                with patch('tools.biome.production_v1._terrain_split', return_value=split):
                    height, nz = outcrops.terrain_sample(blocks,0xB9*19200+x,-(0xF1*19200+y))
                self.assertAlmostEqual(height,1000+x*.25+y*.5)
                self.assertAlmostEqual(nz,1/math.sqrt(1+.25**2+.5**2))

    def test_missing_terrain_fails(self):
        with self.assertRaisesRegex(ValueError,'missing'):
            outcrops.terrain_sample({},3550412,-4648429)

    def test_lips_bounded_and_skirt_buried(self):
        bounds=(-100,100,-100,100,-8,30)
        for ledge, peak in ((0,28),(1,22),(2,22)):
            for x in range(-100,101,10):
                for y in range(-100,101,10):
                    for z in (-8,-2,10,30):
                        shaped,gap=outcrops.shape_vertex((x,y,z),bounds,ledge)
                        self.assertLessEqual(gap,peak)
                        self.assertGreaterEqual(gap,-8)
                        self.assertLessEqual(abs(shaped[0]),abs(x)+1e-6)
                        self.assertLessEqual(abs(shaped[1]),abs(y)+1e-6)
                        if z == -8:
                            self.assertEqual(gap,-8)
            _,central=outcrops.shape_vertex((0,0,30),bounds,ledge)
            self.assertGreater(central,peak*.9)

    def test_replaces_local_plates_and_preserves_distant_ones(self):
        row=outcrops.LEDGES[0]
        nearby=dict(position=row['position'],asset='shelf')
        distant=dict(position=[0,0,0],asset='shelf')
        blocks={((r['position'][0]//19200)<<8)|(-r['position'][1]//19200):None
                for r in outcrops.LEDGES}
        result=outcrops.replace_samples([nearby,distant],blocks)
        self.assertNotIn(nearby,result)
        self.assertIn(distant,result)
        self.assertEqual(sum(r['asset'].startswith('outcrop-') for r in result),24)
        self.assertEqual(outcrops.replace_samples([nearby],{}),[nearby])


if __name__ == '__main__':
    unittest.main()
