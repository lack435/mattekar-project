#!/usr/bin/env python3
"""Live bridge smoke test.

This checks an already-running client + injected bridge. It never launches,
closes, or kills acclient.exe.
"""
from __future__ import annotations

import argparse
import json
import sys
import time

try:
    from . import ac1_shmem as ac
except ImportError:  # direct script execution
    import ac1_shmem as ac


def _status_bits(status: int) -> list[str]:
    names = []
    if status & 1:
        names.append("mapped")
    if status & 2:
        names.append("hook_installed")
    if status & 4:
        names.append("hook_failed")
    if status & 8:
        names.append("hook_firing")
    if status & 0x10:
        names.append("fail_safe_release")
    if status & 0x20:
        names.append("sim_only")
    if status & 0x40:
        names.append("world_skip")
    if status & 0x80:
        names.append("gpu_realtime")
    return names


def run(duration: float) -> tuple[int, dict]:
    checks: list[dict] = []

    def check(name: str, ok: bool, detail: str = "") -> None:
        checks.append({"name": name, "ok": bool(ok), "detail": detail})

    with ac.open_bridge(write=False) as bridge:
        first = bridge.snapshot()
        ctl = first.control
        player = first.player
        input_state = bridge.input_state()

        check("magic", ctl.magic == ac.MAGIC, f"0x{ctl.magic:08X}")
        check("protocol", ctl.version == ac.PROTOCOL_VERSION, f"v{ctl.version}")
        check("status_hook_installed", bool(ctl.status & 2), f"status={ctl.status}")
        check("status_hook_firing", bool(ctl.status & 8), f"status={ctl.status}")
        check("in_world", first.header.in_world, f"flags=0x{first.header.flags:X}")
        check("player_object_present", player is not None, f"0x{first.header.player_object_id:08X}")
        if player is not None:
            check("player_placed", player.cell_id != 0, f"cell=0x{player.cell_id:08X}")
        check("input_released", input_state.buttons == 0, f"buttons=0x{input_state.buttons:X}")

        time.sleep(max(duration, 0.0))
        second = bridge.snapshot()
        advanced = second.header.frame_index > first.header.frame_index
        check(
            "frame_advances",
            advanced,
            f"{first.header.frame_index}->{second.header.frame_index}",
        )

        ok = all(c["ok"] for c in checks)
        report = {
            "ok": ok,
            "section": ctl.section_name,
            "writer_pid": ctl.writer_pid,
            "status": ctl.status,
            "status_bits": _status_bits(ctl.status),
            "frame_index_before": first.header.frame_index,
            "frame_index_after": second.header.frame_index,
            "object_count": second.header.object_count,
            "player_object_id": f"0x{second.header.player_object_id:08X}",
            "checks": checks,
        }
        return (0 if ok else 1), report


def main(argv: list[str] | None = None) -> int:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--duration", type=float, default=2.0,
                    help="seconds to wait while checking frame advancement")
    ap.add_argument("--json", action="store_true", help="emit machine-readable JSON")
    args = ap.parse_args(argv)

    try:
        rc, report = run(args.duration)
    except ac.HarnessPreconditionError as exc:
        report = {"ok": False, "precondition": str(exc)}
        rc = 2

    if args.json:
        print(json.dumps(report, indent=2, sort_keys=True))
    else:
        if report.get("ok"):
            print("LIVE SMOKE PASS")
        else:
            print("LIVE SMOKE FAIL" if rc == 1 else "LIVE SMOKE SKIPPED")
        if "precondition" in report:
            print(f"  precondition: {report['precondition']}")
        else:
            print(f"  section: {report['section']}")
            print(f"  writer_pid: {report['writer_pid']}")
            print(f"  status: {report['status']} ({', '.join(report['status_bits'])})")
            print(f"  frame: {report['frame_index_before']} -> {report['frame_index_after']}")
            print(f"  objects: {report['object_count']} player={report['player_object_id']}")
            for check in report["checks"]:
                mark = "ok" if check["ok"] else "FAIL"
                print(f"  {mark}: {check['name']} {check['detail']}")
    return rc


if __name__ == "__main__":
    sys.exit(main())
