"""Read-only evidence gate for the zero-cook Phase 5 watched run.

It validates ONE staged-mirror capture. It launches nothing and drives no client: the proxy
`launch_game {staged}` owns the mirror process (and returns this run's logPath + screenshotDir),
and the `ac-bridge` MCP tools own the client. Given the stage, this run's logPath, the
`ac.PerfCapture` label, and the scene's expected fields, this gate asserts

  1. genuinely cookless staging (an accepted 0-container record AND no physical pakchunk1),
  2. the mirror accepted the set + connected to shared memory + populated the frame per the scene
     (parsed from the mirror's own log sentinels -- no delay guessing), and
  3. the PNG was actually written (the AC_PERF_CAPTURE PASS line logs when the request is QUEUED,
     not when the file lands, so we poll for a fresh, size-stable file).

Only a run that passes all three is accepted; a blank/empty-world capture fails rather than being
recorded as evidence.

Usage (the agent supplies logPath/screenshotDir from the launch_game{staged} result):
  py -B -m tools.rendition.cookless_watched_run_v1 \
    --stage ue/Saved/StagedBuilds/Windows --log <logPath> --screenshot-dir <dir> \
    --label character --scene outdoor --min-skeletal 1 --launch-epoch <t> [--timeout 240]
"""

from __future__ import annotations

import argparse
import json
import re
import time
from pathlib import Path


class CooklessWatchError(RuntimeError):
	"""The watched-run evidence could not be validated."""


# Stage-relative locations (a packaged build roots ProjectContentDir/ProjectSavedDir under the stage).
CONTENT_REL = Path("Mattekar") / "Content"
LOCAL_REL = CONTENT_REL / "Mattekar" / "Rendition" / "Local"
PAKS_REL = CONTENT_REL / "Paks"
# ac.Screenshot / ac.PerfCapture write here (ProjectSavedDir/Screenshots/<PlatformName>).
SCREENSHOT_REL = Path("Mattekar") / "Saved" / "Screenshots" / "Windows"
BASE_TRIO = ("Mattekar-Windows.pak", "Mattekar-Windows.utoc", "Mattekar-Windows.ucas")

# Mirror log sentinels (the mirror's OWN logs -- the readiness gate, no delay guessing). Found by
# their text, not a line number:
#   MattekarContentBootstrap.cpp        "Local rendition mounted: <content_id> generation <N>"
#   AcBridgeSubsystem.cpp               "connected to shared memory <name> (protocol v<N>)"
#   AcBridgeSubsystemDiagnostics.cpp    the per-frame population line ("frame <N>: ... objects in-world, ...")
#   AcScreenshot.cpp                    "AC_PERF_CAPTURE PASS label=<l> ... screenshot=<path>"
MOUNTED_RE = re.compile(r"Local rendition mounted:\s*([0-9a-fA-F]+)\s+generation\s+(\d+)")
CONNECTED_RE = re.compile(r"connected to shared memory\s+.*\(protocol v(\d+)\)")
FRAME_RE = re.compile(
	r"frame\s+(\d+):\s+(\d+)\s+objects in-world,\s+(\d+)\s+mirrored actors\s+"
	r"\((\d+)\s+real meshes\s+/\s+(\d+)\s+skeletal\s+/\s+(\d+)\s+cubes\),\s+"
	r"\d+\s+terrain\s+\+\s+\d+\s+scene\s+\+\s+\d+\s+scenery\s+\+\s+(\d+)\s+envcell actors,\s+"
	r"player 0x([0-9A-Fa-f]{8})\s+cell 0x([0-9A-Fa-f]{8})(\s+\[indoors\])?")
# re.MULTILINE so `$` anchors to each line end -- the capture line is mid-log, not at EOF.
PERF_RE = re.compile(r"AC_PERF_CAPTURE PASS label=(\S+).*?screenshot=(.+?)\s*$", re.MULTILINE)
# ac.Screenshot (no warmup delay) logs a different line; supported as a fallback capture channel.
SHOT_RE = re.compile(r"ac\.Screenshot queued:\s+mode=\S+\s+->\s+(.+?)\s*$", re.MULTILINE)
# Bound raw clips can be held; this measures residency, not source phase or event coverage.
BINDING_RE = re.compile(r"runtime skeletal bindings:\s+(\d+) total,\s+(\d+) raw")

