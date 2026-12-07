"""Cook subphase attribution from the UAT + cook-editor logs (plan 3.6, issue #449).

The cook is the single largest opaque block of install time: `make_content_pack`
records it as one `cook+stage+pak` substep, and #449 needs to know WHERE inside it
the time goes -- editor build, asset-registry discovery, package save, shader
libraries, IoStore/pak assembly, staging. This is the log-first attempt the plan
calls for ("Try log-first, since it costs no engine rebuild"): it reads what UAT
and the cook commandlet already print, so it needs no engine change.

TWO LOGS, because the cook spans two processes:

- the UAT log (`engine/Engine/Programs/AutomationTool/Saved/Logs/Log.txt`) owns the
  COARSE phases and self-reports each as `<Name> command time: <sec> s` -- Build,
  Cook, Stage -- plus the chunk/pak assignment and the UnrealPak invocation that
  writes the pak + IoStore containers;
- the cook-editor log (`.../Logs/Cook-<stamp>.txt`) owns the FINE sub-phases of the
  cook commandlet and self-reports many of them: `AssetRegistryGather time ...`,
  `Sandbox cleanup took ...`, the `Cooked packages N Packages Remain M Total T`
  save progression, `Cook Diagnostics` memory snapshots, `LogShaderLibrary` stats,
  and the closing `Execution of commandlet took: ... PeakPhysMemoryMB=...`.

THE ONE THING THE LOGS DO NOT CARRY is per-line timestamps (this project's cook
runs with them off), so the untimed markers -- the package-save progression above
all -- cannot be placed on the wall clock from the log alone. Two things bridge
that, in increasing cost:

- self-reported durations (the ones above) need no timestamps and are used directly;
- for the rest, pass `--run-report` (a `make_content_pack` run report) and the cook
  substep's process-tree samples -- which DO carry unix time, CPU, memory, and I/O --
  are attached to the cook phase. That is a whole-substep correlation, not a
  per-sub-phase one; finer placement is what the plan defers to engine-side scoped
  timers "only if the log proves too coarse".

Output is a `mattekar.cook-profile.v1` JSON plus a human summary. Stdlib only.
"""

import argparse
import calendar
import glob
import json
import os
import re
import sys

SCHEMA = "mattekar.cook-profile.v1"

# ---- UAT log (coarse) --------------------------------------------------------
_UAT_COMMAND_TIME = re.compile(r"^(?P<name>\w+) command time:\s+(?P<sec>[\d.]+)\s*s",
                               re.MULTILINE)
_UAT_EXIT = re.compile(r"AutomationTool exiting with ExitCode=(\d+)")
_UAT_RESULT = re.compile(r"^BUILD (SUCCESSFUL|FAILED)", re.MULTILINE)
# The UAT log header: "Log started at 8/5/2026 12:19:53 AM (2026-08-05T06:19:53Z)".
# ONE regex serves both jobs -- run segmentation and the run-start timestamp -- so
# they can never disagree on what counts as a header: line-anchored (^, so a
# "Log started at" embedded mid-line in log content is not a boundary) AND
# requiring the ISO-Z (so a header without a parseable timestamp is not treated as
# a run start). The ISO-Z is also what ties a discovered cook log to THIS run (see
# find_cook_editor_log). UAT overwrites Log.txt per run, but a concatenated/retried
# log holds several, so every marker is read from the FINAL run's segment only
# (see _final_run_segment): the whole-text parse would mix runs.
_UAT_HEADER = re.compile(
    r"^Log started at .*?\((\d{4}-\d{2}-\d{2}T\d{2}:\d{2}:\d{2})Z\)", re.MULTILINE)
_UAT_CHUNK_MANIFEST = re.compile(
    r"Reading chunk manifest .*?(pakchunk\d+)\.txt which contains (\d+) entries")
_UAT_UNREALPAK = re.compile(r"Running UnrealPak with arguments:")

