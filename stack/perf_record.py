"""Run an alternating old/new/old/new frame-cost measurement and write one JSON record (#10000).

Against a live PIE session in the running UE editor (fixed camera), this tool:
1. Optionally holds steady scene conditions (noon, clear weather, clouds/cloud shadows/wind off)
   and lifts frame caps (r.VSync 0, t.MaxFPS 0, ac.FrameRateUncapped 1), saving every changed
   CVar first and restoring all of them in a finally block.
2. Reads and records the live conditions from the running game itself: GPU adapter, VRAM and
   driver (from the game log), machine, git commit and clean/dirty state, viewport and render
   resolution, screen percentage, quality tier, upscaler, frame cap/VSync, camera pose, and the
   held time, weather, clouds, cloud shadows and wind.
3. Runs one discarded warm-up lap (old, then new), then `laps` measured alternating laps
   (default 2: old, new, old, new) with `csvprofile`.
4. Computes per-pass medians, per-side run-to-run spread, and new-minus-old deltas, warns when
   a frame cap or VSync limits FrameTime, and writes `<out_dir>/record.json` outside tracked
   repository paths.

No pass/fail thresholds and no frozen format: the report quotes the written record.

    py stack/perf_record.py --old "ac.Foo 0" --new "ac.Foo 1" [--old-label old] [--new-label new]
        [--name topic] [--out DIR] [--seconds 2.0] [--settle 1.5] [--laps 2]
        [--screen-percentage 200] [--no-hold] [--cvar K=V]... [--columns GPU/Basepass,GPUTime]
        [--json]
"""

from __future__ import annotations

import argparse
import datetime
import json
import math
import os
import platform
import re
import shutil
import socket
import statistics
import subprocess
import sys
import tempfile
import time
from pathlib import Path

REPO = Path(__file__).resolve().parents[1]
if str(REPO) not in sys.path:
    sys.path.insert(0, str(REPO))

CORE_COLUMNS = ("FrameTime", "GameThreadTime", "RenderThreadTime", "GPUTime", "RHITTime")
HEADLINE_COLUMNS = ("FrameTime", "GameThreadTime", "RenderThreadTime", "GPUTime", "GPU/Basepass")

QUALITY_TIER_NAMES = {0: "Low", 1: "Medium", 2: "High", 3: "Ultra"}
AA_METHOD_NAMES = {0: "None", 1: "FXAA", 2: "TAA", 3: "MSAA", 4: "TSR"}
COMMON_REFRESH_RATES = (30.0, 60.0, 72.0, 75.0, 90.0, 100.0, 120.0, 144.0, 165.0, 240.0)

SCALABILITY_CVARS = (
    "sg.ViewDistanceQuality",
    "sg.AntiAliasingQuality",
    "sg.ShadowQuality",
    "sg.GlobalIlluminationQuality",
    "sg.ReflectionQuality",
    "sg.PostProcessQuality",
    "sg.TextureQuality",
    "sg.EffectsQuality",
    "sg.FoliageQuality",
    "sg.ShadingQuality",
)

UPSCALER_CVARS = (
    "r.NGX.DLSS.Enable",
    "r.Streamline.DLSSG.Enable",
    "r.Streamline.DLSSG.FramesToGenerate",
    "r.FidelityFX.FSR.Enabled",
    "r.FidelityFX.FSR.QualityMode",
    "r.FidelityFX.FI.Enabled",
    "r.XeSS.Enabled",
    "r.XeSS.Quality",
    "r.XeFG.Enabled",
    "r.XeFG.MaxInterpolatedFrames",
    "r.AntiAliasingMethod",
    "r.TemporalAA.Upsampling",
)

SCENE_HOLD_CVARS = (
    "ac.Native.CaptureDayPhase",
    "ac.Native.CaptureDayGroup",
    "ac.weather.ForceState",
    "ac.weather.Enabled",
    "ac.weather.Quality",
    "ac.Seasons.ForceWinter",
    "ac.Seasons.ForceSpring",
    "ac.Seasons.ForceAutumn",
    "r.VolumetricCloud",
    "ac.Clouds",
    "ac.weather.SkyDriftAmplitude",
    "ac.weather.ForceSkyDrift",
    "ac.weather.ForceSkyCharacter",
    "ac.weather.CloudShadows",
    "ac.weather.ForceWindStrength",
    "ac.weather.ForceWindHeading",
)

FRAME_CAP_CVARS = ("t.MaxFPS", "r.VSync", "ac.FrameRateUncapped")
CAMERA_CVARS = ("ac.CameraPitchOverride", "ac.CameraArmOverrideCm", "ac.CameraShoulder", "ac.CameraFOV")
LABEL_PATTERN = re.compile(r"[A-Za-z0-9][A-Za-z0-9_.-]{0,47}")


class PerfRecordError(RuntimeError):
    """The measurement cannot run or its output is invalid; the message says why."""


# --- pure helpers (offline unit-tested) ---------------------------------------------------


def _write_json_atomic(path: Path, data: dict) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    text = json.dumps(data, indent=2, ensure_ascii=True) + "\n"
    fd, tmp_name = tempfile.mkstemp(prefix=path.name + ".", suffix=".tmp", dir=str(path.parent))
    try:
        with os.fdopen(fd, "w", encoding="ascii") as handle:
            handle.write(text)
        os.replace(tmp_name, path)
    except Exception:
        try:
            os.unlink(tmp_name)
        except OSError:
            pass
        raise


def _repo_roots(repo: Path = REPO) -> list[Path]:
    roots = [repo.resolve()]
    git_marker = repo / ".git"
    if git_marker.is_file():
        text = git_marker.read_text(encoding="utf-8", errors="replace").strip()
        if text.startswith("gitdir:"):
            gitdir = Path(text[len("gitdir:"):].strip())
            if not gitdir.is_absolute():
                gitdir = (repo / gitdir).resolve()
            if gitdir.parent.name == "worktrees":
                roots.append(gitdir.parents[2].resolve())
    return roots


def _is_under(path: Path, ancestor: Path) -> bool:
    target = os.path.normcase(os.path.abspath(str(path)))
    base = os.path.normcase(os.path.abspath(str(ancestor)))
    return target == base or target.startswith(base.rstrip("\\/") + os.sep)


def validate_out_dir(out_dir: Path | str, repo: Path = REPO) -> Path:
    """Resolve out_dir and refuse tracked repository folders so records stay out of git."""
    resolved = Path(out_dir).resolve()
    for root in _repo_roots(repo):
        if _is_under(resolved, root):
            allowed = (root / "out", root / "ue" / "Saved")
            if not any(_is_under(resolved, ok) for ok in allowed):
                raise PerfRecordError(
                    f"output folder {resolved} is inside tracked repository {root}; "
                    "write records under out/, ue/Saved/, or a scratch folder outside git"
                )
    return resolved