IN_WORLD_SCENES = ("outdoor", "interior", "transient")
ALL_SCENES = ("preworld",) + IN_WORLD_SCENES


def assert_cookless_stage(stage: Path) -> dict:
	"""Prove the stage is genuinely cookless: an accepted 0-container record confined to the stage,
	the Base container trio present, and NO physical pakchunk1 (an empty record alone would not rule
	out a stale pak that a mount could still pick up)."""
	local = stage / LOCAL_REL
	active_path = local / "active.json"
	try:
		active = json.loads(active_path.read_text(encoding="ascii"))
	except (OSError, UnicodeError, json.JSONDecodeError) as exc:
		raise CooklessWatchError(f"cannot read active install pointer {active_path}: {exc}") from exc
	rel = active.get("install_record_path")
	if not isinstance(rel, str) or not rel:
		raise CooklessWatchError(f"{active_path} has no install_record_path")
	install_path = (local / rel).resolve()
	if local.resolve() not in install_path.parents:
		raise CooklessWatchError(
			f"active install record {install_path} escapes the stage Local dir {local}")
	try:
		install = json.loads(install_path.read_text(encoding="ascii"))
	except (OSError, UnicodeError, json.JSONDecodeError) as exc:
		raise CooklessWatchError(f"cannot read install record {install_path}: {exc}") from exc
	containers = install.get("containers")
	if containers != []:
		raise CooklessWatchError(
			f"stage is not cookless: install record has containers={containers!r} (expected [])")

	paks = stage / PAKS_REL
	missing = [n for n in BASE_TRIO if not (paks / n).is_file()]
	if missing:
		raise CooklessWatchError(f"Base container trio incomplete in {paks}: missing {missing}")
	stray = sorted(p.name for p in paks.glob("pakchunk1*")) if paks.is_dir() else []
	if stray:
		raise CooklessWatchError(
			f"stage is not cookless: a physical pakchunk1 is still staged in {paks}: {stray}")
	return {"content_id": active.get("content_id"), "loose": len(install.get("loose") or []),
		"install_record": str(install_path)}


def parse_log(text: str) -> dict:
	"""Extract the mirror-side sentinels from a (possibly still-growing) log body."""
	connected = CONNECTED_RE.search(text) is not None
	mounted = MOUNTED_RE.search(text)
	frames = []
	for m in FRAME_RE.finditer(text):
		frames.append({
			"frame": int(m.group(1)), "objects": int(m.group(2)), "mirrored": int(m.group(3)),
			"real_meshes": int(m.group(4)), "skeletal": int(m.group(5)), "cubes": int(m.group(6)),
			"envcell_actors": int(m.group(7)), "player": m.group(8).lower(),
			"cell": m.group(9).lower(), "indoors": bool(m.group(10))})
	captures = {}
	for m in PERF_RE.finditer(text):
		captures[m.group(1)] = m.group(2).strip()
	for m in SHOT_RE.finditer(text):
		# ac.Screenshot has no label; key by the file stem so a labelled lookup can still find it.
		path = m.group(1).strip()
		captures.setdefault(Path(path).stem, path)
	bindings = [{"total": int(m.group(1)), "raw": int(m.group(2))}
		for m in BINDING_RE.finditer(text)]
	return {
		"connected": connected,
		"mounted_content_id": mounted.group(1).lower() if mounted else None,
		"frames": frames, "captures": captures, "bindings": bindings}


