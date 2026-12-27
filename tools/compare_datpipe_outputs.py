"""Release-time per-step datpipe comparison tool (#9913).

Runs the previous release's datpipe and the new release's datpipe on each known DAT set
(for example retail, custom world 2, custom world 3), compares every datpipe export step's
outputs byte-for-byte (plus ``map-source-identity`` and ``export-building-footprints``), and
writes ``datpipe.step-equivalence.v1.json`` to ship beside ``datpipe.exe`` in the bundle.

Multi-release chains: when ``--previous-table`` (or a ``datpipe.step-equivalence.v1.json``
beside ``--previous-datpipe``) already carries the previous release's verified output digests
for a DAT set, only ``--new-datpipe`` needs to run unless ``--rerun-previous`` is passed.
Unchanged steps inherit their earliest equivalent canonical source fingerprint so players who
skip one or more releases still skip every step whose output never changed.
"""

from __future__ import annotations

import argparse
from concurrent.futures import FIRST_COMPLETED, ThreadPoolExecutor, wait
import hashlib
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import time

REPO = Path(__file__).resolve().parents[1]
if str(REPO) not in sys.path:
    sys.path.insert(0, str(REPO))
if str(REPO / "tools") not in sys.path:
    sys.path.insert(0, str(REPO / "tools"))

from tools.rendition import cookless_content_pack_v1 as pack  # noqa: E402
from tools.rendition import cookless_export_cache_v1 as export_cache  # noqa: E402
from tools.rendition import step_equivalence_v1 as equiv  # noqa: E402
from tools.rendition import strict_json  # noqa: E402
from tools.rendition import tier_files_v1 as tier_files  # noqa: E402


VIRTUAL_MAP_SOURCE_COMMAND = equiv.VIRTUAL_MAP_SOURCE_COMMAND
VIRTUAL_FOOTPRINTS_COMMAND = equiv.VIRTUAL_FOOTPRINTS_COMMAND


def _sha256_file(path: Path) -> str:
    return tier_files.sha256(path).hex()


def _resolve_source_fp(datpipe_exe: Path, explicit_fp: str | None, *, fallback_repo: bool = False) -> str:
    if explicit_fp is not None:
        fp = explicit_fp.strip().lower()
        if not equiv._is_hex64(fp):
            raise ValueError(f"source fingerprint must be 64 lowercase hex chars: {explicit_fp!r}")
        return fp
    recorded = equiv.raw_published_source_fingerprint(datpipe_exe)
    if recorded is not None:
        return recorded
    if fallback_repo:
        return export_cache.datpipe_source_fingerprint(REPO / "datpipe")
    raise FileNotFoundError(
        f"no {export_cache.DATPIPE_SOURCE_FINGERPRINT_NAME} beside {datpipe_exe}; pass explicit source fingerprint")


def _player_datpipe_steps(dat_dir: Path, loose_root: Path, source_dir: Path, datpipe_exe: Path) -> list:
    """Build the exact player-mode (--no-gltf) datpipe steps using ``datpipe_exe``."""
    old_cache = pack.CACHE_ROOT
    old_published = pack.DATPIPE_PUBLISHED
    old_overlay = pack.DAT_OVERLAY
    try:
        # Setting CACHE_ROOT non-None selects the exact player --no-gltf flags.
        pack.CACHE_ROOT = loose_root.parent
        pack.DATPIPE_PUBLISHED = datpipe_exe
        pack.DAT_OVERLAY = None
        all_steps = pack.cookless_export_steps(str(dat_dir), loose_root, source_dir)
    finally:
        pack.CACHE_ROOT = old_cache
        pack.DATPIPE_PUBLISHED = old_published
        pack.DAT_OVERLAY = old_overlay
    return [step for step in all_steps if step.uses_datpipe]