# ---- cook-editor log (fine) --------------------------------------------------
_COOK_COMMANDLET = re.compile(r"Executing Class /Script/UnrealEd\.CookCommandlet")
# UE prints two forms: ">= 1 min" -> "7m 56s (476.03 seconds), PeakPhys...", and
# "< 1 min" -> "45.03 seconds, PeakPhys..." (LaunchEngineLoop's pretty-print). The
# non-greedy prefix skips the optional "Xm Ys (" and captures the "<n> seconds"
# that always precedes the memory figures, so both forms parse.
_COMMANDLET_TOOK = re.compile(
    r"Execution of commandlet took:\s+.*?([\d.]+)\s*seconds\)?,\s*"
    r"PeakPhysMemoryMB=(\d+)\s*MB,\s*PeakVirtMemoryMB=(\d+)\s*MB")
_ASSET_REGISTRY = re.compile(
    r"AssetRegistryGather time ([\d.]+)s: AssetDataDiscovery ([\d.]+)s, "
    r"AssetDataGather ([\d.]+)s, StoreResults ([\d.]+)s\. Wall time ([\d.]+)s")
_SANDBOX_CLEANUP = re.compile(r"Sandbox cleanup took ([\d.]+) seconds")
_FULL_COOK = re.compile(r"\bFULL COOK\b")
_ITERATIVE_COOK = re.compile(r"legacy iterative cook mode|INCREMENTAL COOK")
_COOKED_PACKAGES = re.compile(
    r"Cooked packages (\d+) Packages Remain (\d+) Total (\d+)")
_COOK_DIAGNOSTICS = re.compile(
    r"Cook Diagnostics: OpenFileHandles=(\d+), VirtualMemory=(\d+)MiB, "
    r"VirtualMemoryAvailable=(\d+)MiB")
_SHADER_LIB_HEADER = re.compile(r"Shader Library '([^']+)' \(([^)]+)\) Stats:")
_SHADER_TOTAL = re.compile(r"Total Shaders: (\d+), Unique Shaders: (\d+)")
_SHADER_SIZE = re.compile(r"Total Shader Size: ([\d.]+)mb")
_SUCCESS_SUMMARY = re.compile(r"Success - (\d+) error\(s\), (\d+) warning\(s\)")

# Tree-telemetry keys the run report copies onto a substep entry (see
# pipeline_report.record_substep); pulled straight through when present.
_TREE_KEYS = ("elapsed_seconds", "tree_cpu_seconds", "tree_average_cpu_cores",
              "average_cpu_cores", "cpu_seconds", "tree_peak_commit_bytes",
              "peak_commit_bytes", "peak_working_set_bytes", "peak_private_bytes",
              "tree_read_bytes", "tree_write_bytes", "read_bytes", "write_bytes",
              "tree_processes_seen", "sample_count")


def _read(path):
    with open(path, encoding="utf-8", errors="replace") as fh:
        return fh.read()


# Enough of a cook log to see the CookCommandlet marker (it appears within the
# first ~1500 lines) without loading a multi-hundred-MB log to classify it.
_CLASSIFY_BYTES = 512 * 1024


def _looks_like_cook_commandlet(path):
    """True if this file's head shows a CookCommandlet run. Reads a bounded prefix
    and never raises: an unreadable/vanished candidate is simply not a match."""
    try:
        with open(path, encoding="utf-8", errors="replace") as fh:
            return bool(_COOK_COMMANDLET.search(fh.read(_CLASSIFY_BYTES)))
    except OSError:
        return False


def uat_run_start_epoch(text):
    """The FINAL UAT run's start as a unix epoch (from the last header's ISO-Z), or
    None. The last header, so it matches the run parse_uat_log describes. Both this
    and os.path.getmtime are UTC epochs, so they compare without timezone skew."""
    matches = _UAT_HEADER.findall(text)  # single ISO group -> list of ISO strings
    if not matches:
        return None
    try:
        return calendar.timegm(
            tuple(int(x) for x in re.split(r"[-T:]", matches[-1])) + (0, 0, 0))
    except (ValueError, TypeError):
        return None


def _final_run_segment(text):
    """The text of the LAST UAT run (from its 'Log started' header to end).

    A single UAT run is what any one Log.txt normally holds; parsing only the final
    segment keeps every field run-scoped, so a truncated final run yields None for
    its missing markers instead of inheriting an earlier run's values."""
    headers = list(_UAT_HEADER.finditer(text))
    return text[headers[-1].start():] if headers else text


