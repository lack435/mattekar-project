#!/usr/bin/env python3
"""Lighting calibration probe: record lighting values and fail on gross drift.

Validates the structural lighting invariants (ac1_shmem.check_lighting) over
fixture frames or live bridge samples, and optionally compares the observed
value bands against a committed baseline. Baseline tolerances are deliberately
generous -- the day/night cycle moves the sun continuously, so this catches
decode/packing drift (garbage colors, wild intensities, dead validity flags),
not artistic tuning.
"""
from __future__ import annotations

import argparse
import json
import math
import sys
import time
from pathlib import Path

try:
    from . import ac1_shmem as ac
    from . import fixture_io
except ImportError:  # direct script execution
    import ac1_shmem as ac
    import fixture_io


BASELINE_SCHEMA = "mattekar.ac1bridge.lighting-baseline.v1"

# Gross-drift margins added around the baseline band. Generous by design: the
# in-game clock moves the sun, so only decode-level breakage should trip these.
INTENSITY_MARGIN = 0.5      # |sun_dir| absolute margin (live mid-day ~0.635)
AMBIENT_MARGIN = 0.25       # ambient_level absolute margin (field is 0..1)
COLOR_MARGIN = 64           # per ARGB channel, 0..255


def _color_channels(packed: int) -> tuple[int, int, int]:
    return ((packed >> 16) & 0xFF, (packed >> 8) & 0xFF, packed & 0xFF)


def collect_metrics(lightings: list[ac.Lighting]) -> dict:
    """Value bands for the drift-sensitive lighting metrics. A metric is only
    present when its validity flag was set in at least one sample."""
    metrics: dict[str, dict] = {}

    def band(name: str, values: list[float]) -> None:
        if values:
            metrics[name] = {"min": min(values), "max": max(values)}

    sun = [l for l in lightings if l.flags & ac.AC_LIGHTING_STATE_VALID]
    band("sun_intensity", [math.sqrt(sum(v * v for v in l.sun_dir)) for l in sun])
    for channel, index in (("r", 0), ("g", 1), ("b", 2)):
        band(f"sun_color_{channel}", [float(_color_channels(l.sun_color)[index]) for l in sun])
        band(f"ambient_color_{channel}",
             [float(_color_channels(l.ambient_color)[index]) for l in sun])
    ambient = [l for l in lightings if l.flags & ac.AC_LIGHTING_AMBIENT_VALID]
    band("ambient_level", [l.ambient_level for l in ambient])
    return metrics


def _margin_for(name: str) -> float:
    if name == "sun_intensity":
        return INTENSITY_MARGIN
    if name == "ambient_level":
        return AMBIENT_MARGIN
    return float(COLOR_MARGIN)


def compare_to_baseline(metrics: dict, baseline: dict) -> list[str]:
    errors: list[str] = []
    if baseline.get("schema") != BASELINE_SCHEMA:
        return [f"unsupported baseline schema: {baseline.get('schema')}"]
    if int(baseline.get("protocol_version", 0)) != ac.PROTOCOL_VERSION:
        return [
            f"baseline protocol v{baseline.get('protocol_version')} "
            f"does not match v{ac.PROTOCOL_VERSION}"
        ]
    for name, base_band in baseline.get("metrics", {}).items():
        observed = metrics.get(name)
        if observed is None:
            errors.append(
                f"{name}: present in baseline but never valid in the probe samples "
                "(validity flag regression?)"
            )
            continue
        margin = _margin_for(name)
        low = base_band["min"] - margin
        high = base_band["max"] + margin
        if observed["min"] < low or observed["max"] > high:
            errors.append(
                f"{name}: observed [{observed['min']:.4f}, {observed['max']:.4f}] "
                f"drifted outside baseline [{base_band['min']:.4f}, "
                f"{base_band['max']:.4f}] +/- {margin}"
            )
    return errors


def probe_fixtures(paths: list[Path]) -> tuple[list[ac.Lighting], list[str]]:
    lightings: list[ac.Lighting] = []
    errors: list[str] = []
    for path in paths:
        try:
            bundle = fixture_io.read_fixture_bundle(path)
        except (OSError, ValueError, KeyError, TypeError) as exc:
            errors.append(f"{path}: {exc}")
            continue
        errors.extend(f"{path}: {e}" for e in fixture_io.validate_bundle(bundle))
        lightings.extend(s.header.lighting for s in bundle.snapshots)
    if not lightings and not errors:
        errors.append("no lighting samples found")
    return lightings, errors