def _canonical_player_portable_command(step, loose_root: Path, source_dir: Path, datpipe_exe: Path) -> list[str]:
    """Compute the exact portable command string that player Setup computes for ``step``."""
    old_overlay = pack.DAT_OVERLAY
    try:
        pack.DAT_OVERLAY = None
        cmd = list(step.command)
        if cmd and Path(cmd[0]) == datpipe_exe:
            cmd[0] = str(REPO / "datpipe" / "datpipe.exe")
        return pack._portable_command(cmd, loose_root=loose_root, source_dir=source_dir)
    finally:
        pack.DAT_OVERLAY = old_overlay


def _run_datpipe_command(command: list[str], *, capture_stdout: bool = False,
                         timeout: int = pack.EXPORT_STEP_TIMEOUT_SECONDS) -> tuple[int, bytes, str]:
    result = subprocess.run(
        command, cwd=str(REPO),
        stdout=subprocess.PIPE if capture_stdout else subprocess.DEVNULL,
        stderr=subprocess.PIPE, timeout=timeout)
    stderr = result.stderr.decode("utf-8", errors="replace").strip()[-1024:]
    return result.returncode, (result.stdout if capture_stdout else b""), stderr


def _player_inputs_sha256(inputs, loose_root: Path, source_dir: Path, hash_memo: dict) -> str | None:
    """Hash ``step.inputs`` with the exact same naming rule player Setup uses: repo-relative for
    repo files, basename for generated files in ``loose_root`` or ``source_dir`` (even when
    ``scratch_root`` is placed inside the repo)."""
    if not inputs:
        return None
    resolved_loose = loose_root.resolve()
    resolved_source = source_dir.resolve()
    all_generated = all(
        Path(p).resolve().is_relative_to(resolved_loose)
        or Path(p).resolve().is_relative_to(resolved_source)
        for p in inputs)
    return export_cache._hash_paths(
        inputs, root=None if all_generated else REPO, memo=hash_memo)