def parse_csv(text: str) -> dict[str, list[float | None]]:
    """Parse a UE csvprofile file into {column_name: [per-frame float or None]}."""
    lines = [line for line in text.splitlines() if line.strip()]
    if not lines:
        return {}
    meta_index = next((i for i, line in enumerate(lines) if line.startswith("[")), len(lines))
    meta = lines[meta_index].split(",") if meta_index < len(lines) else []
    header_at_end = (
        "[HasHeaderRowAtEnd]" in meta
        and meta[meta.index("[HasHeaderRowAtEnd]") + 1:][:1] == ["1"]
    )
    if header_at_end:
        header = lines[meta_index - 1].split(",")
        rows = lines[1:meta_index - 1]
    else:
        header = lines[0].split(",")
        rows = lines[1:meta_index]
    columns: dict[str, list[float | None]] = {name: [] for name in header if name}
    for row in rows:
        cells = row.split(",")
        for index, name in enumerate(header):
            if not name:
                continue
            value: float | None = None
            if index < len(cells) and cells[index]:
                try:
                    value = float(cells[index])
                except ValueError:
                    value = None
            columns[name].append(value)
    return columns


def parse_cvar_output(text: str, name: str) -> str | None:
    """Extract the value from UE console echo ('name = \"value\"'), or None if absent."""
    if not text:
        return None
    pattern = re.compile(re.escape(name) + r'\s*=\s*"([^"]*)"', re.IGNORECASE)
    match = pattern.search(str(text))
    if match:
        return match.group(1)
    fallback = re.compile(re.escape(name) + r"\s*=\s*(\S+)", re.IGNORECASE)
    match = fallback.search(str(text))
    return match.group(1) if match else None


def _as_float(value: str | float | int | None) -> float | None:
    if value is None or isinstance(value, bool):
        return None
    try:
        parsed = float(value)
    except (TypeError, ValueError):
        return None
    return parsed if math.isfinite(parsed) else None


def _as_int(value: str | float | int | None) -> int | None:
    parsed = _as_float(value)
    return int(round(parsed)) if parsed is not None else None


def parse_game_log_gpu(log_text: str) -> dict:
    """Extract the chosen GPU adapter, VRAM, driver version/date, and host metadata from a UE log."""
    adapters: dict[tuple[str, int], dict] = {}
    current_key: tuple[str, int] | None = None
    chosen_d3d12: int | None = None
    chosen_d3d11: int | None = None
    preflight_adapters: dict[str, dict] = {}
    chosen_preflight_name: str | None = None
    csv_meta: dict[str, str] = {}

    found_re = re.compile(r"Log(D3D12|D3D11)RHI:\s+Found \1 adapter (\d+):\s+(.+?)\s+\(VendorId:", re.IGNORECASE)
    mem_re = re.compile(
        r"Adapter has (\d+)MB of dedicated video memory,\s*(\d+)MB of dedicated system memory,"
        r"\s*and\s*(\d+)MB of shared system memory",
        re.IGNORECASE,
    )
    driver_re = re.compile(r"Driver Version:\s+(.+)", re.IGNORECASE)
    date_re = re.compile(r"Driver Date:\s+(.+)", re.IGNORECASE)
    chosen12_re = re.compile(r"LogD3D12RHI:\s+Chosen D3D12 Adapter Id\s*=\s*(\d+)", re.IGNORECASE)
    chosen11_re = re.compile(r"LogD3D11RHI:\s+Chosen D3D11 Adapter[:\s=]+(\d+)", re.IGNORECASE)
    preflight_re = re.compile(
        r"LogMattekarGpuPreflight:\s+GPU:\s+adapter='([^']+)'\s+vendor=(\S+)\s+driver=(\S+)",
        re.IGNORECASE,
    )
    preflight_passed_re = re.compile(
        r"LogMattekarGpuPreflight:\s+Display:\s+GPU check passed:\s+(.+)",
        re.IGNORECASE,
    )
    preflight_unconfirmed_re = re.compile(
        r"LogMattekarGpuPreflight:\s+Display:\s+GPU check could not confirm .+? on (.+?);\s+the engine decides",
        re.IGNORECASE,
    )
    meta_re = re.compile(r'LogCsvProfiler:\s+Display:\s+Metadata set\s*:\s*(\w+)="([^"]*)"')

    for raw_line in log_text.splitlines():
        line = raw_line.strip()
        if not line:
            continue
        m_meta = meta_re.search(line)
        if m_meta:
            csv_meta[m_meta.group(1).lower()] = m_meta.group(2).strip()
            continue
        m_found = found_re.search(line)
        if m_found:
            rhi = m_found.group(1).upper()
            adapter_id = int(m_found.group(2))
            current_key = (rhi, adapter_id)
            adapters[current_key] = {
                "adapter": m_found.group(3).strip(),
                "rhi": rhi,
                "adapter_id": adapter_id,
                "dedicated_video_memory_mb": None,
                "dedicated_video_memory_gib": None,
                "shared_system_memory_mb": None,
                "driver_version": None,
                "driver_internal": None,
                "driver_date": None,
            }
            continue
        m_chosen12 = chosen12_re.search(line)
        if m_chosen12:
            chosen_d3d12 = int(m_chosen12.group(1))
            current_key = None
            continue
        m_chosen11 = chosen11_re.search(line)
        if m_chosen11:
            chosen_d3d11 = int(m_chosen11.group(1))
            current_key = None
            continue
        m_pre = preflight_re.search(line)
        if m_pre:
            adapter_name = m_pre.group(1).strip()
            preflight_adapters[adapter_name] = {
                "adapter": adapter_name,
                "rhi": None,
                "adapter_id": None,
                "dedicated_video_memory_mb": None,
                "dedicated_video_memory_gib": None,
                "shared_system_memory_mb": None,
                "driver_version": m_pre.group(3).strip(),
                "driver_internal": m_pre.group(3).strip(),
                "driver_date": None,
            }
            continue
        m_pre_passed = preflight_passed_re.search(line)
        if m_pre_passed:
            chosen_preflight_name = m_pre_passed.group(1).strip()
            continue
        m_pre_unconfirmed = preflight_unconfirmed_re.search(line)
        if m_pre_unconfirmed:
            chosen_preflight_name = m_pre_unconfirmed.group(1).strip()
            continue
        if current_key is not None and current_key in adapters:
            if not re.match(r"Log(D3D12|D3D11)RHI:", line, re.IGNORECASE):
                current_key = None
                continue
            entry = adapters[current_key]
            m_mem = mem_re.search(line)
            if m_mem:
                vram_mb = int(m_mem.group(1))
                entry["dedicated_video_memory_mb"] = vram_mb
                entry["dedicated_video_memory_gib"] = round(vram_mb / 1024.0, 2)
                entry["shared_system_memory_mb"] = int(m_mem.group(3))
                continue
            m_drv = driver_re.search(line)
            if m_drv:
                raw_drv = m_drv.group(1).strip()
                internal = re.search(r"internal:([^,)\s]+)", raw_drv)
                entry["driver_internal"] = internal.group(1) if internal else None
                entry["driver_version"] = raw_drv.split(" (internal:", 1)[0].strip()
                continue
            m_date = date_re.search(line)
            if m_date:
                entry["driver_date"] = m_date.group(1).strip()

    chosen: dict | None = None
    if chosen_d3d12 is not None and ("D3D12", chosen_d3d12) in adapters:
        chosen = adapters[("D3D12", chosen_d3d12)]
    elif chosen_d3d11 is not None and ("D3D11", chosen_d3d11) in adapters:
        chosen = adapters[("D3D11", chosen_d3d11)]
    elif adapters:
        # Pick the first discrete adapter (non-zero VRAM) if no Chosen line appeared yet.
        non_zero = [a for a in adapters.values() if (a.get("dedicated_video_memory_mb") or 0) > 0]
        chosen = non_zero[0] if non_zero else next(iter(adapters.values()))
    elif chosen_preflight_name is not None:
        chosen = preflight_adapters.get(chosen_preflight_name) or {
            "adapter": chosen_preflight_name,
            "rhi": None,
            "adapter_id": None,
            "dedicated_video_memory_mb": None,
            "dedicated_video_memory_gib": None,
            "shared_system_memory_mb": None,
            "driver_version": None,
            "driver_internal": None,
            "driver_date": None,
        }
    else:
        chosen = {
            "adapter": None,
            "rhi": None,
            "adapter_id": None,
            "dedicated_video_memory_mb": None,
            "dedicated_video_memory_gib": None,
            "shared_system_memory_mb": None,
            "driver_version": None,
            "driver_internal": None,
            "driver_date": None,
        }
    return {"gpu": chosen, "log_metadata": csv_meta}


