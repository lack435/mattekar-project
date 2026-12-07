"""PIE mesh hot-patch (#4528): saved-kit audition refusals, the Tomb accept flow, and
the PIE-restart review state machine, with the editor stubbed."""
import hashlib
import importlib.util
import json
from pathlib import Path
import sys
import tempfile
from types import ModuleType, SimpleNamespace
import unittest
from unittest.mock import Mock, patch


ROOT = Path(__file__).resolve().parents[2]
TOOLS = ROOT / "ue" / "Tools"


def load(name, filename, stubs):
    spec = importlib.util.spec_from_file_location(name, TOOLS / filename)
    module = importlib.util.module_from_spec(spec)
    with patch.dict(sys.modules, stubs), patch.object(sys, "path", list(sys.path)):
        spec.loader.exec_module(module)
    return module


def level(vertices, indices):
    return {"positions": [float(i % 7) for i in range(3 * vertices)], "normals": [0, 0, 127] * vertices,
            "colors": [255] * (4 * vertices), "uvs": [0.0] * (2 * vertices), "indices": list(indices)}


def preview_stub():
    stub = ModuleType("art_preview_session")
    stub.Session = type("Session", (), {})
    stub.STATE = "_preview_state"
    return stub


class SavedKitAuditionTests(unittest.TestCase):
    def setUp(self):
        self.unreal = ModuleType("unreal")
        self.module = load("saved_kit_audition_test", "saved_kit_audition.py",
                           {"unreal": self.unreal, "art_preview_session": preview_stub()})

    def test_every_bad_candidate_is_named_before_anything_binds(self):
        saved = SimpleNamespace(get_material=lambda slot: "finish")
        self.unreal.load_asset = lambda path: None if path.endswith("SM_missing") else saved

        def refuse(*_args, **_kwargs):
            raise RuntimeError("Preview mesh refused: an unsaved mesh: vertex 0 has a zero or non-finite normal")

        self.unreal.AcHoltburgPreviewLibrary = SimpleNamespace(create_prop_mesh=refuse)
        self.unreal.Vector = self.unreal.LinearColor = self.unreal.Vector2D = lambda *values: values
        self.unreal.AcPreviewVertexColorEncoding = SimpleNamespace(AUTHORED="authored")
        world = Mock()
        self.module.preview.world = world
        with self.assertRaises(ValueError) as raised:
            self.module.run("/Game/Kit/", ["missing", "bad"], lambda name: level(3, [0, 1, 2]),
                            lambda name, mesh: "finish", True, "T")
        self.assertIn("missing: the saved kit has no SM_missing", str(raised.exception))
        self.assertIn("bad: Preview mesh refused: an unsaved mesh: vertex 0 has a zero", str(raised.exception))
        world.assert_not_called()