def scene_ready(parsed: dict, scene: str, expect: dict) -> tuple[bool, str]:
	"""Scene-specific readiness. All scenes need shared-memory connection + an accepted set. Only
	IN-WORLD scenes emit a frame line (Tick returns via the out-of-world branch before the frame log),
	so pre-world requires no frame; the agent confirms the pre-world roster via ac-bridge read_pre_world."""
	if not parsed["connected"]:
		return False, "mirror never logged 'connected to shared memory'"
	if not parsed["mounted_content_id"]:
		return False, "mirror never logged 'Local rendition mounted' (set not accepted)"
	want_id = expect.get("content_id")
	if want_id and parsed["mounted_content_id"] != str(want_id).lower():
		return False, (f"mounted content_id {parsed['mounted_content_id']} != staged {want_id}")
	if scene == "preworld":
		return True, "connected + set accepted (pre-world: no frame line expected)"
	if scene not in IN_WORLD_SCENES:
		return False, f"unknown scene {scene!r}"
	min_objects = int(expect.get("min_objects", 1))
	min_skeletal = int(expect.get("min_skeletal", 0))
	min_raw_bindings = int(expect.get("min_raw_bindings", 0))
	max_raw = max((m["raw"] for m in parsed.get("bindings", [])), default=0)
	want_cell = expect.get("cell")
	want_cell = str(want_cell).lower().replace("0x", "") if want_cell else None
	for f in parsed["frames"]:
		if f["objects"] < min_objects or f["player"] == "00000000":
			continue
		if f["skeletal"] < min_skeletal:
			continue
		if want_cell and f["cell"] != want_cell:
			continue
		if expect.get("require_indoors") and not f["indoors"]:
			continue
		if min_raw_bindings and max_raw < min_raw_bindings:
			return False, (f"populated frame {f['frame']} ({f['skeletal']} skeletal) but only "
				f"{max_raw} raw clip binding(s) (need {min_raw_bindings})")
		binding_note = f", {max_raw} raw clip binding(s), including held poses" if parsed.get("bindings") else ""
		return True, (f"populated frame {f['frame']}: {f['objects']} objects, {f['skeletal']} "
			f"skeletal, {f['cubes']} cubes, cell 0x{f['cell']}"
			f"{' [indoors]' if f['indoors'] else ''}{binding_note}")
	return False, (f"no frame met scene {scene} requirements (min_objects={min_objects}, "
		f"min_skeletal={min_skeletal}, min_raw_bindings={min_raw_bindings}, cell={want_cell}, "
		f"indoors={bool(expect.get('require_indoors'))}; saw {len(parsed['frames'])} frame line(s))")


def resolve_capture(logged: str, screenshot_dir: Path) -> Path:
	"""FScreenshotRequest::GetFilename() logs a PROJECT-RELATIVE path (e.g.
	'../../../Mattekar/Saved/Screenshots/Windows/<stem>.png'), not an absolute one, so resolve a
	relative logged path against the known screenshot dir by basename. An absolute path is used as-is."""
	p = Path(logged)
	return p if p.is_absolute() else (screenshot_dir / p.name)


def png_fresh(path: Path, launch_epoch: float | None, settle: float = 0.6) -> tuple[bool, str]:
	"""The AC_PERF_CAPTURE PASS line logs when the shot is QUEUED, not written. Accept only a file
	that exists, postdates the launch (when a launch epoch is known), and is size-stable."""
	if not path.is_file():
		return False, "not written yet"
	mtime = path.stat().st_mtime
	if launch_epoch is not None and mtime < launch_epoch:
		return False, f"stale (mtime {mtime:.0f} < launch {launch_epoch:.0f})"
	size1 = path.stat().st_size
	time.sleep(settle)
	if not path.is_file():
		return False, "disappeared mid-write"
	size2 = path.stat().st_size
	if size1 != size2 or size2 == 0:
		return False, f"still being written (size {size1} -> {size2})"
	return True, f"{size2} bytes"