def infer_quality_tier(scalability: dict[str, str | None], weather_quality: str | None = None,
                       look: str | None = None) -> dict:
    """Summarize UE sg.* scalability groups into Low/Medium/High/Ultra/Custom."""
    levels = {k: _as_int(v) for k, v in scalability.items() if _as_int(v) is not None}
    unique = set(levels.values())
    if len(unique) == 1:
        only = next(iter(unique))
        name = QUALITY_TIER_NAMES.get(only, f"Level {only}")
    elif unique:
        name = "Custom"
    else:
        name = "Unknown"
    return {
        "name": name,
        "look": look,
        "weather_quality": _as_int(weather_quality),
        "scalability": levels,
    }


def infer_upscaler(raw: dict[str, str | None]) -> dict:
    """Identify the active upscaler, AA method, and frame generation mode from queried CVars."""
    dlss = _as_int(raw.get("r.NGX.DLSS.Enable"))
    fsr = _as_int(raw.get("r.FidelityFX.FSR.Enabled"))
    xess = _as_int(raw.get("r.XeSS.Enabled"))
    aa_num = _as_int(raw.get("r.AntiAliasingMethod"))
    aa_name = AA_METHOD_NAMES.get(aa_num, str(aa_num)) if aa_num is not None else "Unknown"

    if aa_num == 0:
        flags = []
        if dlss == 1:
            flags.append("DLSS")
        if fsr == 1:
            flags.append("FSR")
        if xess == 1:
            flags.append("XeSS")
        active = f"None (AA off; {', '.join(flags)} CVar=1)" if flags else "None"
    elif dlss == 1:
        active = "DLSS"
    elif fsr == 1:
        mode = _as_int(raw.get("r.FidelityFX.FSR.QualityMode"))
        active = f"FSR (mode {mode})" if mode is not None else "FSR"
    elif xess == 1:
        mode = _as_int(raw.get("r.XeSS.Quality"))
        active = f"XeSS (quality {mode})" if mode is not None else "XeSS"
    else:
        active = aa_name

    dlssg = _as_int(raw.get("r.Streamline.DLSSG.Enable"))
    fsr_fi = _as_int(raw.get("r.FidelityFX.FI.Enabled"))
    xefg = _as_int(raw.get("r.XeFG.Enabled"))
    if dlssg == 1:
        frames = _as_int(raw.get("r.Streamline.DLSSG.FramesToGenerate"))
        frame_gen = f"DLSS-FG ({frames}x)" if frames else "DLSS-FG"
    elif fsr_fi == 1:
        frame_gen = "FSR-FI"
    elif xefg == 1:
        frames = _as_int(raw.get("r.XeFG.MaxInterpolatedFrames"))
        frame_gen = f"XeFG ({frames})" if frames else "XeFG"
    else:
        frame_gen = "Off"

    return {
        "active": active,
        "frame_generation": frame_gen,
        "aa_method": aa_name,
        "raw": {k: v for k, v in raw.items() if v is not None},
    }


def _percentile(values: list[float], share: float) -> float:
    ordered = sorted(values)
    return ordered[max(0, math.ceil(share * len(ordered)) - 1)]


def summarize_csv_columns(columns: dict[str, list[float | None]],
                          extra_columns: tuple[str, ...] = ()) -> dict[str, dict]:
    """Per-column {median_ms, p95_ms, p05_ms, frames} for core, GPU/*, and requested columns."""
    wanted: list[str] = []
    for name in (*CORE_COLUMNS, *extra_columns):
        if name in columns and name not in wanted:
            wanted.append(name)
    for name in sorted(columns):
        if name.startswith("GPU/") and name not in wanted:
            wanted.append(name)
    summary: dict[str, dict] = {}
    for name in wanted:
        values = [v for v in columns[name] if v is not None and math.isfinite(v)]
        if not values:
            continue
        summary[name] = {
            "median_ms": round(statistics.median(values), 3),
            "p05_ms": round(_percentile(values, 0.05), 3),
            "p95_ms": round(_percentile(values, 0.95), 3),
            "frames": len(values),
        }
    return summary


