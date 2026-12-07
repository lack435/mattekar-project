"""Behavior checks for the promoted store's fitted architecture."""
import math
from pathlib import Path
import runpy
import unittest
from tools.harness.optional_inputs import requires_authored_art


SOURCE = Path(__file__).resolve().parents[2]/'ue/SourceArt/Mattekar/Rendition/Holtburg'


@requires_authored_art
class GeneralStorePolishTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.recipe = runpy.run_path(str(SOURCE/'GeneralStore/polish.py'))
        cls.parts = cls.recipe['build'](SOURCE/'Tavern',SOURCE/'Town')

    def test_joined_rail_profiles(self):
        def ring(name,beam,end):
            vertices = self.parts[name]['vertices']
            return {tuple(round(v,5) for v in vertices[beam*48+i])
                    for i in range(end*8,end*8+8)}
        for left,right in (
            (('upper_wing',10,1),('upper_cross',9,0)),
            (('upper_wing',11,0),('upper_cross',0,0)),
            (('upper_cross',9,1),('upper_cross',18,0)),
            (('upper_cross',0,1),('upper_cross',18,1)),
            (('upper_wing',12,1),('upper_cross',10,0)),
            (('upper_wing',13,0),('upper_cross',1,0)),
            (('upper_cross',10,1),('upper_cross',19,0)),
            (('upper_cross',1,1),('upper_cross',19,1))):
            with self.subTest(left=left,right=right):
                self.assertEqual(ring(*left),ring(*right))

    def test_hearth_clearance_preserves_remaining_beams(self):
        base = runpy.run_path(str(SOURCE/'GeneralStore/interior.py'))['framing'](SOURCE/'Tavern')['ceiling_main']
        retained = [i for i in range(len(base['vertices'])) if i//48 not in (3,6)]
        result = self.parts['ceiling_main']
        for key in ('vertices','uvs','colors'):
            self.assertEqual(result[key][:len(retained)],[base[key][i] for i in retained])
        self.assertTrue(all(result['vertices'][i][2]>57 for i in range(len(retained),len(result['vertices']))))

    def test_counter_fits_wall_and_has_smooth_soffit(self):
        place = self.recipe['place']
        self.assertEqual(place((0,59,0))[1],739)
        lower = self.recipe['lower']
        slopes = [(lower(x+4.375)-lower(x))/4.375 for x in (-210,0,205.625)]
        self.assertGreater(slopes[0],.5)
        self.assertLess(slopes[2],-.5)
        self.assertLess(abs(slopes[1]),.01)

    def test_changed_meshes_have_valid_faces_and_uvs(self):
        for name in ('timber','surround','upper_cross','upper_wing','ceiling_main',
                     'ceiling_wing_south','ceiling_wing_north'):
            data = self.parts[name]
            self.assertEqual(len(data['vertices']),len(data['uvs']))
            self.assertTrue(all(math.isfinite(v) for p in data['vertices']+data['uvs'] for v in p))
            for i in range(0,len(data['triangles']),3):
                a,b,c = [data['vertices'][j] for j in data['triangles'][i:i+3]]
                u = [b[j]-a[j] for j in range(3)]
                v = [c[j]-a[j] for j in range(3)]
                area = sum(x*x for x in (u[1]*v[2]-u[2]*v[1],u[2]*v[0]-u[0]*v[2],u[0]*v[1]-u[1]*v[0]))
                self.assertGreater(area,1e-10,(name,i//3))


if __name__=='__main__':
    unittest.main()