def validate(stage: Path, log_path: Path, screenshot_dir: Path, label: str, scene: str,
		expect: dict, launch_epoch: float | None = None, timeout: float = 240.0,
		poll: float = 3.0) -> dict:
	"""Poll this run's log until the mirror is accepted+connected+populated for the scene and the
	label's PNG has landed, or fail on timeout. Read-only throughout."""
	if scene not in ALL_SCENES:
		raise CooklessWatchError(f"scene must be one of {ALL_SCENES}, got {scene!r}")
	staging = assert_cookless_stage(stage)
	expect = dict(expect)
	expect.setdefault("content_id", staging["content_id"])

	deadline = time.monotonic() + timeout
	last_detail = "log not produced yet"
	while time.monotonic() < deadline:
		try:
			text = log_path.read_text(encoding="utf-8", errors="replace")
		except OSError:
			text = ""
		parsed = parse_log(text)
		ready, ready_detail = scene_ready(parsed, scene, expect)
		if ready:
			shot = parsed["captures"].get(label)
			if not shot:
				last_detail = f"ready ({ready_detail}) but no capture logged for label {label!r} yet"
			else:
				shot_path = resolve_capture(shot, screenshot_dir)
				fresh, fresh_detail = png_fresh(shot_path, launch_epoch)
				if fresh:
					return {"passed": True, "scene": scene, "label": label,
						"screenshot": str(shot_path), "readiness": ready_detail,
						"png": fresh_detail, "staging": staging}
				last_detail = f"ready ({ready_detail}); PNG {shot}: {fresh_detail}"
		else:
			last_detail = ready_detail
		time.sleep(poll)
	raise CooklessWatchError(
		f"scene {scene} label {label!r} not validated within {timeout:g}s: {last_detail}")


def _main() -> int:
	repo = Path(__file__).resolve().parents[2]
	p = argparse.ArgumentParser(description=__doc__)
	p.add_argument("--stage", type=Path, default=repo / "ue" / "Saved" / "StagedBuilds" / "Windows")
	p.add_argument("--log", type=Path, required=True, help="the launch_game{staged} logPath")
	p.add_argument("--screenshot-dir", type=Path, default=None,
		help="the launch_game{staged} screenshotDir; the log's PNG path is relative and resolves "
			"against this (default <stage>/Mattekar/Saved/Screenshots/Windows)")
	p.add_argument("--label", required=True, help="the ac.PerfCapture label for this capture")
	p.add_argument("--scene", required=True, choices=ALL_SCENES)
	p.add_argument("--min-objects", type=int, default=1)
	p.add_argument("--min-skeletal", type=int, default=0)
	p.add_argument("--min-raw-bindings", type=int, default=0,
		help="require >= N runtime rigs bound to raw clips, including held poses (0 = off)")
	p.add_argument("--expect-cell", default=None, help="hex cell id an interior capture must show")
	p.add_argument("--require-indoors", action="store_true")
	p.add_argument("--content-id", default=None, help="override the staged content_id cross-check")
	p.add_argument("--launch-epoch", type=float, default=None,
		help="Unix time captured just before launch_game{staged}; the PNG must postdate it")
	p.add_argument("--timeout", type=float, default=240.0)
	args = p.parse_args()
	expect = {"min_objects": args.min_objects, "min_skeletal": args.min_skeletal,
		"min_raw_bindings": args.min_raw_bindings,
		"cell": args.expect_cell, "require_indoors": args.require_indoors}
	if args.content_id:
		expect["content_id"] = args.content_id
	stage = args.stage.resolve()
	screenshot_dir = args.screenshot_dir or (stage / SCREENSHOT_REL)
	try:
		result = validate(stage, args.log, screenshot_dir,
			args.label, args.scene, expect, args.launch_epoch, args.timeout)
	except CooklessWatchError as exc:
		print(f"cookless-watched-run: FAIL: {exc}")
		return 1
	print(f"cookless-watched-run: PASS scene={result['scene']} label={result['label']}")
	print(f"  readiness: {result['readiness']}")
	print(f"  screenshot: {result['screenshot']} ({result['png']})")
	print(f"  staging: content={result['staging']['content_id']} loose={result['staging']['loose']}")
	return 0


if __name__ == "__main__":
	raise SystemExit(_main())