def detect_frame_cap(runs: list[dict], frame_cap_cvars: dict) -> list[str]:
    """Warn when VSync, t.MaxFPS, or measured FrameTime clustering indicates a frame cap.

    Catches both configured caps (r.VSync=1, t.MaxFPS>0) and external/DWM/editor caps where
    FrameTime pins at a refresh period (e.g. 16.667 ms at 60 Hz) well above GPUTime/CPU times.
    """
    warnings: list[str] = []
    vsync = _as_int(frame_cap_cvars.get("vsync"))
    max_fps = _as_float(frame_cap_cvars.get("max_fps"))
    if vsync is not None and vsync != 0:
        warnings.append(
            f"VSync is enabled (r.VSync={vsync}): FrameTime is limited by display sync; "
            "use GPUTime and GPU/* pass times instead."
        )
    if max_fps is not None and max_fps > 0.0:
        warnings.append(
            f"Frame cap is active (t.MaxFPS={max_fps:g}, ~{1000.0 / max_fps:.3f} ms): "
            "FrameTime may be capped; check GPUTime and GPU/* pass times."
        )

    capped_runs: list[str] = []
    target_periods = [1000.0 / rate for rate in COMMON_REFRESH_RATES]
    if max_fps is not None and max_fps > 0.0:
        target_periods.append(1000.0 / max_fps)

    for run in runs:
        frame_values = run.get("_frame_values") or []
        stats = run.get("stats") or {}
        if len(frame_values) < 5 or "FrameTime" not in stats:
            continue
        frame_med = stats["FrameTime"]["median_ms"]
        work_candidates = [
            stats[col]["median_ms"]
            for col in ("GPUTime", "GameThreadTime", "RenderThreadTime")
            if col in stats
        ]
        if not work_candidates:
            continue
        work_med = max(work_candidates)
        gpu_med = stats["GPUTime"]["median_ms"] if "GPUTime" in stats else None
        slack = frame_med - work_med
        if slack < 1.0:
            continue
        close_share = sum(1 for v in frame_values if abs(v - frame_med) <= 0.35) / len(frame_values)
        spread_90 = stats["FrameTime"]["p95_ms"] - stats["FrameTime"]["p05_ms"]
        near_refresh = any(abs(frame_med - period) <= 0.35 for period in target_periods)
        tight_cap = (
            slack >= 1.5
            and work_med > 0.0
            and frame_med >= work_med * 1.10
            and (close_share >= 0.50 or spread_90 <= 1.0)
        )
        refresh_cap = near_refresh and slack >= 1.0 and (close_share >= 0.45 or spread_90 <= 1.2)
        if tight_cap or refresh_cap:
            fps = 1000.0 / frame_med if frame_med > 0 else 0.0
            gpu_note = f", GPUTime {gpu_med:.3f} ms" if gpu_med is not None else ""
            capped_runs.append(
                f"{run['side']} lap {run['lap']}: FrameTime {frame_med:.3f} ms (~{fps:.1f} fps) "
                f"vs max thread {work_med:.3f} ms{gpu_note}"
            )

    if capped_runs:
        sample = "; ".join(capped_runs[:2])
        suffix = f" (+{len(capped_runs) - 2} more)" if len(capped_runs) > 2 else ""
        warnings.append(
            f"FrameTime appears capped or VSync-limited ({sample}{suffix}): "
            "FrameTime is not usable for comparison; use GPUTime and GPU/* pass times instead."
        )
    return warnings


def aggregate_sides(runs: list[dict], old_label: str, new_label: str) -> tuple[dict, dict]:
    """Compute per-side run medians, overall median, run-to-run spread, and new-minus-old delta."""
    by_side: dict[str, list[dict]] = {old_label: [], new_label: []}
    for run in runs:
        if run["side"] in by_side:
            by_side[run["side"]].append(run)

    all_metrics: list[str] = []
    for run in runs:
        for metric in run.get("stats", {}):
            if metric not in all_metrics:
                all_metrics.append(metric)

    sides_out: dict[str, dict[str, dict]] = {old_label: {}, new_label: {}}
    for side, side_runs in by_side.items():
        for metric in all_metrics:
            medians = [r["stats"][metric]["median_ms"] for r in side_runs if metric in r["stats"]]
            if not medians:
                continue
            sides_out[side][metric] = {
                "runs_ms": [round(m, 3) for m in medians],
                "median_ms": round(statistics.median(medians), 3),
                "spread_ms": round(max(medians) - min(medians), 3),
            }

    deltas: dict[str, dict] = {}
    for metric in all_metrics:
        old_entry = sides_out[old_label].get(metric)
        new_entry = sides_out[new_label].get(metric)
        if old_entry and new_entry:
            diff = round(new_entry["median_ms"] - old_entry["median_ms"], 3)
            pct = round(100.0 * diff / old_entry["median_ms"], 2) if old_entry["median_ms"] > 0 else None
            deltas[metric] = {"delta_ms": diff, "delta_pct": pct}
    return sides_out, deltas


def select_headline_metrics(sides: dict, deltas: dict, old_label: str, new_label: str,
                            requested_columns: tuple[str, ...] = ()) -> list[str]:
    """Pick the compact set of passes for the MCP summary: core + Basepass + requested + top GPU deltas."""
    available = set(sides.get(old_label, {})) | set(sides.get(new_label, {}))
    chosen: list[str] = []
    for col in (*HEADLINE_COLUMNS, *requested_columns):
        if col in available and col not in chosen:
            chosen.append(col)
    gpu_passes = [
        col for col in deltas
        if col.startswith("GPU/") and col not in chosen
    ]
    gpu_passes.sort(key=lambda col: abs(deltas[col]["delta_ms"]), reverse=True)
    for col in gpu_passes[:5]:
        chosen.append(col)
    return chosen