class TombAcceptTests(unittest.TestCase):
    def setUp(self):
        self.directory = tempfile.TemporaryDirectory()
        self.addCleanup(self.directory.cleanup)
        base = Path(self.directory.name)
        self.source, self.candidate = base / "saved", base / "candidate"
        for folder in (self.source, self.candidate):
            (folder / "Meshes").mkdir(parents=True)
        self.write(self.source, {"a": b"old a", "b": b"old b"}, b"room")
        self.unreal = ModuleType("unreal")
        materials = ModuleType("tomb_room_materials")
        materials.ROOT, materials.SOURCE = "/Game/Tomb/", self.source
        self.restart, self.audition = Mock(), Mock()
        stubs = {"unreal": self.unreal, "art_preview_session": preview_stub(), "tomb_room_materials": materials,
                 "import_drudge_citadel": ModuleType("import_drudge_citadel"),
                 "pie_restart_review": SimpleNamespace(busy=lambda: None, restart=self.restart),
                 "saved_kit_audition": SimpleNamespace(run=self.audition)}
        self.module = load("preview_tomb_room_saved_test", "preview_tomb_room_saved.py", stubs)
        self.kit = self.module.KITS["room"]

    @staticmethod
    def write(folder, meshes, room, indent=2):
        files = {}
        for name, data in meshes.items():
            (folder / "Meshes" / (name + ".mesh.bin")).write_bytes(data)
            files["Meshes/%s.mesh.bin" % name] = hashlib.sha256(data).hexdigest()
        (folder / "room.json").write_bytes(room)
        files["room.json"] = hashlib.sha256(room).hexdigest()
        record = {"schema": "mattekar.tomb-story.v1", "spdx_license": "MIT", "files": files}
        (folder / "payload.json").write_text(json.dumps(record, indent=indent) + "\n", encoding="ascii")

    def record(self, folder):
        return json.loads((folder / "payload.json").read_text(encoding="ascii"))

    def test_run_takes_the_meshes_that_differ_from_the_saved_payload(self):
        self.write(self.candidate, {"a": b"new a", "b": b"old b"}, b"room")
        self.module.run(self.candidate)
        self.assertEqual(self.audition.call_args.args[1], ["a"])

    def test_the_saved_payload_itself_needs_named_meshes(self):
        with self.assertRaisesRegex(ValueError, "name the meshes"):
            self.module.run(self.source)

    def test_accept_promotes_the_named_meshes_and_saves_them_across_one_restart(self):
        self.write(self.candidate, {"a": b"new a", "b": b"new b"}, b"room")
        session = Mock()
        setattr(self.unreal, self.module.preview.STATE, session)
        setattr(self.unreal, self.module.STATE, {"kit": "room", "folder": str(self.candidate.resolve()),
                                                 "names": ["a", "b"], "session": session})
        saved = Mock()
        view = {"position_cm": [1, 2, 3], "rotation": [0, 0, 0], "fov": 90}
        self.module.preview.world = lambda: "world"
        self.module.preview.camera_bookmark = lambda _world: view
        with patch.dict(self.kit, save=saved):
            self.module.accept(["a"])
            self.restart.call_args.args[0]()
        self.assertEqual((self.source / "Meshes" / "a.mesh.bin").read_bytes(), b"new a")
        self.assertEqual((self.source / "Meshes" / "b.mesh.bin").read_bytes(), b"old b")
        files = self.record(self.source)["files"]
        self.assertEqual(files["Meshes/a.mesh.bin"], hashlib.sha256(b"new a").hexdigest())
        self.assertEqual(files["Meshes/b.mesh.bin"], hashlib.sha256(b"old b").hexdigest())
        self.assertTrue((self.source / "payload.json").read_text(encoding="ascii").startswith('{\n  "schema"'))
        session.restore.assert_called_once_with()
        saved.assert_called_once_with(["a"])
        self.assertIs(self.restart.call_args.args[2], view)

    def test_a_candidate_that_changes_placements_is_refused_untouched(self):
        self.write(self.candidate, {"a": b"new a", "b": b"old b"}, b"moved room")
        before = (self.source / "payload.json").read_bytes()
        with self.assertRaisesRegex(ValueError, "also changes room.json"):
            self.module.promote(self.candidate.resolve(), ["a"], self.kit)
        self.assertEqual((self.source / "payload.json").read_bytes(), before)
        self.assertEqual((self.source / "Meshes" / "a.mesh.bin").read_bytes(), b"old a")

    def test_a_failed_record_write_puts_the_mesh_bytes_back(self):
        self.write(self.candidate, {"a": b"new a", "b": b"new b"}, b"room")
        before = (self.source / "payload.json").read_bytes()
        with patch.object(self.module, "write_record", side_effect=OSError("disk full")):
            with self.assertRaises(OSError):
                self.module.promote(self.candidate.resolve(), ["a", "b"], self.kit)
        self.assertEqual((self.source / "Meshes" / "a.mesh.bin").read_bytes(), b"old a")
        self.assertEqual((self.source / "Meshes" / "b.mesh.bin").read_bytes(), b"old b")
        self.assertEqual((self.source / "payload.json").read_bytes(), before)

    def test_an_unknown_name_is_refused_before_any_copy(self):
        self.write(self.candidate, {"a": b"new a", "b": b"old b"}, b"room")
        with self.assertRaisesRegex(ValueError, "Not in the saved payload.json: c"):
            self.module.promote(self.candidate.resolve(), ["a", "c"], self.kit)
        self.assertEqual((self.source / "Meshes" / "a.mesh.bin").read_bytes(), b"old a")

    def test_a_record_keeps_its_own_indent(self):
        path = self.source / "passage.json"
        path.write_text(json.dumps({"meshes": {"x.mesh.bin": "0"}}, indent=1) + "\n", encoding="ascii")
        self.module.write_record(path, {"meshes": {"x.mesh.bin": "1"}})
        self.assertEqual(path.read_text(encoding="ascii"), '{\n "meshes": {\n  "x.mesh.bin": "1"\n }\n}\n')