def find_cook_editor_log(logs_dir, not_before_epoch=None):
    """The Cook-*.txt for THIS run: the newest CookCommandlet log, but not one that
    predates the UAT run.

    The cook, the -build editor, and staging each write a Cook-*.txt, so newest is
    not enough -- pick the newest whose body ran the CookCommandlet. And if the UAT
    run's start is known, reject a candidate older than it: a UAT run that failed
    before launching Cook would otherwise be paired with a stale success log. Ties
    on mtime break by name so the choice is deterministic.
    """
    try:
        candidates = glob.glob(os.path.join(logs_dir, "Cook-*.txt"))
    except OSError:
        return None
    scored = []
    for path in candidates:
        try:
            mtime = os.path.getmtime(path)
        except OSError:
            continue
        if not_before_epoch is not None and mtime < not_before_epoch:
            continue  # stale: written before this UAT run started (both UTC epochs)
        scored.append((mtime, path))
    for _mtime, path in sorted(scored, reverse=True):
        if _looks_like_cook_commandlet(path):
            return path
    return None


def parse_uat_log(text):
    # Parse ONLY the final run's segment, so every field describes one run. A run
    # that skipped Build simply has no build key; one truncated before its exit
    # line has exit_code None -- neither inherits a prior run's value.
    runs_seen = len(_UAT_HEADER.findall(text))
    segment = _final_run_segment(text)
    phases = {m.group("name").lower(): float(m.group("sec"))
              for m in _UAT_COMMAND_TIME.finditer(segment)}
    result = _UAT_RESULT.search(segment)
    exit_match = _UAT_EXIT.search(segment)
    chunks = [{"chunk": m.group(1), "entries": int(m.group(2))}
              for m in _UAT_CHUNK_MANIFEST.finditer(segment)]
    return {
        "command_seconds": phases,
        "build_result": result.group(1) if result else None,
        "exit_code": int(exit_match.group(1)) if exit_match else None,
        "runs_seen": runs_seen,  # >1 => the log held multiple runs; final one parsed
        "chunks": chunks,
        "unrealpak_invoked": bool(_UAT_UNREALPAK.search(segment)),
    }


def _parse_shader_libraries(text):
    """Each `Shader Library 'X' (fmt) Stats:` block, with the totals inside it.

    The window is bounded by the NEXT header, not a fixed byte count, so a library
    whose stats block is expanded or truncated cannot borrow totals from its
    neighbour -- a missing stat reads as None for that library alone.
    """
    headers = list(_SHADER_LIB_HEADER.finditer(text))
    libs = []
    for i, header in enumerate(headers):
        end = headers[i + 1].start() if i + 1 < len(headers) else len(text)
        window = text[header.end():end]
        totals = _SHADER_TOTAL.search(window)
        size = _SHADER_SIZE.search(window)
        libs.append({
            "name": header.group(1),
            "format": header.group(2),
            "total_shaders": int(totals.group(1)) if totals else None,
            "unique_shaders": int(totals.group(2)) if totals else None,
            "total_shader_size_mb": float(size.group(1)) if size else None,
        })
    return libs


def parse_cook_editor_log(text):
    took = _COMMANDLET_TOOK.search(text)
    reg = _ASSET_REGISTRY.search(text)
    cleanup = _SANDBOX_CLEANUP.search(text)
    success = _SUCCESS_SUMMARY.search(text)

    progression = [{"cooked": int(m.group(1)), "remaining": int(m.group(2)),
                    "total": int(m.group(3))}
                   for m in _COOKED_PACKAGES.finditer(text)]
    diagnostics = [{"open_file_handles": int(m.group(1)),
                    "virtual_memory_mib": int(m.group(2)),
                    "virtual_memory_available_mib": int(m.group(3))}
                   for m in _COOK_DIAGNOSTICS.finditer(text)]

    mode = "full" if _FULL_COOK.search(text) else (
        "iterative" if _ITERATIVE_COOK.search(text) else "unknown")

    cook = {
        "mode": mode,
        "commandlet_seconds": float(took.group(1)) if took else None,
        "peak_phys_memory_mb": int(took.group(2)) if took else None,
        "peak_virt_memory_mb": int(took.group(3)) if took else None,
        "asset_registry": None,
        "sandbox_cleanup_seconds": float(cleanup.group(1)) if cleanup else None,
        "packages_total": progression[-1]["total"] if progression else None,
        "packages_cooked_final": progression[-1]["cooked"] if progression else None,
        "package_progress_checkpoints": len(progression),
        "package_progression": progression,
        "cook_diagnostics_samples": len(diagnostics),
        "peak_reported_virtual_memory_mib":
            max((d["virtual_memory_mib"] for d in diagnostics), default=None),
        "max_open_file_handles":
            max((d["open_file_handles"] for d in diagnostics), default=None),
        "shader_libraries": _parse_shader_libraries(text),
        "errors": int(success.group(1)) if success else None,
        "warnings": int(success.group(2)) if success else None,
    }
    if reg:
        cook["asset_registry"] = {
            "gather_seconds": float(reg.group(1)),
            "discovery_seconds": float(reg.group(2)),
            "gather_data_seconds": float(reg.group(3)),
            "store_results_seconds": float(reg.group(4)),
            "wall_seconds": float(reg.group(5)),
        }
    return cook