def format_summary(record: dict) -> str:
    """One concise quotable block naming hardware, conditions, headline passes, and warnings."""
    cond = record["conditions"]
    gpu = cond.get("gpu") or {}
    res = cond.get("resolution") or {}
    vp = res.get("viewport_px")
    vp_text = f"{vp[0]}x{vp[1]}" if isinstance(vp, list) and len(vp) == 2 else "unknown"
    sp = res.get("screen_percentage")
    sp_text = f"@{sp:g}%" if sp is not None else ""
    render = res.get("render_px")
    render_text = f" ({render[0]}x{render[1]} render)" if isinstance(render, list) and len(render) == 2 else ""
    vram = f" {gpu['dedicated_video_memory_mb']}MB" if gpu.get("dedicated_video_memory_mb") is not None else ""
    drv = f" drv {gpu['driver_version']}" if gpu.get("driver_version") else ""
    git = cond.get("git") or {}
    dirty = "clean" if git.get("clean") else "dirty"
    old_label, new_label = record["old_label"], record["new_label"]

    lines = [
        f"{gpu.get('adapter') or 'unknown GPU'}{vram}{drv} | {cond.get('machine')} | "
        f"{git.get('short_commit') or '?'} ({dirty}) | "
        f"{vp_text}{sp_text}{render_text} | tier {cond.get('tier', {}).get('name')} | "
        f"upscaler {cond.get('upscaler', {}).get('active')}"
    ]
    for metric in record.get("headline_metrics", ()):
        o = record["sides"][old_label].get(metric)
        n = record["sides"][new_label].get(metric)
        d = record["delta"].get(metric)
        if not (o and n and d):
            continue
        pct = f" ({d['delta_pct']:+.1f}%)" if d.get("delta_pct") is not None else ""
        lines.append(
            f"  {metric}: {old_label} {o['median_ms']:.3f} ms (spread {o['spread_ms']:.3f}) -> "
            f"{new_label} {n['median_ms']:.3f} ms (spread {n['spread_ms']:.3f}), "
            f"delta {d['delta_ms']:+.3f} ms{pct}"
        )
    for warning in record.get("warnings", ()):
        lines.append(f"  WARNING: {warning}")
    return "\n".join(lines)


# --- live editor helpers ------------------------------------------------------------------


def _normalize_commands(commands: str | list[str] | tuple[str, ...], role: str) -> list[str]:
    if isinstance(commands, str):
        items = [commands.strip()] if commands.strip() else []
    elif isinstance(commands, (list, tuple)):
        items = [str(item).strip() for item in commands if str(item).strip()]
    else:
        items = []
    if not items:
        raise PerfRecordError(f"{role} must provide at least one non-empty console command")
    return items


def _validate_label(label: str, role: str) -> str:
    if not isinstance(label, str) or not LABEL_PATTERN.fullmatch(label):
        raise PerfRecordError(f"{role} {label!r} must be 1-48 ASCII letters, digits, '.', '_' or '-'")
    return label


def _git_state(repo: Path = REPO) -> dict:
    def run_git(*args: str) -> str | None:
        try:
            proc = subprocess.run(
                ["git", "-C", str(repo), *args],
                stdin=subprocess.DEVNULL,
                capture_output=True,
                text=True,
                timeout=15,
            )
            return proc.stdout.strip() if proc.returncode == 0 else None
        except (OSError, subprocess.TimeoutExpired):
            return None

    commit = run_git("rev-parse", "HEAD")
    branch = run_git("rev-parse", "--abbrev-ref", "HEAD")
    status = run_git("status", "--porcelain")
    dirty_lines = [line for line in (status or "").splitlines() if line.strip()]
    return {
        "commit": commit,
        "short_commit": commit[:10] if commit else None,
        "branch": branch,
        "clean": (status == "") if status is not None else None,
        "dirty_count": len(dirty_lines) if status is not None else None,
    }


def _exec_console(bridge, command: str) -> str:
    out = bridge.exec_console(command)
    return str(out.get("returnValue", "") if isinstance(out, dict) else out)


def _query_cvar(bridge, name: str) -> str | None:
    try:
        return parse_cvar_output(_exec_console(bridge, name), name)
    except Exception:
        return None


def _query_viewport_px(bridge) -> list[int] | None:
    try:
        listed = bridge.call_mcp_tool("ac_ui", {"action": "list"})
        if isinstance(listed, dict):
            vp = listed.get("viewport_px")
            if isinstance(vp, (list, tuple)) and len(vp) == 2 and vp[0] and vp[1]:
                return [int(vp[0]), int(vp[1])]
    except Exception:
        pass
    try:
        out = _exec_console(
            bridge,
            "py import unreal as u; "
            "w=u.get_editor_subsystem(u.UnrealEditorSubsystem).get_game_world(); "
            "pc=u.GameplayStatics.get_player_controller(w,0) if w else None; "
            "vp=pc.get_viewport_size() if pc else (0,0); "
            "print(f'AC_PERF_VP={int(vp[0])}x{int(vp[1])}')",
        )
        match = re.search(r"AC_PERF_VP=(\d+)x(\d+)", out)
        if match and int(match.group(1)) > 0 and int(match.group(2)) > 0:
            return [int(match.group(1)), int(match.group(2))]
    except Exception:
        pass
    return None


def _query_camera(bridge) -> dict:
    camera: dict = {}
    try:
        bookmark = _exec_console(bridge, "ac.Cine.Bookmark").strip()
        if bookmark:
            prefix = "AC_CINE_BOOKMARK "
            if bookmark.startswith(prefix):
                try:
                    camera["bookmark"] = json.loads(bookmark[len(prefix):])
                except json.JSONDecodeError:
                    camera["bookmark"] = bookmark[:800]
            else:
                camera["bookmark"] = bookmark[:800]
    except Exception:
        pass
    overrides = {}
    for name in CAMERA_CVARS:
        val = _query_cvar(bridge, name)
        if val is not None:
            overrides[name] = _as_float(val) if _as_float(val) is not None else val
    if overrides:
        camera["cvars"] = overrides
    return camera


def _query_look(bridge) -> str | None:
    try:
        text = _exec_console(bridge, "ac.Look").strip()
        if not text:
            return None
        match = re.search(r"\blook=(\S+)", text)
        return match.group(1) if match else text.splitlines()[0][:200]
    except Exception:
        return None


