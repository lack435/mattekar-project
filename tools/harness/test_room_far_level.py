"""How far a room's far level may be reduced: what rays from inside it meet (#7320)."""
import importlib.util
from pathlib import Path
import unittest
from unittest import mock

SPEC = importlib.util.spec_from_file_location(
    'tested_room_far_level', Path(__file__).resolve().parents[2] / 'ue' / 'Tools' / 'room_far_level.py')
room_far_level = importlib.util.module_from_spec(SPEC)
with mock.patch.dict('sys.modules', unreal=mock.MagicMock(), section_preserving_lods=mock.MagicMock()):
    SPEC.loader.exec_module(room_far_level)

EXACT = dict(holes=0., blocked=0., moved=0., finish=0., sunk=0.)
ROOM = [(300., 0)] * 900 + [(300., 1)] * 100 + [None] * 200


class RoomFarLevelTests(unittest.TestCase):
    def test_the_same_level_has_no_errors(self):
        self.assertEqual(dict(room_far_level.errors(ROOM, ROOM), sunk=0.), EXACT)

    def test_a_blocked_doorway_does_not_fit(self):
        found = dict(room_far_level.errors(ROOM, ROOM[:1000] + [(500., 0)] * 60 + [None] * 140), sunk=0.)
        self.assertEqual(found, dict(EXACT, blocked=5.))
        self.assertFalse(room_far_level.fits(found, EXACT))

    def test_missing_floor_tiles_do_not_fit(self):
        found = room_far_level.errors(ROOM, [None] * 40 + ROOM[40:])
        self.assertEqual(found, dict(holes=4., blocked=0., moved=0., finish=0.))
        self.assertFalse(room_far_level.fits(dict(found, sunk=0.), EXACT))

    def test_a_few_flattened_battens_fit_and_many_do_not(self):
        few = room_far_level.errors(ROOM, ROOM[:900] + [(301., 0)] * 30 + ROOM[930:])
        many = room_far_level.errors(ROOM, ROOM[:900] + [(301., 0)] * 100 + ROOM[1000:])
        self.assertEqual((few['finish'], many['finish']), (3., 10.))
        self.assertTrue(room_far_level.fits(dict(few, sunk=0.), EXACT))
        self.assertFalse(room_far_level.fits(dict(many, sunk=0.), EXACT))

    def test_a_level_may_be_as_wrong_as_the_authored_one_it_replaces(self):
        self.assertTrue(room_far_level.fits(dict(EXACT, finish=6.), dict(EXACT, finish=6.)))
        self.assertFalse(room_far_level.fits(dict(EXACT, finish=6.), dict(EXACT, finish=5.)))

    def test_floor_that_sinks_or_goes_missing_counts(self):
        floor = [(200., 0)] * 90 + [None] * 10
        self.assertEqual(room_far_level.sunk(floor, [(201., 0)] * 45 + [(190., 0)] * 45 + [None] * 10), 0.)
        self.assertEqual(room_far_level.sunk(floor, [(203., 0)] * 9 + [None] * 9 + floor[18:]), 20.)

    def picked(self, triangles, levels, authored, floors=None):
        """share() on a room whose reductions have these triangles, ray hits and floor hits (ROOM by default)."""
        built, files = [], []
        asset = mock.Mock(get_num_triangles=lambda level: triangles[built[-1]] if built[-1] < 1 else authored)
        build = lambda mesh, wanted: built.append(wanted[1][0]) or [1., wanted[1][0]]
        hits = lambda mesh, level, cast: (floors or {} if cast == 'floor' else levels).get(
            built[-1] if level else None, ROOM)
        editor = mock.Mock(import_lod=lambda mesh, level, file: files.append(file) or level)
        with mock.patch.object(room_far_level.section_preserving_lods, 'build', build), \
                mock.patch.object(room_far_level.unreal, 'get_editor_subsystem', return_value=editor), \
                mock.patch.object(room_far_level, 'hits', hits), \
                mock.patch.object(room_far_level, 'rays', return_value='room'), \
                mock.patch.object(room_far_level, 'floor_rays', return_value='floor'):
            found = room_far_level.share(asset, 'far.fbx')
        self.assertEqual(files, ['far.fbx'])
        return found

    def test_the_smallest_share_that_fits_is_used(self):
        triangles = {share: share * 10000 for share in room_far_level.SHARES}
        holed, sunken = [None] * 40 + ROOM[40:], [(310., 0)] * 100 + ROOM[100:]
        self.assertEqual(self.picked(triangles, {.15: holed}, 9000, {.2: sunken}), .25)

    def test_the_authored_level_stays_when_a_fitting_one_saves_little(self):
        triangles = {share: share * 10000 for share in room_far_level.SHARES}
        self.assertEqual(self.picked(triangles, {}, 4000), .15)
        self.assertIsNone(self.picked(triangles, {.15: [None] * 40 + ROOM[40:]}, 4000))


if __name__ == '__main__':
    unittest.main()
