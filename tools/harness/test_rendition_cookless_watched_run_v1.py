"""Zero-cook Phase 5 watched-run evidence gate: the pure log/PNG/staging helpers.

Self-contained -- it fabricates a minimal cookless stage and synthetic mirror-log text, so it
runs without a staged build or a live mirror. It does not launch anything (the gate is read-only).
"""

import json
import os
import tempfile
import time
import unittest
from pathlib import Path

from tools.rendition import cookless_watched_run_v1 as gate


# A synthetic mirror log carrying the real sentinel formats (the log strings listed at the top of
# cookless_watched_run_v1.py).
CONTENT_ID = "db7945e4f2f106db7667fefc00627d5e70de6bcb8617d95dfa864d578219960b"
LOG_TEXT = "\n".join([
	"[t][0]LogAcBridge: connected to shared memory Local\\AC1Bridge.State.v19 (protocol v19)",
	f"[t][0]LogMattekarContentBootstrap: Display: Local rendition mounted: {CONTENT_ID} generation 1",
	# an early empty frame (out of world / not yet populated) must NOT satisfy an in-world gate
	"[t][1]LogAcBridge: frame 1: 0 objects in-world, 0 mirrored actors (0 real meshes / 0 skeletal "
	"/ 0 cubes), 0 terrain + 0 scene + 0 scenery + 0 envcell actors, player 0x00000000 cell 0x00000000",
	# a populated outdoor frame: a runtime skeletal character, no indoors
	"[t][2]LogAcBridge: frame 2: 7 objects in-world, 5 mirrored actors (3 real meshes / 1 skeletal "
	"/ 1 cubes), 2 terrain + 1 scene + 0 scenery + 0 envcell actors, player 0x50000123 cell 0x9B01001F",
	# a populated interior frame: indoors, a specific cell, envcell actors present
	"[t][3]LogAcBridge: frame 3: 9 objects in-world, 6 mirrored actors (4 real meshes / 1 skeletal "
	"/ 1 cubes), 0 terrain + 0 scene + 0 scenery + 3 envcell actors, player 0x50000123 cell 0xAB01001F [indoors]",
	# Three initial fallback rigs, no raw clips bound yet.
	"[t][3]LogAcBridge: runtime skeletal bindings: 3 total, 0 raw (includes held poses)",
	"[t][3]LogAcBridge: Display: AC_PERF_CAPTURE PASS label=character viewport=1280x720 "
	"nanite_project=1 nanite_runtime=1 nanite_effective=1 profile_queued=yes "
	"screenshot=C:/stage/Mattekar/Saved/Screenshots/Windows/character_4k.png",
])


class ParseLogTests(unittest.TestCase):
	def test_sentinels_extracted(self):
		p = gate.parse_log(LOG_TEXT)
		self.assertTrue(p["connected"])
		self.assertEqual(p["mounted_content_id"], CONTENT_ID)
		self.assertEqual(len(p["frames"]), 3)
		self.assertEqual(p["captures"].get("character"),
			"C:/stage/Mattekar/Saved/Screenshots/Windows/character_4k.png")

	def test_frame_fields(self):
		p = gate.parse_log(LOG_TEXT)
		outdoor = p["frames"][1]
		self.assertEqual((outdoor["objects"], outdoor["skeletal"], outdoor["cubes"]), (7, 1, 1))
		self.assertEqual(outdoor["cell"], "9b01001f")
		self.assertFalse(outdoor["indoors"])
		interior = p["frames"][2]
		self.assertTrue(interior["indoors"])
		self.assertEqual(interior["cell"], "ab01001f")
		self.assertEqual(interior["envcell_actors"], 3)