def run_datpipe_on_dat_set(datpipe_exe: Path, dat_dir: Path, scratch_root: Path, *,
                           workers: int = 4) -> dict[str, dict]:
    """Run every player datpipe step + map-source-identity + export-building-footprints into
    ``scratch_root`` and return ``step_label -> {command_sha256, inputs_sha256, outputs_sha256,
    ok, error, elapsed}``."""
    loose_root = scratch_root / "AcAssets"
    source_dir = scratch_root / "export-source"
    footprints_dir = scratch_root / "footprints"
    for folder in (loose_root, source_dir, footprints_dir):
        folder.mkdir(parents=True, exist_ok=True)

    steps = _player_datpipe_steps(dat_dir, loose_root, source_dir, datpipe_exe)
    deps = export_cache._export_step_dependencies(steps)
    results: dict[str, dict] = {}
    pending = {step.label: step for step in steps}
    completed: set[str] = set()
    running = {}
    hash_memo: dict = {}

    def execute_step(step):
        started = time.monotonic()
        portable_cmd = _canonical_player_portable_command(step, loose_root, source_dir, datpipe_exe)
        command_sha = equiv.step_command_sha256(portable_cmd, step.version)
        inputs_sha = _player_inputs_sha256(step.inputs, loose_root, source_dir, hash_memo)
        rc, _stdout, stderr = _run_datpipe_command(list(step.command))
        elapsed = time.monotonic() - started
        if rc != 0:
            return {"ok": False, "error": f"exit {rc}: {stderr}", "elapsed": elapsed,
                    "command_sha256": command_sha, "inputs_sha256": inputs_sha, "outputs_sha256": {}}
        outputs_sha = {}
        for output in step.outputs:
            if not output.is_file():
                return {"ok": False, "error": f"missing output {output}", "elapsed": elapsed,
                        "command_sha256": command_sha, "inputs_sha256": inputs_sha, "outputs_sha256": {}}
            key = equiv.portable_output_name(output, loose_root, source_dir)
            outputs_sha[key] = _sha256_file(output)
        return {"ok": True, "error": None, "elapsed": elapsed,
                "command_sha256": command_sha, "inputs_sha256": inputs_sha, "outputs_sha256": outputs_sha}

    def execute_map_source():
        started = time.monotonic()
        command_sha = equiv.virtual_command_sha256(VIRTUAL_MAP_SOURCE_COMMAND)
        cmd = [str(datpipe_exe) if token == "{repo}/datpipe/datpipe.exe"
               else str(dat_dir) if token == "{dat}" else token
               for token in VIRTUAL_MAP_SOURCE_COMMAND]
        rc, stdout, stderr = _run_datpipe_command(cmd, capture_stdout=True)
        elapsed = time.monotonic() - started
        if rc != 0 or not stdout.strip():
            return {"ok": False, "error": f"exit {rc}: {stderr}", "elapsed": elapsed,
                    "command_sha256": command_sha, "inputs_sha256": None, "outputs_sha256": {}}
        normalized = stdout.replace(b"\r\n", b"\n").strip() + b"\n"
        return {"ok": True, "error": None, "elapsed": elapsed,
                "command_sha256": command_sha, "inputs_sha256": None,
                "outputs_sha256": {"stdout": hashlib.sha256(normalized).hexdigest()}}

    def execute_footprints():
        started = time.monotonic()
        command_sha = equiv.virtual_command_sha256(VIRTUAL_FOOTPRINTS_COMMAND)
        cmd = [str(datpipe_exe) if token == "{repo}/datpipe/datpipe.exe"
               else str(dat_dir) if token == "{dat}"
               else str(footprints_dir) if token == "{work}" else token
               for token in VIRTUAL_FOOTPRINTS_COMMAND]
        rc, _stdout, stderr = _run_datpipe_command(cmd)
        elapsed = time.monotonic() - started
        out_file = footprints_dir / "building_footprints.bin"
        if rc != 0 or not out_file.is_file():
            return {"ok": False, "error": f"exit {rc}: {stderr}", "elapsed": elapsed,
                    "command_sha256": command_sha, "inputs_sha256": None, "outputs_sha256": {}}
        return {"ok": True, "error": None, "elapsed": elapsed,
                "command_sha256": command_sha, "inputs_sha256": None,
                "outputs_sha256": {"building_footprints.bin": _sha256_file(out_file)}}

    with ThreadPoolExecutor(max_workers=max(1, workers), thread_name_prefix="datpipe-cmp") as pool:
        virtual_pending = [
            (equiv.MAP_SOURCE_IDENTITY_STEP, execute_map_source),
            (equiv.BUILDING_FOOTPRINTS_STEP, execute_footprints),
        ]
        while pending or virtual_pending or running:
            progressed = True
            while progressed and len(running) < max(1, workers):
                progressed = False
                for label, step in list(pending.items()):
                    if not deps[label].issubset(completed):
                        continue
                    del pending[label]
                    if any(not results[dep]["ok"] for dep in deps[label]):
                        results[label] = {"ok": False, "error": "dependency failed", "elapsed": 0.0,
                                          "command_sha256": "", "inputs_sha256": None, "outputs_sha256": {}}
                        completed.add(label)
                        progressed = True
                        break
                    running[pool.submit(execute_step, step)] = label
                    progressed = True
                    break
                if not progressed and virtual_pending and len(running) < max(1, workers):
                    vlabel, vfn = virtual_pending.pop(0)
                    running[pool.submit(vfn)] = vlabel
                    progressed = True
            if not running:
                break
            done, _ = wait(running, return_when=FIRST_COMPLETED)
            for future in done:
                label = running.pop(future)
                results[label] = future.result()
                completed.add(label)
    return results


