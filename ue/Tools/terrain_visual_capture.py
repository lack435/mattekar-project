"""Deterministic UE terrain visual-oracle capture (conformance STAGE T5).

Runs inside the editor in game mode and captures, for each approved view in
tests/terrain/visual/views.json, three passes of a KNOWN landblock neighbourhood spawned OFFLINE
(no live server) via the ac.TerrainProofSpawn console command:

  1. height_wire   -- wireframe/height diagnostic (ShowFlag.Wireframe)
  2. flat_control  -- unlit terrain-type/control diagnostic (ShowFlag.Lighting 0)
  3. lit_beauty    -- the lit render

Every render input is pinned from views.json (resolution, RHI, scalability, determinism CVars, sun,
exposure, world origin, streaming settle) and temporal jitter / motion blur / clouds / particles / UI
are disabled, so a capture is reproducible bit-for-bit for the diagnostic passes.

RECORD (one-time, on a GPU + asset-equipped runner) -- writes the diagnostic references + the private
beauty baseline; review before trusting them:

  UnrealEditor.exe <repo>/ue/Mattekar.uproject /Engine/Maps/Templates/Template_Default ^
    -game -windowed -ResX=1280 -ResY=720 -ExecCmds="py <repo>/ue/Tools/terrain_visual_capture.py" ^
    -ABSLOG=<log>
  set AC_TERRAIN_VIS_OUT=<out-dir>            (where PNGs land; default ue/Saved/TerrainProof)
  set AC_TERRAIN_VIS_MODE=record             (record | check; default check)
  set AC_TERRAIN_VIS_BASELINE=<private-dir>  (beauty baseline store; NOT committed, retail-derived)

CHECK compares diagnostic passes byte-exactly (SHA-256) and the beauty pass against the private
baseline within the perceptual threshold in views.json. Diagnostic references are non-retail and may
live in the repo; retail-derived beauty images MUST stay in the env-supplied private baseline dir.

This module drives capture only. The pass/fail comparison logic lives in the portable, unit-tested
tools/terrain_conformance/visual_compare.py so it runs without the editor too.
"""
import json
import os
import time

try:
    import unreal
except ImportError:  # allow import outside the editor (docs/tests); capture() then no-ops.
    unreal = None

REPO = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
VIEWS = os.path.join(REPO, "tests", "terrain", "visual", "views.json")


def _cmd(world, line):
    unreal.SystemLibrary.execute_console_command(world, line)


def _apply_fixed(world, fixed):
    for k, v in fixed.get("scalability", {}).items():
        _cmd(world, f"{k} {v}")
    for k, v in fixed.get("determinism_cvars", {}).items():
        _cmd(world, f"{k} {v}")
    # Disable temporal + noise show flags at the viewport.
    for flag in fixed.get("hidden_showflags", []):
        _cmd(world, f"ShowFlag.{flag} 0")


def _pass_showflags(world, pass_name):
    # Reset to a known baseline, then set the pass-specific flags.
    _cmd(world, "ShowFlag.Wireframe 0")
    _cmd(world, "ShowFlag.Lighting 1")
    if pass_name == "height_wire":
        _cmd(world, "ShowFlag.Wireframe 1")
    elif pass_name == "flat_control":
        _cmd(world, "ShowFlag.Lighting 0")   # unlit: flat splat/control albedo, no shading


def _shot(path, res):
    unreal.AutomationLibrary.take_high_res_screenshot(res[0], res[1], path)


def capture():
    if unreal is None:
        print("[terrain_visual_capture] not in editor; nothing to do")
        return
    with open(VIEWS) as f:
        cfg = json.load(f)
    out = os.environ.get("AC_TERRAIN_VIS_OUT",
                         os.path.join(REPO, "ue", "Saved", "TerrainProof"))
    os.makedirs(out, exist_ok=True)
    world = unreal.EditorLevelLibrary.get_editor_world()
    fixed = cfg["render_fixed"]
    _apply_fixed(world, fixed)

    results = []
    for view in cfg["views"]:
        _cmd(world, "ac.TerrainProofClear")
        _cmd(world, f"ac.TerrainProofSpawn {int(view['center_word'], 16):04X} {view.get('radius', 1)}")
        time.sleep(fixed.get("streaming_settle_seconds", 3.0))
        for pass_name in view["passes"]:
            _pass_showflags(world, pass_name)
            png = os.path.join(out, f"{view['name']}__{pass_name}.png")
            _shot(png, fixed["resolution"])
            results.append({"view": view["name"], "pass": pass_name, "png": png})
            time.sleep(0.5)
    with open(os.path.join(out, "capture_manifest.json"), "w") as f:
        json.dump({"views": cfg["views"], "captures": results}, f, indent=2)
    print(f"[terrain_visual_capture] captured {len(results)} passes -> {out}")


if __name__ == "__main__":
    capture()