class Clock:
    def __init__(self):
        self.now = 0.0

    def __call__(self):
        return self.now


class PieRestartTests(unittest.TestCase):
    def setUp(self):
        self.unreal = ModuleType("unreal")
        self.editor = Mock()
        self.unreal.get_editor_subsystem = lambda _kind: self.editor
        self.unreal.LevelEditorSubsystem = object
        self.unreal.register_slate_post_tick_callback = Mock(return_value="handle")
        self.unreal.unregister_slate_post_tick_callback = Mock()
        self.commands = []
        self.unreal.SystemLibrary = SimpleNamespace(execute_console_command=lambda _w, command: self.commands.append(command))
        self.preview = preview_stub()
        self.world = "world"
        self.held = False
        self.camera_file = Mock()
        self.preview.world = lambda: self.world
        self.preview.camera_bookmark = lambda _w: {"position_cm": [1, 2, 3], "rotation": [0, 0, 0], "fov": 90}
        self.preview.check_bookmark = lambda _b: None
        self.preview.camera_at = lambda _w, _b: self.held
        self.preview.hold_camera = Mock(return_value=self.camera_file)
        self.module = load("pie_restart_review_test", "pie_restart_review.py",
                           {"unreal": self.unreal, "art_preview_session": self.preview})
        self.clock = Clock()
        patcher = patch.object(self.module, "time", SimpleNamespace(monotonic=self.clock))
        patcher.start()
        self.addCleanup(patcher.stop)
        # A room streams in, then flames and occupants keep the count moving a little.
        self.counts = iter([56, 600, 952, 949, 956, 950, 953, 951] + [952] * 20)
        self.module.nearby_meshes = lambda _w, _b: next(self.counts)

    def tick(self, seconds=0.5):
        self.clock.now += seconds
        self.restart.tick(0)

    def test_stop_work_start_and_restore_the_view_in_the_free_camera(self):
        work = Mock()
        self.restart = self.module.restart(work)
        self.editor.editor_request_end_play.assert_called_once_with()
        self.tick()
        self.assertEqual(self.restart.state, "stopping")
        self.world = None
        self.tick()
        self.tick()
        work.assert_called_once_with()
        self.editor.editor_request_begin_play.assert_called_once_with()
        self.world = "world"
        self.tick()
        self.tick()
        self.tick(2.5)
        self.assertEqual(self.preview.hold_camera.call_count, 2)
        self.held = True
        self.tick()
        self.assertEqual(self.restart.state, "streaming")
        while self.restart.state == "streaming":
            self.tick()
        self.assertLess(self.clock.now, 20)
        self.assertEqual(self.commands, ["ac.Cine.Free 1"])
        self.tick()
        self.assertEqual(self.restart.state, "ready")
        self.assertIsNone(self.restart.error)
        self.unreal.unregister_slate_post_tick_callback.assert_called_once_with("handle")
        self.camera_file.unlink.assert_called_once_with(missing_ok=True)

    def test_a_failed_work_step_still_restarts_at_the_bookmark(self):
        self.restart = self.module.restart(Mock(side_effect=RuntimeError("import broke")))
        self.world = None
        self.tick()
        self.tick()
        self.assertIn("import broke", self.restart.work_error)
        self.editor.editor_request_begin_play.assert_called_once_with()

    def test_a_bridge_that_never_returns_fails_with_the_reason(self):
        self.restart = self.module.restart()
        self.world = None
        self.tick()
        self.tick()
        self.world = "world"
        self.tick()
        self.tick()
        self.preview.hold_camera.assert_called_once()
        self.tick(self.module.CONNECT_S + 1)
        self.assertEqual(self.restart.state, "failed")
        self.assertIn("is the client in world", self.restart.error)
        # The still it kept issuing is released rather than left holding the view.
        self.assertEqual(self.commands, ["ac.Cine.Stop"])
        self.camera_file.unlink.assert_called_once_with(missing_ok=True)
        self.unreal.unregister_slate_post_tick_callback.assert_called_once_with("handle")
        self.assertIsNone(self.module.busy())


if __name__ == "__main__":
    unittest.main()