def correlate_run_report(report_path):
    """Attach the cook substep's process-tree telemetry from a run report.

    Whole-substep granularity: the report's samples carry real unix time, CPU,
    memory, and I/O for the entire `cook+stage+pak` child, which is exactly the
    window the logs cannot self-time. Finer per-sub-phase placement is out of reach
    without per-line log timestamps (plan defers that to engine-side timers).
    """
    try:
        with open(report_path, encoding="utf-8") as fh:
            data = json.load(fh)
    except (OSError, ValueError) as exc:
        return {"error": f"could not read run report: {exc}"}
    if not isinstance(data, dict) or not isinstance(data.get("substeps"), list):
        return {"error": "run report has no substeps list"}
    # Exact match only: phase=="cook" is what make_content_pack tags the cook step,
    # and "cook+stage+pak" is its label. A loose "cook" substring would also catch
    # things like a "pre-cook cleanup" step and attribute the wrong telemetry.
    cook = None
    for substep in data["substeps"]:
        if not isinstance(substep, dict):
            continue
        if substep.get("phase") == "cook" or substep.get("label") == "cook+stage+pak":
            cook = substep
            break
    if cook is None:
        return {"error": "no cook substep found in run report"}
    telemetry = {key: cook[key] for key in _TREE_KEYS if key in cook}
    telemetry["label"] = cook.get("label")
    telemetry["return_code"] = cook.get("return_code")
    telemetry["telemetry_available"] = cook.get("telemetry_available", True)
    return telemetry


def build_profile(uat_log, cook_log, run_report=None):
    profile = {
        "schema": SCHEMA,
        "sources": {"uat_log": uat_log, "cook_editor_log": cook_log,
                    "run_report": run_report},
        "uat": parse_uat_log(_read(uat_log)) if uat_log else None,
        "cook": parse_cook_editor_log(_read(cook_log)) if cook_log else None,
        "tree_correlation": correlate_run_report(run_report) if run_report else None,
        "notes": [
            "Cook logs carry no per-line timestamps in this project, so untimed "
            "markers (the package-save progression) are counted, not placed on the "
            "wall clock. Self-reported durations are exact. --run-report adds "
            "WHOLE-SUBSTEP tree telemetry (CPU/memory/IO for the entire cook), not "
            "per-sub-phase timing: placing individual sub-phases on the clock needs "
            "per-line log timestamps or engine-side scoped timers.",
        ],
    }
    return profile


def _fmt(seconds):
    return "-" if seconds is None else f"{seconds:.1f}s"