def _previous_entry_matches_current_commands(prev_steps: dict[str, dict], dat_dir: Path,
                                             datpipe_exe: Path, hash_memo: dict) -> bool:
    """Confirm every player datpipe step and virtual step in ``prev_steps`` still matches the
    current step list, portable commands/versions, and static (non-generated) inputs."""
    dummy_root = Path(tempfile.gettempdir()) / "mattekar-datpipe-cmp-sig"
    dummy_loose = dummy_root / "AcAssets"
    dummy_source = dummy_root / "export-source"
    resolved_loose = dummy_loose.resolve()
    resolved_source = dummy_source.resolve()
    steps = _player_datpipe_steps(dat_dir, dummy_loose, dummy_source, datpipe_exe)
    expected_commands: dict[str, str] = {
        equiv.MAP_SOURCE_IDENTITY_STEP: equiv.virtual_command_sha256(VIRTUAL_MAP_SOURCE_COMMAND),
        equiv.BUILDING_FOOTPRINTS_STEP: equiv.virtual_command_sha256(VIRTUAL_FOOTPRINTS_COMMAND),
    }
    expected_static_inputs: dict[str, str | None] = {}
    for step in steps:
        portable_cmd = _canonical_player_portable_command(step, dummy_loose, dummy_source, datpipe_exe)
        expected_commands[step.label] = equiv.step_command_sha256(portable_cmd, step.version)
        if not step.inputs:
            expected_static_inputs[step.label] = None
        else:
            has_generated = any(
                Path(p).resolve().is_relative_to(resolved_loose)
                or Path(p).resolve().is_relative_to(resolved_source)
                for p in step.inputs)
            if not has_generated:
                expected_static_inputs[step.label] = _player_inputs_sha256(
                    step.inputs, dummy_loose, dummy_source, hash_memo)
    if set(prev_steps.keys()) != set(expected_commands.keys()):
        return False
    for step_label, expected_cmd in expected_commands.items():
        row = prev_steps[step_label]
        if row.get("command_sha256") != expected_cmd:
            return False
        if step_label in expected_static_inputs and row.get("inputs_sha256") != expected_static_inputs[step_label]:
            return False
    return True


