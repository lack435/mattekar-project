#!/usr/bin/env python3
"""Capture sanitized AC1Bridge frame fixtures from an existing live bridge."""
from __future__ import annotations

import argparse
import sys
import time
from pathlib import Path

try:
    from . import ac1_shmem as ac
    from . import fixture_io
except ImportError:  # direct script execution
    import ac1_shmem as ac
    import fixture_io


def run(out: Path, frames: int, interval: float, purpose: str, channels: bool = False) -> int:
    snapshots = []
    overlay = None
    markers = None
    script_events = None
    inventory = None
    vitals = None
    selection = None
    ui_events = None
    action_bar = None
    with ac.open_bridge(write=False) as bridge:
        bridge.require_contract()
        for index in range(max(frames, 1)):
            snapshots.append(bridge.snapshot())
            if index + 1 < frames:
                time.sleep(max(interval, 0.0))
        if channels:
            overlay = bridge.read_overlay()
            markers = bridge.read_markers()
            script_events = bridge.read_script_events()
            inventory = bridge.read_inventory()
            vitals = bridge.read_vitals()
            selection = bridge.read_selection()
            ui_events = bridge.read_ui_events()
            action_bar = bridge.read_action_bar()
    fixture_io.write_fixture(
        out,
        snapshots,
        purpose=purpose,
        overlay=overlay,
        markers=markers,
        script_events=script_events,
        inventory=inventory,
        vitals=vitals,
        selection=selection,
        ui_events=ui_events,
        action_bar=action_bar,
    )
    print(f"captured {len(snapshots)} frame(s) to {out}")
    return 0


def main(argv: list[str] | None = None) -> int:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--out", required=True, type=Path, help="fixture JSON path to write")
    ap.add_argument("--frames", type=int, default=1, help="number of snapshots to capture")
    ap.add_argument("--interval", type=float, default=0.1, help="seconds between snapshots")
    ap.add_argument("--purpose", default="", help="short fixture purpose")
    ap.add_argument("--channels", action="store_true",
                    help="also capture overlay, marker, script-event, inventory, vitals, "
                         "selection, UI-event, and action-bar channels")
    args = ap.parse_args(argv)

    try:
        return run(args.out, args.frames, args.interval, args.purpose, channels=args.channels)
    except ac.HarnessPreconditionError as exc:
        print(f"capture skipped: {exc}")
        return 2


if __name__ == "__main__":
    sys.exit(main())