def collect_conditions(bridge, *, log_path: Path | None = None, repo: Path = REPO) -> tuple[dict, list[str]]:
    """Read live GPU, machine, git, resolution, tier, upscaler, cap, scene holds, and camera."""
    warnings: list[str] = []
    resolved_log = Path(log_path) if log_path is not None else (repo / "ue" / "Saved" / "Logs" / "Mattekar.log")
    if resolved_log.is_file():
        log_info = parse_game_log_gpu(resolved_log.read_text(encoding="utf-8", errors="replace"))
    else:
        log_info = parse_game_log_gpu("")
        warnings.append(f"game log not found at {resolved_log}; GPU card, memory and driver could not be read")
    gpu = log_info["gpu"]
    if not gpu.get("adapter"):
        warnings.append(f"no GPU adapter entry found in {resolved_log}")

    viewport_px = _query_viewport_px(bridge)
    screen_pct = _as_float(_query_cvar(bridge, "r.ScreenPercentage"))
    render_px = (
        [int(round(viewport_px[0] * screen_pct / 100.0)), int(round(viewport_px[1] * screen_pct / 100.0))]
        if viewport_px and screen_pct
        else None
    )

    scalability_raw = {name: _query_cvar(bridge, name) for name in SCALABILITY_CVARS}
    weather_quality = _query_cvar(bridge, "ac.weather.Quality")
    tier = infer_quality_tier(scalability_raw, weather_quality=weather_quality, look=_query_look(bridge))

    upscaler_raw = {name: _query_cvar(bridge, name) for name in UPSCALER_CVARS}
    upscaler = infer_upscaler(upscaler_raw)

    frame_cap = {
        "max_fps": _as_float(_query_cvar(bridge, "t.MaxFPS")),
        "vsync": _as_int(_query_cvar(bridge, "r.VSync")),
        "uncapped_cvar": _as_int(_query_cvar(bridge, "ac.FrameRateUncapped")),
    }

    scene_raw = {name: _query_cvar(bridge, name) for name in SCENE_HOLD_CVARS}
    held = {
        "time": {
            "day_phase": _as_float(scene_raw.get("ac.Native.CaptureDayPhase")),
            "day_group": _as_int(scene_raw.get("ac.Native.CaptureDayGroup")),
        },
        "weather": {
            "force_state": _as_int(scene_raw.get("ac.weather.ForceState")),
            "enabled": _as_int(scene_raw.get("ac.weather.Enabled")),
            "quality": _as_int(scene_raw.get("ac.weather.Quality")),
            "seasons": {
                "winter": _as_int(scene_raw.get("ac.Seasons.ForceWinter")),
                "spring": _as_int(scene_raw.get("ac.Seasons.ForceSpring")),
                "autumn": _as_int(scene_raw.get("ac.Seasons.ForceAutumn")),
            },
        },
        "clouds": {
            "volumetric_cloud": _as_int(scene_raw.get("r.VolumetricCloud")),
            "ac_clouds": _as_int(scene_raw.get("ac.Clouds")),
            "sky_drift_amplitude": _as_float(scene_raw.get("ac.weather.SkyDriftAmplitude")),
            "force_sky_drift": _as_float(scene_raw.get("ac.weather.ForceSkyDrift")),
            "force_sky_character": _as_float(scene_raw.get("ac.weather.ForceSkyCharacter")),
        },
        "cloud_shadows": {
            "enabled": _as_int(scene_raw.get("ac.weather.CloudShadows")),
        },
        "wind": {
            "force_strength": _as_float(scene_raw.get("ac.weather.ForceWindStrength")),
            "force_heading": _as_float(scene_raw.get("ac.weather.ForceWindHeading")),
        },
    }

    conditions = {
        "machine": socket.gethostname(),
        "os": log_info["log_metadata"].get("os") or platform.platform(),
        "cpu": log_info["log_metadata"].get("cpu"),
        "gpu": gpu,
        "game_log": str(resolved_log),
        "git": _git_state(repo),
        "resolution": {
            "viewport_px": viewport_px,
            "screen_percentage": screen_pct,
            "render_px": render_px,
        },
        "tier": tier,
        "upscaler": upscaler,
        "frame_cap": frame_cap,
        "held": held,
        "camera": _query_camera(bridge),
    }
    return conditions, warnings


def _wait_for_csv(csv_dir: Path, filename: str, timeout_s: float = 60.0) -> Path:
    deadline = time.monotonic() + timeout_s
    while time.monotonic() < deadline:
        matches = list(csv_dir.rglob(filename)) if csv_dir.is_dir() else []
        for path in matches:
            try:
                tail = path.read_bytes()[-4096:]
            except OSError:
                continue
            if b"[HasHeaderRowAtEnd]" in tail or b"[endtimestamp]" in tail:
                return path
        time.sleep(0.3)
    raise PerfRecordError(f"csvprofile file {filename} did not finish writing under {csv_dir} within {timeout_s:g} s")


def _move_with_retry(src: Path, dst: Path, attempts: int = 10, delay_s: float = 0.2) -> None:
    """Move a finished csvprofile file, riding out UE closing its file handle on Windows."""
    for attempt in range(attempts):
        try:
            shutil.move(str(src), str(dst))
            return
        except PermissionError:
            if attempt == attempts - 1:
                raise
            time.sleep(delay_s)


def _capture_csv(bridge, csv_dir: Path, stem: str, seconds: float) -> Path:
    filename = f"{stem}.csv"
    if csv_dir.is_dir():
        for stale in csv_dir.rglob(filename):
            try:
                stale.unlink()
            except OSError:
                pass
    _exec_console(bridge, f"csvprofile startfile={filename}")
    _exec_console(bridge, "csvprofile start")
    try:
        time.sleep(seconds)
    finally:
        _exec_console(bridge, "csvprofile stop")
    return _wait_for_csv(csv_dir, filename)


CVAR_NAME_PATTERN = re.compile(r"[A-Za-z][A-Za-z0-9_]*(?:\.[A-Za-z0-9_]+)+")


def _apply_cvars_with_save(bridge, target_cvars: dict[str, str],
                           saved: list[tuple[str, str]]) -> None:
    seen = {name.lower() for name, _ in saved}
    for name, value in target_cvars.items():
        if name.lower() not in seen:
            prior = _query_cvar(bridge, name)
            if prior is None:
                raise PerfRecordError(
                    f"could not read current value of CVar {name!r} before changing it; "
                    "refusing to alter a CVar that cannot be restored"
                )
            saved.append((name, prior))
            seen.add(name.lower())
        _exec_console(bridge, f"{name} {value}")


def _snapshot_command_cvars(bridge, commands: list[str],
                            saved: list[tuple[str, str]]) -> None:
    """Snapshot direct CVar flips ('cvar.name value') in old/new commands; fail closed if unreadable."""
    seen = {name.lower() for name, _ in saved}
    for command in commands:
        parts = command.strip().split()
        if len(parts) != 2:
            continue
        candidate = parts[0]
        if candidate.lower() in seen or not CVAR_NAME_PATTERN.fullmatch(candidate):
            continue
        prior = _query_cvar(bridge, candidate)
        if prior is None:
            raise PerfRecordError(
                f"could not read current value of CVar {candidate!r} before flipping it in "
                f"{command!r}; refusing to alter a CVar that cannot be restored"
            )
        saved.append((candidate, prior))
        seen.add(candidate.lower())