def compare_dat_sets(*, new_datpipe: Path, new_source_fp: str,
                     dat_sets_arg: list[tuple[str, Path]],
                     previous_datpipe: Path | None = None,
                     previous_source_fp: str | None = None,
                     previous_table: dict | None = None,
                     rerun_previous: bool = False,
                     workers: int = 4,
                     scratch_dir: Path | None = None) -> tuple[dict, dict]:
    """Compare ``new_datpipe`` against ``previous_datpipe``/``previous_table`` across every DAT set.

    Returns ``(table_dict, summary_by_label)``."""
    if (previous_table is not None and previous_source_fp == new_source_fp
            and not rerun_previous):
        # Fast path: datpipe source fingerprint did not change, every requested DAT set is
        # already covered in previous_table, AND every step/virtual command and static input
        # still matches the recorded table entries.
        needed_fps = {}
        for label, dat_dir in dat_sets_arg:
            old_overlay = pack.DAT_OVERLAY
            try:
                pack.DAT_OVERLAY = None
                needed_fps[label] = pack._dat_content_fingerprint(str(dat_dir))
            finally:
                pack.DAT_OVERLAY = old_overlay
        hash_memo: dict = {}
        if all(
            fp in previous_table["dat_sets"]
            and _previous_entry_matches_current_commands(
                previous_table["dat_sets"][fp]["steps"], dat_dir, new_datpipe, hash_memo)
            for label, dat_dir in dat_sets_arg
            for fp in (needed_fps[label],)
        ):
            carried = {fp: previous_table["dat_sets"][fp] for fp in needed_fps.values()}
            summary = {
                label: {"unchanged": len(previous_table["dat_sets"][fp]["steps"]),
                        "changed": [], "dat_content": fp, "carried_forward": True}
                for label, fp in needed_fps.items()
            }
            return equiv.build_table(new_source_fp, carried), summary

    owned_scratch = None
    if scratch_dir is None:
        owned_scratch = tempfile.TemporaryDirectory(prefix="mattekar-datpipe-cmp-")
        scratch = Path(owned_scratch.name)
    else:
        scratch = Path(scratch_dir)
        scratch.mkdir(parents=True, exist_ok=True)

    table_dat_sets: dict[str, dict] = {}
    summary: dict[str, dict] = {}
    try:
        for index, (label, dat_dir) in enumerate(dat_sets_arg):
            old_overlay = pack.DAT_OVERLAY
            try:
                pack.DAT_OVERLAY = None
                dat_content = pack._dat_content_fingerprint(str(dat_dir))
            finally:
                pack.DAT_OVERLAY = old_overlay
            print(f"[compare] === {label} ({dat_content[:12]}) ===", flush=True)
            new_scratch = scratch / f"new-{index}-{dat_content[:12]}"
            if new_scratch.exists():
                shutil.rmtree(new_scratch)
            new_results = run_datpipe_on_dat_set(new_datpipe, dat_dir, new_scratch, workers=workers)
            failed_new = [name for name, row in new_results.items() if not row["ok"]]
            if failed_new:
                detail = "; ".join(f"{name}: {new_results[name]['error']}" for name in failed_new[:5])
                raise RuntimeError(f"new datpipe failed on {label}: {detail}")

            prev_dat_entry = (
                previous_table["dat_sets"].get(dat_content)
                if previous_table is not None else None)
            prev_results: dict[str, dict] | None = None
            if prev_dat_entry is not None and not rerun_previous:
                prev_results = {
                    step_label: {
                        "ok": True,
                        "command_sha256": row["command_sha256"],
                        "inputs_sha256": row["inputs_sha256"],
                        "outputs_sha256": row["outputs_sha256"],
                    }
                    for step_label, row in prev_dat_entry["steps"].items()
                }
            elif previous_datpipe is not None:
                prev_scratch = scratch / f"prev-{index}-{dat_content[:12]}"
                if prev_scratch.exists():
                    shutil.rmtree(prev_scratch)
                prev_results = run_datpipe_on_dat_set(previous_datpipe, dat_dir, prev_scratch, workers=workers)

            steps_table: dict[str, dict] = {}
            unchanged_count = 0
            changed_steps: list[tuple[str, str]] = []
            for step_label in sorted(new_results):
                new_row = new_results[step_label]
                prev_row = None
                if prev_results is not None and step_label in prev_results and prev_results[step_label]["ok"]:
                    prev_row = prev_results[step_label]
                prev_table_entry = (
                    prev_dat_entry["steps"].get(step_label)
                    if prev_dat_entry is not None else None)
                entry, reused, reason = equiv.merge_step_entry(
                    new_source_fp=new_source_fp,
                    prev_source_fp=previous_source_fp,
                    prev_table_entry=prev_table_entry,
                    new_record=new_row,
                    prev_record=prev_row,
                    dat_content=dat_content,
                )
                steps_table[step_label] = entry
                if reused:
                    unchanged_count += 1
                else:
                    changed_steps.append((step_label, reason))
            table_dat_sets[dat_content] = {"label": label, "steps": steps_table}
            summary[label] = {
                "unchanged": unchanged_count,
                "changed": changed_steps,
                "dat_content": dat_content,
                "carried_forward": False,
            }
            print(f"[compare] {label}: {unchanged_count} unchanged, {len(changed_steps)} changed", flush=True)
            for step_label, reason in changed_steps:
                print(f"[compare]   changed: {step_label} ({reason})", flush=True)
    finally:
        if owned_scratch is not None:
            owned_scratch.cleanup()
    return equiv.build_table(new_source_fp, table_dat_sets), summary


