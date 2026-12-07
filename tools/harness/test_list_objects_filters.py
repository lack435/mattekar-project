import unittest
from unittest import mock

from stack import ac_readers


def _object(object_id, setup_id, weenie_class_id, cell=0xDA550014):
    return {"id": object_id, "setup_id": setup_id, "weenie_class_id": weenie_class_id, "cell": cell,
            "flag_names": ["creature", "visible"]}


class ListObjectsFilterTests(unittest.TestCase):
    def setUp(self):
        objects = [_object(1, 0x020007DD, 192), _object(2, 0x020007DD, 21), _object(3, 0x02000197, 192),
                   _object(4, 0x020007DD, 192, cell=0)]
        state = mock.Mock()
        state.snapshot.return_value = ({"object_count": len(objects), "frame_index": 7}, objects)
        patcher = mock.patch.object(ac_readers, "STATE", state)
        patcher.start()
        self.addCleanup(patcher.stop)

    def ids(self, **kwargs):
        return [o["id"] for o in ac_readers.list_objects_logic(**kwargs)["objects"]]

    def test_setup_keeps_a_creatures_instances_and_corpses(self):
        self.assertEqual(self.ids(setup_id="0x020007DD"), [1, 2])
        self.assertEqual(self.ids(setup_id=0x020007DD, placed_only=False), [1, 2, 4])

    def test_weenie_class_and_setup_combine(self):
        self.assertEqual(self.ids(weenie_class_id="192"), [1, 3])
        self.assertEqual(self.ids(setup_id="0x020007DD", weenie_class_id=21), [2])

    def test_a_malformed_filter_is_an_error_not_everything(self):
        self.assertEqual(self.ids(setup_id="033556445"), [1, 2])   # decimal, even with a leading zero
        for bad in ("drudge", True, 33556445.0, "0b101", "0o12", "0x"):
            with self.subTest(bad=bad):
                self.assertIn("error", ac_readers.list_objects_logic(setup_id=bad))


if __name__ == "__main__":
    unittest.main()