def measure_perf(
    old_commands: str | list[str],
    new_commands: str | list[str],
    *,
    old_label: str = "old",
    new_label: str = "new",
    name: str = "ab",
    out_dir: Path | str | None = None,
    seconds: float = 2.0,
    settle_s: float = 1.5,
    warmup_seconds: float = 0.5,
    warmup_settle_s: float = 1.5,
    laps: int = 2,
    hold_scene: bool = True,
    uncap: bool = True,
    phase: float = 0.5625,
    day_group: int = 0,
    weather: int = 0,
    clouds: int = 0,
    cloud_shadows: int = 0,
    wind: float = 0.0,
    screen_percentage: float | None = None,
    cvars: dict[str, str | int | float] | None = None,
    setup: list[str] | None = None,
    teardown: list[str] | None = None,
    columns: list[str] | tuple[str, ...] = (),
    log_path: Path | str | None = None,
    host: str = "127.0.0.1",
    port: int | None = None,
    bridge=None,
    repo: Path = REPO,
    csv_dir: Path | None = None,
) -> dict:
    """Run an alternating old/new/old/new comparison after a discarded warm-up lap and write record.json."""
    old_cmds = _normalize_commands(old_commands, "old_commands")
    new_cmds = _normalize_commands(new_commands, "new_commands")
    old_label = _validate_label(old_label, "old_label")
    new_label = _validate_label(new_label, "new_label")
    if old_label.lower() == new_label.lower():
        raise PerfRecordError("old_label and new_label must differ")
    safe_name = _validate_label(name, "name")
    if laps < 2 or laps > 20:
        raise PerfRecordError("laps must be between 2 and 20 (2 gives old/new/old/new)")
    if seconds <= 0 or warmup_seconds <= 0 or settle_s < 0 or warmup_settle_s < 0:
        raise PerfRecordError("seconds and warmup_seconds must be positive; settle times must be non-negative")

    stamp = datetime.datetime.now().strftime("%Y%m%d-%H%M%S")
    target_out = validate_out_dir(
        out_dir if out_dir is not None else (repo / "out" / "perf-records" / f"{stamp}_{safe_name}"),
        repo=repo,
    )
    extra_columns = tuple(str(c).strip() for c in columns if str(c).strip())

    if bridge is None:
        from tools.harness.editor_bridge import EditorBridge, EditorBridgeError
        bridge = EditorBridge(host=host, port=port)
        try:
            bridge.connect()
        except (OSError, EditorBridgeError) as exc:
            raise PerfRecordError(
                f"editor bridge unreachable at {bridge.host}:{bridge.port} ({exc}); launch the editor first"
            ) from exc

    if not bridge.is_pie_running():
        raise PerfRecordError("PIE is not running; start PIE and pose the fixed camera first")

    active_csv_dir = csv_dir if csv_dir is not None else (repo / "ue" / "Saved" / "Profiling" / "CSV")
    target_out.mkdir(parents=True, exist_ok=True)

    desired_cvars: dict[str, str] = {"r.GPUCsvStatsEnabled": "1"}
    if uncap:
        desired_cvars.update({"r.VSync": "0", "t.MaxFPS": "0", "ac.FrameRateUncapped": "1"})
    if hold_scene:
        desired_cvars.update({
            "ac.Native.CaptureDayPhase": f"{float(phase):.5f}",
            "ac.Native.CaptureDayGroup": str(int(day_group)),
            "ac.weather.ForceState": str(int(weather)),
            "r.VolumetricCloud": str(int(clouds)),
            "ac.Clouds": str(int(clouds)),
            "ac.weather.SkyDriftAmplitude": "0",
            "ac.weather.CloudShadows": str(int(cloud_shadows)),
            "ac.weather.ForceWindStrength": f"{float(wind):g}",
        })
    if screen_percentage is not None:
        if float(screen_percentage) <= 0:
            raise PerfRecordError("screen_percentage must be positive")
        desired_cvars["r.ScreenPercentage"] = f"{float(screen_percentage):g}"
    if cvars:
        for k, v in cvars.items():
            desired_cvars[str(k)] = str(v)

    saved_cvars: list[tuple[str, str]] = []
    restore_errors: list[str] = []
    measured_runs: list[dict] = []
    warmup_runs: list[dict] = []
    conditions: dict = {}
    warnings: list[str] = []
    side_commands = {old_label: old_cmds, new_label: new_cmds}
    tag_prefix = f"pr_{stamp}_{os.getpid()}"

    try:
        for cmd in (setup or ()):
            _exec_console(bridge, cmd)
        _apply_cvars_with_save(bridge, desired_cvars, saved_cvars)
        _snapshot_command_cvars(bridge, [*old_cmds, *new_cmds], saved_cvars)
        conditions, cond_warnings = collect_conditions(bridge, log_path=log_path, repo=repo)
        warnings.extend(cond_warnings)

        # Discarded warm-up lap: old, then new.
        for side in (old_label, new_label):
            for cmd in side_commands[side]:
                _exec_console(bridge, cmd)
            if warmup_settle_s > 0:
                time.sleep(warmup_settle_s)
            warm_path = _capture_csv(bridge, active_csv_dir, f"{tag_prefix}_warmup_{side}", warmup_seconds)
            try:
                warm_cols = parse_csv(warm_path.read_text(encoding="utf-8", errors="replace"))
                warm_stats = summarize_csv_columns(warm_cols, extra_columns)
            finally:
                try:
                    warm_path.unlink()
                except OSError:
                    pass
            warmup_runs.append({
                "side": side,
                "discarded": True,
                "frames": (warm_stats.get("FrameTime") or {}).get("frames", 0),
                "gpu_median_ms": (warm_stats.get("GPUTime") or {}).get("median_ms"),
            })

        # Measured laps: old / new / old / new ...
        for lap in range(1, laps + 1):
            for side in (old_label, new_label):
                for cmd in side_commands[side]:
                    _exec_console(bridge, cmd)
                if settle_s > 0:
                    time.sleep(settle_s)
                stem = f"{tag_prefix}_{side}_lap{lap}"
                src_csv = _capture_csv(bridge, active_csv_dir, stem, seconds)
                dst_csv = target_out / f"{side}_lap{lap}.csv"
                _move_with_retry(src_csv, dst_csv)
                parsed = parse_csv(dst_csv.read_text(encoding="utf-8", errors="replace"))
                stats = summarize_csv_columns(parsed, extra_columns)
                if not stats or "FrameTime" not in stats:
                    raise PerfRecordError(f"{dst_csv.name} has no FrameTime rows")
                frame_values = [v for v in parsed.get("FrameTime", []) if v is not None and math.isfinite(v)]
                measured_runs.append({
                    "lap": lap,
                    "side": side,
                    "csv": dst_csv.name,
                    "frames": stats["FrameTime"]["frames"],
                    "stats": stats,
                    "_frame_values": frame_values,
                })
    finally:
        for cmd in (teardown or ()):
            try:
                _exec_console(bridge, cmd)
            except Exception as exc:
                restore_errors.append(f"teardown {cmd!r}: {exc}")
        for cvar_name, prior_value in reversed(saved_cvars):
            try:
                _exec_console(bridge, f"{cvar_name} {prior_value}")
            except Exception as exc:
                restore_errors.append(f"restore {cvar_name}={prior_value}: {exc}")

    warnings.extend(detect_frame_cap(measured_runs, conditions.get("frame_cap") or {}))
    sides_out, deltas = aggregate_sides(measured_runs, old_label, new_label)
    headline_metrics = select_headline_metrics(sides_out, deltas, old_label, new_label, extra_columns)

    clean_runs = [
        {k: v for k, v in run.items() if not k.startswith("_")}
        for run in measured_runs
    ]
    record_path = target_out / "record.json"
    record = {
        "name": safe_name,
        "recorded_at": datetime.datetime.now().isoformat(timespec="seconds"),
        "old_label": old_label,
        "new_label": new_label,
        "commands": {old_label: old_cmds, new_label: new_cmds},
        "settings": {
            "laps": laps,
            "seconds": seconds,
            "settle_s": settle_s,
            "warmup_seconds": warmup_seconds,
            "warmup_settle_s": warmup_settle_s,
            "hold_scene": hold_scene,
            "uncap": uncap,
        },
        "conditions": conditions,
        "warnings": warnings,
        "warmup": warmup_runs,
        "sides": sides_out,
        "delta": deltas,
        "headline_metrics": headline_metrics,
        "runs": clean_runs,
        "restore_errors": restore_errors,
    }
    record["summary"] = format_summary(record)
    _write_json_atomic(record_path, record)

    headline = {
        metric: {
            old_label: sides_out[old_label].get(metric),
            new_label: sides_out[new_label].get(metric),
            "delta": deltas.get(metric),
        }
        for metric in headline_metrics
    }
    result = {
        "ok": not restore_errors,
        "record_path": str(record_path),
        "out_dir": str(target_out),
        "summary": record["summary"],
        "warnings": warnings,
        "conditions": conditions,
        "headline": headline,
        "restore_errors": restore_errors,
    }
    if restore_errors:
        result["error"] = "failed to restore live session state: " + "; ".join(restore_errors)
    return result