def _parse_dat_arg(raw: str) -> tuple[str, Path]:
    if "=" not in raw:
        raise argparse.ArgumentTypeError(f"expected LABEL=PATH, got {raw!r}")
    label, path_str = raw.split("=", 1)
    label = label.strip()
    path = Path(path_str.strip()).resolve()
    if not label:
        raise argparse.ArgumentTypeError(f"empty DAT set label in {raw!r}")
    if not path.is_dir():
        raise argparse.ArgumentTypeError(f"DAT folder does not exist: {path}")
    return label, path


def main(argv=None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--new-datpipe", type=Path, required=True,
                        help="path to the new release's published datpipe.exe")
    parser.add_argument("--new-source-fp", default=None,
                        help="raw 64-hex datpipe source fingerprint for --new-datpipe "
                             "(default: datpipe.source-fingerprint.txt beside it, else repo datpipe/)")
    parser.add_argument("--previous-datpipe", type=Path, default=None,
                        help="path to the previous release's published datpipe.exe")
    parser.add_argument("--previous-source-fp", default=None,
                        help="raw 64-hex datpipe source fingerprint for --previous-datpipe")
    parser.add_argument("--previous-table", type=Path, default=None,
                        help="previous release's datpipe.step-equivalence.v1.json to extend")
    parser.add_argument("--rerun-previous", action="store_true",
                        help="re-run --previous-datpipe even when --previous-table already has digests")
    parser.add_argument("--dat", action="append", type=_parse_dat_arg, required=True,
                        help="DAT set to compare, formatted as LABEL=PATH (repeatable)")
    parser.add_argument("--workers", type=int, default=4,
                        help="parallel datpipe steps per DAT set (default: 4)")
    parser.add_argument("--scratch", type=Path, default=None,
                        help="optional scratch directory (default: temporary directory)")
    parser.add_argument("--out", type=Path, required=True,
                        help="output path for datpipe.step-equivalence.v1.json")
    args = parser.parse_args(argv)

    new_datpipe = args.new_datpipe.resolve()
    if not new_datpipe.is_file():
        print(f"[compare] new datpipe not found: {new_datpipe}", file=sys.stderr)
        return 2
    new_fp = _resolve_source_fp(new_datpipe, args.new_source_fp, fallback_repo=True)

    prev_datpipe = args.previous_datpipe.resolve() if args.previous_datpipe is not None else None
    if prev_datpipe is not None and not prev_datpipe.is_file():
        print(f"[compare] previous datpipe not found: {prev_datpipe}", file=sys.stderr)
        return 2

    prev_table_path = args.previous_table
    if prev_table_path is None and prev_datpipe is not None:
        candidate = prev_datpipe.parent / equiv.STEP_EQUIVALENCE_NAME
        if candidate.is_file():
            prev_table_path = candidate

    prev_fp = None
    if prev_datpipe is not None:
        prev_fp = _resolve_source_fp(prev_datpipe, args.previous_source_fp)
    elif args.previous_source_fp is not None:
        prev_fp = _resolve_source_fp(new_datpipe, args.previous_source_fp)

    prev_table = None
    if prev_table_path is not None:
        prev_table = equiv.load_table(prev_table_path, expected_source_fingerprint=prev_fp)
        if prev_table is None:
            print(f"[compare] previous table invalid or mismatched: {prev_table_path}", file=sys.stderr)
            return 2
        if prev_fp is None:
            prev_fp = prev_table["datpipe_source_fingerprint"]

    started = time.monotonic()
    table, _summary = compare_dat_sets(
        new_datpipe=new_datpipe,
        new_source_fp=new_fp,
        dat_sets_arg=args.dat,
        previous_datpipe=prev_datpipe,
        previous_source_fp=prev_fp,
        previous_table=prev_table,
        rerun_previous=args.rerun_previous,
        workers=args.workers,
        scratch_dir=args.scratch,
    )
    args.out.parent.mkdir(parents=True, exist_ok=True)
    strict_json.publish(args.out, table, label="datpipe step equivalence table")
    print(f"[compare] wrote {args.out} in {time.monotonic() - started:.1f}s", flush=True)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
