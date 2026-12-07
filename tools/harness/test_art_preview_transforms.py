"""Preview copies follow source motion without invalidating stationary HISM trees."""
import importlib.util
from pathlib import Path
import sys
from types import ModuleType, SimpleNamespace
import unittest
from unittest.mock import Mock, patch


ROOT = Path(__file__).resolve().parents[2]


class Pose:
    def __init__(self, position=0, rotation=0, scale=1):
        self.values = position, rotation, scale

    def is_near_equal(self, other):
        return all(abs(a - b) <= 0.0001 for a, b in zip(self.values, other.values))


class PreviewTransformTests(unittest.TestCase):
    def setUp(self):
        unreal = ModuleType("unreal")
        pedestal = ModuleType("preview_holtburg_pedestal")
        pedestal.valid = lambda obj: True
        spec = importlib.util.spec_from_file_location(
            "preview_transform_test_session", ROOT / "ue/Tools/art_preview_session.py")
        self.module = importlib.util.module_from_spec(spec)
        with patch.dict(sys.modules, unreal=unreal, preview_holtburg_pedestal=pedestal):
            with patch.object(sys, "path", list(sys.path)):
                spec.loader.exec_module(self.module)
        self.world = object()
        self.source = Mock()
        self.source.get_owner.return_value = SimpleNamespace(hidden=False)
        self.source.get_num_materials.return_value = 0
        self.source.get_collision_enabled.return_value = "native"
        self.frame = Pose(position=5)
        self.source.get_world_transform.side_effect = lambda: self.frame
        self.properties = {"visible": True, "hidden_in_game": False}
        self.source.get_editor_property.side_effect = self.properties.__getitem__
        self.source.set_hidden_in_game.side_effect = lambda value, _: self.properties.update(hidden_in_game=value)
        self.selected, self.remainder = Mock(), Mock()
        self.poses = [Pose(), Pose(position=10), Pose(position=20)]
        self.session = self.module.Session.__new__(self.module.Session)
        self.session.config = {}
        self.session.active_world = self.world
        self.session.state = "settling"
        self.session.baseline = False
        self.session.settle_frames = 0
        self.session.ticking = False
        self.session.weather_wrappers = {}
        self.session.camera = "none"
        self.session.restore = Mock()
        self.session.status = Mock(return_value={})
        self.pair = {"source": self.source, "mesh": "mesh", "visible": True,
                     "last_hidden": False, "hidden": False, "count": 3,
                     "materials": [], "collision": "native", "rig": False,
                     "placements": list(self.poses), "selected": [2], "frame": Pose(position=5),
                     "clones": [(self.selected, [2]), (self.remainder, [0, 1])]}
        self.session.pairs = [self.pair]
        self.sync = Mock()
        patches = patch.multiple(self.module, world=lambda: self.world,
                                 drawn_mesh=lambda _: "mesh", transforms=lambda _: list(self.poses),
                                 sync_primitive_data=self.sync)
        patches.start()
        self.addCleanup(patches.stop)

    def tick(self):
        self.session.tick(0)
        self.session.restore.assert_not_called()

    def test_stationary_copies_leave_initial_tree_build_alone(self):
        for _ in range(10):
            self.poses = [Pose(), Pose(position=10), Pose(position=20)]
            self.tick()
        self.selected.update_instance_transform.assert_not_called()
        self.remainder.update_instance_transform.assert_not_called()
        self.assertEqual(self.sync.call_count, 20)
        self.assertEqual(self.session.state, "ready")

    def test_motion_rebase_rotation_and_scale_follow_original_indices(self):
        for pose in (Pose(position=20000), Pose(position=20000, rotation=90),
                     Pose(position=20000, rotation=90, scale=2)):
            with self.subTest(pose=pose.values):
                self.selected.reset_mock()
                self.remainder.reset_mock()
                self.poses[2] = pose
                self.tick()
                self.selected.update_instance_transform.assert_called_once_with(0, pose, True, True, True)
                self.remainder.update_instance_transform.assert_not_called()
                self.tick()
                self.selected.update_instance_transform.assert_called_once()
        pose = Pose(position=-19000)
        self.poses[1] = pose
        self.tick()
        self.remainder.update_instance_transform.assert_called_once_with(1, pose, True, True, True)

    def test_slow_motion_accumulates_against_last_written_pose(self):
        for step in range(1, 4):
            self.poses[2] = Pose(position=20, rotation=step * 0.00004)
            self.tick()
            if step < 3:
                self.selected.update_instance_transform.assert_not_called()
        pose = self.poses[2]
        self.selected.update_instance_transform.assert_called_once_with(0, pose, True, True, True)
        self.assertIs(self.pair["placements"][2], pose)
        self.poses[2] = Pose(position=20, rotation=0.00016)
        self.tick()
        self.selected.update_instance_transform.assert_called_once()

    def test_a_moved_source_moves_the_copy_frame_before_its_placements(self):
        # A copy shades in its source's Local space (#4535), so it must follow the source's frame.
        calls = []
        for copy in (self.selected, self.remainder):
            copy.set_world_transform.side_effect = lambda *args, copy=copy: calls.append((copy, "frame"))
            copy.update_instance_transform.side_effect = lambda *args, copy=copy: calls.append((copy, "instance"))
        self.frame = Pose(position=900)
        self.poses = [Pose(position=900), Pose(position=910), Pose(position=920)]
        self.tick()
        self.selected.set_world_transform.assert_called_once_with(self.frame, False, True)
        self.remainder.set_world_transform.assert_called_once_with(self.frame, False, True)
        self.assertEqual(calls, [(self.selected, "frame"), (self.selected, "instance"),
                                 (self.remainder, "frame"), (self.remainder, "instance"), (self.remainder, "instance")])
        self.assertIs(self.pair["frame"], self.frame)
        calls.clear()
        self.tick()
        self.assertEqual(calls, [])

    def test_rig_parts_keep_bone_motion_and_live_primitive_data(self):
        self.pair["rig"] = True
        self.poses[2] = Pose(position=500)
        self.tick()
        self.selected.update_instance_transform.assert_not_called()
        self.remainder.update_instance_transform.assert_not_called()
        self.assertEqual(self.sync.call_count, 2)


if __name__ == "__main__":
    unittest.main()
