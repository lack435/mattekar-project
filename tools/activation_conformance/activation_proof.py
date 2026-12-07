"""Check representative activation rigs and raw clips in the cookless runtime archive.

Runs the production corpus exporter for a door, chest, and running/stopped device.
Checks archive integrity plus the raw descriptors needed for retail cursor playback.
This does not reconstruct semantic motions or certify gameplay activation.
"""
import argparse
import json
import os
from pathlib import Path
import struct
import subprocess
import sys
import tempfile

from tools.runtime_content_archive import (
    ArchiveError, ENTRY, ENTRY_BYTES, HEADER_BYTES, validate_archive,
)

REPO = Path(__file__).resolve().parents[2]
DEFAULT_DAT = REPO / "dat"
DEFAULT_MAP = REPO / "re/tools/data/setup_motiontable.world.json"
DEFAULT_DLL = REPO / "datpipe/bin/Release/net10.0-windows/datpipe.dll"
DEFAULT_BASELINE = Path(__file__).with_name("known_activation.json")


class ProofError(Exception):
    """The export or archive cannot be checked."""


def _read_records(path):
    report = validate_archive(path)
    records = {}
    with path.open("rb") as stream:
        stream.seek(HEADER_BYTES)
        index = stream.read(report.record_count * ENTRY_BYTES)
        for number in range(report.record_count):
            kind, _, source, variant, _, offset, size, *_ = ENTRY.unpack_from(
                index, number * ENTRY_BYTES)
            if kind in (4, 7):
                stream.seek(offset)
                records[kind, source, variant] = stream.read(size)
    return records


def verify_setup(records, setup_id, expected):
    """Check actual descriptor/clip bytes after the shared archive validator."""
    raw_id = int(expected["raw_animation"], 16)
    table_id = int(expected["motion_table"], 16)
    if (7, setup_id, 0) not in records:
        return "missing runtime rig"
    if (4, setup_id, 0xFFFF0003) not in records:
        return "missing idle descriptor used to create the skeletal actor"
    descriptor = records.get((4, setup_id, raw_id))
    clip = records.get((4, raw_id, 0))
    if descriptor is None or clip is None:
        return "missing raw descriptor or shared clip"
    if len(descriptor) != 96 or len(clip) < 64:
        return "raw playback requires one full-clip segment"
    role, = struct.unpack_from("<I", descriptor, 12)
    table, key, segments = struct.unpack_from("<III", descriptor, 24)
    flags, = struct.unpack_from("<I", descriptor, 44)
    clip_role, = struct.unpack_from("<I", clip, 12)
    frames, = struct.unpack_from("<I", clip, 28)
    animation, low, high, samples, fps, start, _duration, segment_flags = \
        struct.unpack_from("<IIIIfffI", descriptor, 64)
    if (role, table, key, segments, flags, clip_role) != (2, table_id, raw_id, 1, 0, 1):
        return "raw descriptor identity or loop mode differs"
    if frames < 2 or (animation, low, high, samples) != (raw_id, 0, frames - 1, frames):
        return "raw descriptor does not retain both activation endpoints"
    if fps != 30.0 or start != 0.0 or segment_flags != 0:
        return "raw descriptor is reversed, held, or uses an unexpected time axis"
    return None


def check(args):
    with Path(args.baseline).open(encoding="utf-8") as stream:
        scenarios = json.load(stream)["setups"]
    if not scenarios:
        raise ProofError("no activation scenarios configured")
    for path in (args.datpipe, args.map):
        if not Path(path).is_file():
            raise ProofError(f"required file not found: {path}")
    if not Path(args.dat).is_dir():
        raise ProofError(f"DAT directory not found: {args.dat}")
    with tempfile.TemporaryDirectory(prefix="mattekar-activation-") as output:
        command = ["dotnet", str(args.datpipe), "--dat", str(args.dat),
                   "export-runtime-rig-corpus", *sorted(scenarios),
                   "--map", str(args.map), "--out", output]
        process = subprocess.run(command, capture_output=True, text=True, cwd=REPO)
        if process.returncode:
            raise ProofError(f"runtime export failed ({process.returncode}): "
                             f"{process.stdout}\n{process.stderr}")
        records = _read_records(Path(output) / "runtime-rig-corpus.accontent")
    results = []
    for setup, expected in sorted(scenarios.items()):
        reason = verify_setup(records, int(setup, 16), expected)
        results.append({"setup": setup, "ok": reason is None,
                        "reason": reason, "note": expected.get("note", "")})
    expected_setups = {int(setup, 16) for setup in scenarios}
    actual_setups = {source for kind, source, variant in records if kind == 7}
    if actual_setups - expected_setups:
        raise ProofError("scoped export included unexpected setups")
    ok = all(result["ok"] for result in results)
    return ok, {"ok": ok, "results": results}


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--check", action="store_true", help="check runtime records (default)")
    parser.add_argument("--dat", default=os.environ.get("AC_DAT_DIR", str(DEFAULT_DAT)))
    parser.add_argument("--map", default=str(DEFAULT_MAP))
    parser.add_argument("--datpipe", default=os.environ.get("AC_DATPIPE_DLL", str(DEFAULT_DLL)))
    parser.add_argument("--baseline", default=str(DEFAULT_BASELINE))
    parser.add_argument("--json", metavar="PATH", help="write a report ('-' for stdout)")
    args = parser.parse_args(argv)
    try:
        ok, report = check(args)
    except (ProofError, ArchiveError, OSError, ValueError, KeyError) as exc:
        print(f"activation-proof: ERROR: {exc}", file=sys.stderr)
        return 2
    if args.json:
        text = json.dumps(report, indent=2, sort_keys=True) + "\n"
        if args.json == "-":
            print(text, end="")
        else:
            Path(args.json).write_text(text, encoding="utf-8")
    print("ACTIVATION PROOF PASS" if ok else "ACTIVATION PROOF FAIL", file=sys.stderr)
    for result in report["results"]:
        print(f"  {result['setup']}: {result['reason'] or 'ok'} {result['note']}", file=sys.stderr)
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