def probe_live(duration: float, interval: float) -> tuple[list[ac.Lighting], list[str]]:
    lightings: list[ac.Lighting] = []
    errors: list[str] = []
    wall: list[float] = []
    with ac.open_bridge(write=False) as bridge:
        bridge.require_contract()
        deadline = time.monotonic() + duration
        while True:
            snapshot = bridge.snapshot()
            lightings.append(snapshot.header.lighting)
            wall.append(time.monotonic())
            errors.extend(ac.check_lighting(snapshot.header.lighting))
            if time.monotonic() >= deadline:
                break
            time.sleep(interval)
    # game_time is Timer::cur_time, the client's real-time master clock. A
    # backgrounded/throttled client legitimately advances slower than wall
    # speed (that is why bridge/src/fps_unthrottle.h exists), so only gross
    # decode breakage fails: a clock running backwards or absurdly fast.
    if len(lightings) >= 2 and wall[-1] > wall[0]:
        rate = (lightings[-1].game_time - lightings[0].game_time) / (wall[-1] - wall[0])
        if rate < 0.0 or rate > 10.0:
            errors.append(f"game_time advanced at {rate:.3f}x wall clock (decode drift)")
    return lightings, errors


def main(argv: list[str] | None = None) -> int:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    source = ap.add_mutually_exclusive_group(required=True)
    source.add_argument("--fixture", type=Path, nargs="+", help="fixture file(s) to probe")
    source.add_argument("--live", action="store_true", help="sample the live bridge")
    ap.add_argument("--duration", type=float, default=5.0, help="live sampling window seconds")
    ap.add_argument("--interval", type=float, default=0.25, help="seconds between live samples")
    ap.add_argument("--baseline", type=Path, help="baseline JSON to compare against")
    ap.add_argument("--record-baseline", type=Path,
                    help="write the observed bands as a new baseline JSON")
    ap.add_argument("--json", action="store_true", help="emit machine-readable JSON")
    args = ap.parse_args(argv)
    if args.live and (args.duration <= 0 or args.interval <= 0):
        ap.error("duration and interval must be positive")

    try:
        if args.fixture:
            lightings, errors = probe_fixtures(args.fixture)
        else:
            lightings, errors = probe_live(args.duration, args.interval)
    except ac.HarnessPreconditionError as exc:
        print(f"LIGHTING PROBE SKIPPED\n  precondition: {exc}")
        return 2

    metrics = collect_metrics(lightings)
    if args.baseline is not None:
        try:
            baseline = json.loads(args.baseline.read_text(encoding="ascii"))
        except (OSError, ValueError) as exc:
            errors.append(f"could not load baseline {args.baseline}: {exc}")
        else:
            errors.extend(compare_to_baseline(metrics, baseline))
    if args.record_baseline is not None:
        if errors:
            print(f"NOT writing baseline {args.record_baseline}: "
                  "refusing to record from samples that failed validation")
        else:
            args.record_baseline.write_text(json.dumps({
                "schema": BASELINE_SCHEMA,
                "protocol_version": ac.PROTOCOL_VERSION,
                "samples": len(lightings),
                "metrics": metrics,
            }, indent=2, sort_keys=True) + "\n", encoding="ascii")

    report = {
        "ok": not errors,
        "samples": len(lightings),
        "metrics": metrics,
        "errors": errors,
    }
    if args.json:
        print(json.dumps(report, indent=2, sort_keys=True))
    else:
        print("LIGHTING PROBE PASS" if not errors else "LIGHTING PROBE FAIL")
        print(f"  samples: {len(lightings)}")
        for name in sorted(metrics):
            band = metrics[name]
            print(f"  {name}: [{band['min']:.4f}, {band['max']:.4f}]")
        for error in errors:
            print(f"  FAIL: {error}")
    return 0 if not errors else 1


if __name__ == "__main__":
    sys.exit(main())