class SceneReadyTests(unittest.TestCase):
	def setUp(self):
		self.parsed = gate.parse_log(LOG_TEXT)

	def test_preworld_needs_no_frame(self):
		# Only connection + acceptance; a valid roster is confirmed out-of-band (ac-bridge).
		parsed = {"connected": True, "mounted_content_id": CONTENT_ID, "frames": [], "captures": {}}
		ok, _ = gate.scene_ready(parsed, "preworld", {"content_id": CONTENT_ID})
		self.assertTrue(ok)

	def test_preworld_still_needs_connection(self):
		parsed = {"connected": False, "mounted_content_id": CONTENT_ID, "frames": [], "captures": {}}
		ok, detail = gate.scene_ready(parsed, "preworld", {})
		self.assertFalse(ok)
		self.assertIn("connected", detail)

	def test_initial_binding_sentinel_extracted(self):
		p = gate.parse_log(LOG_TEXT)
		self.assertEqual(p["bindings"], [{"total": 3, "raw": 0}])

	def test_raw_binding_sentinel_extracted(self):
		# Raw bindings are counted explicitly; held poses are included.
		p = gate.parse_log("\n".join([
			"LogAcBridge: connected to shared memory X (protocol v19)",
			f"LogMattekarContentBootstrap: Local rendition mounted: {CONTENT_ID} generation 1",
			"LogAcBridge: frame 2: 7 objects in-world, 5 mirrored actors (3 real meshes / 1 skeletal "
			"/ 1 cubes), 0 terrain + 0 scene + 0 scenery + 0 envcell actors, "
			"player 0x50000123 cell 0x9B01001F",
			"LogAcBridge: runtime skeletal bindings: 3 total, 2 raw (includes held poses)",
		]))
		self.assertEqual(p["bindings"], [{"total": 3, "raw": 2}])

	def test_min_raw_bindings_gate_passes_when_met(self):
		# A gate needing >= 2 raw bindings passes on a log reporting 2.
		p = gate.parse_log("\n".join([
			"LogAcBridge: connected to shared memory X (protocol v19)",
			f"LogMattekarContentBootstrap: Local rendition mounted: {CONTENT_ID} generation 1",
			"LogAcBridge: frame 2: 7 objects in-world, 5 mirrored actors (3 real meshes / 1 skeletal "
			"/ 1 cubes), 0 terrain + 0 scene + 0 scenery + 0 envcell actors, "
			"player 0x50000123 cell 0x9B01001F",
			"LogAcBridge: runtime skeletal bindings: 3 total, 2 raw (includes held poses)",
		]))
		ok, detail = gate.scene_ready(p, "outdoor", {"min_skeletal": 1, "min_raw_bindings": 2})
		self.assertTrue(ok, detail)
		self.assertIn("raw clip binding", detail)

	def test_min_raw_bindings_gate_fails_when_below(self):
		# Initial fallback rigs must not satisfy a raw-binding gate.
		ok, detail = gate.scene_ready(self.parsed, "outdoor",
			{"min_skeletal": 1, "min_raw_bindings": 1})
		self.assertFalse(ok)
		self.assertIn("raw clip binding", detail)

	def test_outdoor_requires_a_skeletal_character(self):
		ok, _ = gate.scene_ready(self.parsed, "outdoor", {"min_skeletal": 1})
		self.assertTrue(ok)
		# An empty world (only the 0-object frame) must fail even though connected+mounted.
		empty = {"connected": True, "mounted_content_id": CONTENT_ID,
			"frames": [self.parsed["frames"][0]], "captures": {}}
		ok2, detail = gate.scene_ready(empty, "outdoor", {"min_skeletal": 1})
		self.assertFalse(ok2)
		self.assertIn("no frame", detail)

	def test_interior_requires_the_target_cell(self):
		ok, _ = gate.scene_ready(self.parsed, "interior",
			{"cell": "0xAB01001F", "require_indoors": True})
		self.assertTrue(ok)
		ok2, _ = gate.scene_ready(self.parsed, "interior", {"cell": "0xDEAD0001"})
		self.assertFalse(ok2)

	def test_content_id_mismatch_fails(self):
		ok, detail = gate.scene_ready(self.parsed, "outdoor", {"content_id": "f00dbabe"})
		self.assertFalse(ok)
		self.assertIn("content_id", detail)


