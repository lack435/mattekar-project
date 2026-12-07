#!/usr/bin/env python3
"""Validate and replay sanitized AC1Bridge frame fixtures offline."""
from __future__ import annotations

import argparse
import json
import sys
from pathlib import Path

try:
    from . import ac1_shmem as ac
    from . import combat_harness
    from . import fixture_io
except ImportError:  # direct script execution
    import ac1_shmem as ac
    import combat_harness
    import fixture_io


class FixtureBridge:
    def __init__(self, snapshots: list[ac.Snapshot]):
        self.snapshots = snapshots
        self.index = 0

    def snapshot(self) -> ac.Snapshot:
        if not self.snapshots:
            raise ac.HarnessPreconditionError("fixture has no frames")
        snap = self.snapshots[min(self.index, len(self.snapshots) - 1)]
        self.index += 1
        return snap


def validate_one(path: Path, args: argparse.Namespace) -> tuple[bool, dict]:
    errors: list[str] = []
    target_detail = None
    try:
        bundle = fixture_io.read_fixture_bundle(path)
        snapshots = list(bundle.snapshots)
    except (OSError, ValueError, KeyError, TypeError) as exc:
        return False, {"path": str(path), "ok": False, "errors": [str(exc)]}

    errors.extend(fixture_io.validate_bundle(bundle, require_in_world=args.require_in_world))
    if args.min_frames and len(snapshots) < args.min_frames:
        errors.append(f"fixture has {len(snapshots)} frame(s), expected at least {args.min_frames}")

    if args.combat_target:
        if len(snapshots) < 2:
            errors.append("combat target replay needs at least 2 frames")
        else:
            try:
                target, detail = combat_harness.pick_target(
                    FixtureBridge(snapshots[:2]),
                    explicit=None,
                    force=False,
                    max_range=args.max_range,
                    settle=0.0,
                )
                target_detail = detail
                target_detail["selected"] = ac.describe_object(target)
            except ac.HarnessPreconditionError as exc:
                errors.append(f"combat target replay failed: {exc}")

    spawned = 0
    despawned = 0
    # Activation (On/Off) state transitions: an object that stays present across two frames but flips
    # its motion command between On (0x0B) and Off (0x0C) -- a door/chest opening or closing, or a
    # device starting/stopping. Guards the fixture's representation of the activation feature.
    activation_transitions = 0
    activation_low = {0x0B, 0x0C}
    maps = [{obj.object_id: obj for obj in snapshot.objects} for snapshot in snapshots]
    for before_by_id, after_by_id in zip(maps, maps[1:]):
        spawned += len(after_by_id.keys() - before_by_id.keys())
        despawned += len(before_by_id.keys() - after_by_id.keys())
        for object_id in before_by_id.keys() & after_by_id.keys():
            before, after = before_by_id[object_id], after_by_id[object_id]
            before_cmd, after_cmd = before.anim_state & 0xFFFF, after.anim_state & 0xFFFF
            if before_cmd in activation_low and after_cmd in activation_low and before_cmd != after_cmd:
                activation_transitions += 1

    if getattr(args, "require_channels", False):
        if not snapshots or not any(snapshot.overrides for snapshot in snapshots):
            errors.append("fixture has no texture overrides")
        if not any(snapshot.part_swaps for snapshot in snapshots):
            errors.append("fixture has no part swaps")
        if not any(snapshot.pal_shifts for snapshot in snapshots):
            errors.append("fixture has no palette shifts")
        if not any(snapshot.palettes for snapshot in snapshots):
            errors.append("fixture has no palettes")
        if not any(snapshot.radar.valid and snapshot.radar.contacts for snapshot in snapshots):
            errors.append("fixture has no valid radar contacts")
        if bundle.overlay is None:
            errors.append("fixture has no overlay channel")
        if bundle.markers is None or not bundle.markers.markers:
            errors.append("fixture has no marker channel entries")
        if bundle.script_events is None or not bundle.script_events.events:
            errors.append("fixture has no script events")
        if bundle.inventory is None or not bundle.inventory.items:
            errors.append("fixture has no inventory channel entries")
        if bundle.vitals is None or not bundle.vitals.valid:
            errors.append("fixture has no valid vitals channel")
        if bundle.selection is None or not bundle.selection.valid:
            errors.append("fixture has no valid selection channel")
        if bundle.ui_events is None or not bundle.ui_events.events:
            errors.append("fixture has no semantic UI events")
        if bundle.action_bar is None or not bundle.action_bar.valid:
            errors.append("fixture has no valid action bar")
        if bundle.teleport is None or not bundle.teleport.active:
            errors.append("fixture has no active teleport channel")
    if getattr(args, "require_mirror_transitions", False):
        if spawned + despawned == 0:
            errors.append("fixture has no object spawn/despawn transition")
    if getattr(args, "require_activation", False):
        if activation_transitions == 0:
            errors.append("fixture has no On/Off activation state transition (door/chest/device)")

    return not errors, {
        "path": str(path),
        "ok": not errors,
        "frames": len(snapshots),
        "errors": errors,
        "combat_target": target_detail,
        "channels": {
            "overrides": sum(len(snapshot.overrides) for snapshot in snapshots),
            "part_swaps": sum(len(snapshot.part_swaps) for snapshot in snapshots),
            "pal_shifts": sum(len(snapshot.pal_shifts) for snapshot in snapshots),
            "palettes": sum(len(snapshot.palettes) for snapshot in snapshots),
            "radar_contacts": sum(len(snapshot.radar.contacts) for snapshot in snapshots),
            "overlay": bundle.overlay is not None,
            "markers": len(bundle.markers.markers) if bundle.markers is not None else 0,
            "script_events": len(bundle.script_events.events)
            if bundle.script_events is not None else 0,
            "inventory": len(bundle.inventory.items) if bundle.inventory is not None else 0,
            "vitals": bool(bundle.vitals is not None and bundle.vitals.valid),
            "selection": bool(bundle.selection is not None and bundle.selection.valid),
            "ui_events": len(bundle.ui_events.events) if bundle.ui_events is not None else 0,
            "action_bar": len(bundle.action_bar.spells) if bundle.action_bar is not None else 0,
            "teleport": bool(bundle.teleport is not None and bundle.teleport.active),
        },
        "transitions": {
            "spawned": spawned,
            "despawned": despawned,
            "activation_transitions": activation_transitions,
        },
    }