def summary_lines(profile):
    out = []
    uat = profile.get("uat") or {}
    cook = profile.get("cook") or {}
    cmd = uat.get("command_seconds", {})
    out.append(f"cook profile ({uat.get('build_result') or '?'}, "
               f"exit {uat.get('exit_code')})")
    out.append("  UAT command phases:")
    for name in ("build", "cook", "stage", "package", "pak", "deploy"):
        if name in cmd:
            out.append(f"    {name:<8} {_fmt(cmd[name])}")
    if cook:
        out.append(f"  cook commandlet: {_fmt(cook.get('commandlet_seconds'))} "
                   f"(mode={cook.get('mode')}, {cook.get('packages_total')} packages)")
        out.append(f"    peak phys/virt mem: {cook.get('peak_phys_memory_mb')} / "
                   f"{cook.get('peak_virt_memory_mb')} MB")
        reg = cook.get("asset_registry")
        if reg:
            out.append(f"    asset-registry gather: {_fmt(reg['gather_seconds'])} "
                       f"(discovery {_fmt(reg['discovery_seconds'])}, "
                       f"gather {_fmt(reg['gather_data_seconds'])}, "
                       f"store {_fmt(reg['store_results_seconds'])})")
        out.append(f"    sandbox cleanup: {_fmt(cook.get('sandbox_cleanup_seconds'))}")
        for lib in cook.get("shader_libraries", []):
            out.append(f"    shader lib {lib['name']} ({lib['format']}): "
                       f"{lib['total_shaders']} shaders, "
                       f"{lib['total_shader_size_mb']} MB")
        out.append(f"    result: {cook.get('errors')} error(s), "
                   f"{cook.get('warnings')} warning(s)")
    for chunk in uat.get("chunks", []):
        out.append(f"  stage: {chunk['chunk']} <- {chunk['entries']} entries")
    corr = profile.get("tree_correlation")
    if corr and "error" not in corr:
        out.append("  cook tree telemetry (from run report):")
        out.append(f"    elapsed {_fmt(corr.get('elapsed_seconds'))}, "
                   f"tree CPU {_fmt(corr.get('tree_cpu_seconds'))}, "
                   f"avg cores {corr.get('tree_average_cpu_cores') or corr.get('average_cpu_cores')}")
        peak = corr.get("tree_peak_commit_bytes") or corr.get("peak_commit_bytes")
        if peak:
            out.append(f"    peak commit {peak / (1024 ** 3):.2f} GiB")
    elif corr and "error" in corr:
        out.append(f"  tree correlation: {corr['error']}")
    return out


def main(argv=None):
    ap = argparse.ArgumentParser(description="Attribute cook time from UAT + cook logs.")
    ap.add_argument("--uat-log", help="UAT Log.txt (default: engine AutomationTool log)")
    ap.add_argument("--cook-log", help="cook-editor Cook-*.txt (default: newest cook "
                                       "commandlet log beside the UAT log)")
    ap.add_argument("--run-report", help="a make_content_pack run report JSON, to "
                                         "attach the cook substep's tree telemetry")
    ap.add_argument("--out", help="write the JSON profile here (default: stdout only)")
    args = ap.parse_args(argv)

    repo = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
    logs_dir = os.path.join(repo, "engine", "Engine", "Programs", "AutomationTool",
                            "Saved", "Logs")
    uat_log = args.uat_log or os.path.join(logs_dir, "Log.txt")
    if not os.path.isfile(uat_log):
        ap.error(f"UAT log not found: {uat_log} (pass --uat-log)")
    if args.cook_log:
        if not os.path.isfile(args.cook_log):
            ap.error(f"cook log not found: {args.cook_log}")
        cook_log = args.cook_log
    else:
        # Tie discovery to THIS UAT run: reject a cook log older than the run start,
        # so a UAT run that failed before launching Cook is not paired with a stale
        # success log from a previous run. Without a run-start anchor there is no
        # safe way to auto-select, so require --cook-log rather than risk a stale
        # pairing.
        not_before = uat_run_start_epoch(_read(uat_log))
        if not_before is None:
            sys.stderr.write("warning: UAT log has no run-start header; cannot "
                             "safely auto-select a cook log -- pass --cook-log. "
                             "UAT phases only\n")
            cook_log = None
        else:
            cook_log = find_cook_editor_log(os.path.dirname(uat_log), not_before) \
                or find_cook_editor_log(logs_dir, not_before)
            if cook_log is None:
                sys.stderr.write("warning: no cook commandlet log found for this "
                                 "run; UAT phases only\n")

    profile = build_profile(uat_log, cook_log, args.run_report)
    if args.out:
        with open(args.out, "w", encoding="utf-8", newline="\n") as fh:
            json.dump(profile, fh, indent=1)
        print(f"wrote {args.out}")
    print("\n".join(summary_lines(profile)))
    return 0


if __name__ == "__main__":
    sys.exit(main())