class StagingTests(unittest.TestCase):
	def _make_stage(self, tmp: Path, containers, with_pak1=False):
		content = tmp / gate.CONTENT_REL
		local = tmp / gate.LOCAL_REL
		sets = local / "Sets" / CONTENT_ID
		sets.mkdir(parents=True)
		(local / "active.json").write_text(json.dumps({
			"content_id": CONTENT_ID,
			"install_record_path": f"Sets/{CONTENT_ID}/install.json"}), encoding="ascii")
		(sets / "install.json").write_text(json.dumps({
			"containers": containers, "loose": [{"name": "x"}] * 3}), encoding="ascii")
		paks = tmp / gate.PAKS_REL
		paks.mkdir(parents=True)
		for name in gate.BASE_TRIO:
			(paks / name).write_bytes(b"pak0")
		if with_pak1:
			(paks / "pakchunk1-Windows.pak").write_bytes(b"stale")
		return tmp

	def test_cookless_stage_accepted(self):
		with tempfile.TemporaryDirectory() as tmp:
			stage = self._make_stage(Path(tmp), containers=[])
			info = gate.assert_cookless_stage(stage)
			self.assertEqual(info["content_id"], CONTENT_ID)
			self.assertEqual(info["loose"], 3)

	def test_containers_present_rejected(self):
		with tempfile.TemporaryDirectory() as tmp:
			stage = self._make_stage(Path(tmp), containers=[{"name": "pakchunk1-Windows.pak"}])
			with self.assertRaises(gate.CooklessWatchError):
				gate.assert_cookless_stage(stage)

	def test_stale_physical_pakchunk1_rejected(self):
		# The key check the reviewer forced in: an empty record is not enough on its own.
		with tempfile.TemporaryDirectory() as tmp:
			stage = self._make_stage(Path(tmp), containers=[], with_pak1=True)
			with self.assertRaises(gate.CooklessWatchError) as cm:
				gate.assert_cookless_stage(stage)
			self.assertIn("pakchunk1", str(cm.exception))


class ResolveCaptureTests(unittest.TestCase):
	def test_relative_logged_path_resolves_against_screenshot_dir(self):
		# FScreenshotRequest logs a project-relative path; it must resolve against screenshotDir.
		logged = "../../../Mattekar/Saved/Screenshots/Windows/character_4k.png"
		got = gate.resolve_capture(logged, Path("C:/stage/Mattekar/Saved/Screenshots/Windows"))
		self.assertEqual(got, Path("C:/stage/Mattekar/Saved/Screenshots/Windows/character_4k.png"))

	def test_absolute_logged_path_is_kept(self):
		# Use a genuinely-absolute path for the current platform (a Windows "C:/..." string is
		# absolute on Windows but relative on POSIX CI, so build one that is absolute either way).
		logged = (Path(tempfile.gettempdir()).resolve() / "elsewhere" / "shot.png")
		self.assertTrue(logged.is_absolute())
		got = gate.resolve_capture(str(logged), Path("C:/stage/shots"))
		self.assertEqual(got, logged)


class PngFreshTests(unittest.TestCase):
	def test_stable_file_is_fresh(self):
		with tempfile.TemporaryDirectory() as tmp:
			png = Path(tmp) / "shot.png"
			png.write_bytes(b"PNGDATA" * 100)
			ok, _ = gate.png_fresh(png, launch_epoch=None, settle=0.01)
			self.assertTrue(ok)

	def test_missing_file_not_fresh(self):
		ok, detail = gate.png_fresh(Path(os.devnull + ".nope"), launch_epoch=None, settle=0.01)
		self.assertFalse(ok)

	def test_stale_mtime_rejected(self):
		with tempfile.TemporaryDirectory() as tmp:
			png = Path(tmp) / "shot.png"
			png.write_bytes(b"data")
			# A launch epoch in the future makes this pre-existing file stale.
			ok, detail = gate.png_fresh(png, launch_epoch=time.time() + 3600, settle=0.01)
			self.assertFalse(ok)
			self.assertIn("stale", detail)


if __name__ == "__main__":
	unittest.main()