def main(argv: list[str] | None = None) -> int:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("fixtures", nargs="+", type=Path, help="fixture JSON path(s)")
    ap.add_argument("--require-in-world", action="store_true",
                    help="require AC_FRAME_IN_WORLD in every frame")
    ap.add_argument("--min-frames", type=int, default=1,
                    help="minimum frame count expected for each fixture")
    ap.add_argument("--combat-target", action="store_true",
                    help="run combat auto-target selection over the first two frames")
    ap.add_argument("--require-channels", action="store_true",
                    help="require every currently supported side channel")
    ap.add_argument("--require-mirror-transitions", action="store_true",
                    help="require object-set and action-generation changes")
    ap.add_argument("--require-activation", action="store_true",
                    help="require an On/Off (0x0B/0x0C) activation state transition (door/chest/device)")
    ap.add_argument("--max-range", type=float, default=35.0,
                    help="max combat target range when --combat-target is set")
    ap.add_argument("--json", action="store_true", help="emit machine-readable JSON")
    args = ap.parse_args(argv)

    results = [validate_one(path, args) for path in args.fixtures]
    ok = all(result[0] for result in results)
    reports = [result[1] for result in results]

    if args.json:
        print(json.dumps({"ok": ok, "fixtures": reports}, indent=2, sort_keys=True))
    else:
        print("FIXTURE REPLAY PASS" if ok else "FIXTURE REPLAY FAIL")
        for report in reports:
            status = "ok" if report["ok"] else "FAIL"
            print(f"  {status}: {report['path']} frames={report.get('frames', 0)}")
            for error in report["errors"]:
                print(f"    error: {error}")
            if report.get("combat_target"):
                target = report["combat_target"]["selected"]["id"]
                print(f"    combat_target: {target}")
            channels = report.get("channels", {})
            if channels:
                print(
                    "    channels: "
                    f"overrides={channels['overrides']} swaps={channels['part_swaps']} "
                    f"shifts={channels['pal_shifts']} palettes={channels['palettes']} "
                    f"radar={channels['radar_contacts']} "
                    f"overlay={'yes' if channels['overlay'] else 'no'} "
                    f"markers={channels['markers']} scripts={channels['script_events']} "
                    f"inventory={channels['inventory']} "
                    f"vitals={'yes' if channels['vitals'] else 'no'} "
                    f"selection={'yes' if channels['selection'] else 'no'} "
                    f"ui_events={channels['ui_events']} "
                    f"action_bar={channels['action_bar']} "
                    f"teleport={'yes' if channels['teleport'] else 'no'}"
                )
            transitions = report.get("transitions", {})
            if transitions:
                print(
                    "    transitions: "
                    f"spawned={transitions['spawned']} despawned={transitions['despawned']} "
                    f"activation={transitions.get('activation_transitions', 0)}"
                )
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