def _parse_cvar_arg(text: str) -> tuple[str, str]:
    if "=" not in text:
        raise PerfRecordError(f"--cvar {text!r} must be NAME=VALUE")
    key, value = text.split("=", 1)
    key = key.strip()
    if not key or " " in key:
        raise PerfRecordError(f"--cvar {text!r} has invalid cvar name")
    return key, value.strip()


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    parser.add_argument("--old", action="append", required=True,
                        help="console command(s) selecting the old/baseline side (repeatable)")
    parser.add_argument("--new", action="append", required=True,
                        help="console command(s) selecting the new/candidate side (repeatable)")
    parser.add_argument("--old-label", default="old", help="label for the old side (default old)")
    parser.add_argument("--new-label", default="new", help="label for the new side (default new)")
    parser.add_argument("--name", default="ab", help="short run name (default ab)")
    parser.add_argument("--out", type=Path, help="output folder outside tracked repo paths")
    parser.add_argument("--seconds", type=float, default=2.0, help="capture seconds per pass (default 2.0)")
    parser.add_argument("--settle", type=float, default=1.5, help="settle seconds per pass (default 1.5)")
    parser.add_argument("--warmup-seconds", type=float, default=0.5, help="discarded warm-up capture seconds")
    parser.add_argument("--warmup-settle", type=float, default=1.5, help="discarded warm-up settle seconds")
    parser.add_argument("--laps", type=int, default=2, help="alternating laps (default 2: old/new/old/new)")
    parser.add_argument("--no-hold", action="store_true", help="do not override time/weather/clouds/wind")
    parser.add_argument("--keep-cap", action="store_true", help="do not lift r.VSync / t.MaxFPS / ac.FrameRateUncapped")
    parser.add_argument("--phase", type=float, default=0.5625, help="held day phase (default 0.5625 noon)")
    parser.add_argument("--day-group", type=int, default=0, help="held day group (default 0 clear)")
    parser.add_argument("--weather", type=int, default=0, help="held ac.weather.ForceState (default 0)")
    parser.add_argument("--clouds", type=int, default=0, help="held r.VolumetricCloud (default 0)")
    parser.add_argument("--cloud-shadows", type=int, default=0, help="held ac.weather.CloudShadows (default 0)")
    parser.add_argument("--wind", type=float, default=0.0, help="held ac.weather.ForceWindStrength (default 0)")
    parser.add_argument("--screen-percentage", type=float, default=None, help="override r.ScreenPercentage")
    parser.add_argument("--cvar", action="append", default=[], help="extra NAME=VALUE CVar to hold and restore")
    parser.add_argument("--setup", action="append", default=[], help="console command run once before timing")
    parser.add_argument("--teardown", action="append", default=[], help="console command run in finally")
    parser.add_argument("--columns", default="", help="comma-separated extra CSV columns to highlight")
    parser.add_argument("--log", type=Path, default=None, help="explicit game log path for GPU metadata")
    parser.add_argument("--host", default="127.0.0.1", help="editor MCP bridge host")
    parser.add_argument("--port", type=int, default=None, help="editor MCP bridge port")
    parser.add_argument("--json", action="store_true", help="print full JSON result instead of summary")
    args = parser.parse_args(argv)
    try:
        extra_cvars = dict(_parse_cvar_arg(item) for item in args.cvar)
        cols = [c.strip() for c in args.columns.split(",") if c.strip()]
        result = measure_perf(
            args.old,
            args.new,
            old_label=args.old_label,
            new_label=args.new_label,
            name=args.name,
            out_dir=args.out,
            seconds=args.seconds,
            settle_s=args.settle,
            warmup_seconds=args.warmup_seconds,
            warmup_settle_s=args.warmup_settle,
            laps=args.laps,
            hold_scene=not args.no_hold,
            uncap=not args.keep_cap,
            phase=args.phase,
            day_group=args.day_group,
            weather=args.weather,
            clouds=args.clouds,
            cloud_shadows=args.cloud_shadows,
            wind=args.wind,
            screen_percentage=args.screen_percentage,
            cvars=extra_cvars,
            setup=args.setup,
            teardown=args.teardown,
            columns=cols,
            log_path=args.log,
            host=args.host,
            port=args.port,
        )
    except PerfRecordError as error:
        print(f"perf_record: {error}", file=sys.stderr)
        return 1
    if args.json:
        print(json.dumps(result, indent=2))
    else:
        print(result["summary"])
        print(f"Record: {result['record_path']}")
        if result.get("error"):
            print(f"perf_record: {result['error']}", file=sys.stderr)
    return 0 if result["ok"] else 1


if __name__ == "__main__":
    raise SystemExit(main())
