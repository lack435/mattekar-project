#!/usr/bin/env python3
"""Verify the v25 shared-memory animation-emote channel against the live client.

The v25 writer drives the channel. The merged later-actions probe is a passive
oracle only: it captures SetMotion calls and reads MI+16/MI+32 while each action
fires and drains. The script never closes or kills the client.
"""
from __future__ import annotations

import argparse
import json
import os
import subprocess
import sys
import time

from ac_later_actions import Log, Probe, _is_setmotion, _prologue


HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.abspath(os.path.join(HERE, "..", "..", ".."))
WRITER = os.path.join(REPO, "bridge", "tools", "ac_input_test.py")
READY = "0x41000003"
EMOTES = {
    "nod": "0x13000083",
    "cheer": "0x1300004c",
    "laugh": "0x13000080",
}


def verify_one(probe: Probe, name: str, max_seconds: float) -> dict:
    motion = EMOTES[name]
    baseline = probe.rpc.action_state()
    if baseline.get("action_active") or baseline.get("stance") != READY:
        raise RuntimeError(f"{name}: baseline is not idle Ready: {baseline}")

    armed = probe.rpc.capture_on()
    if not armed.get("ok"):
        raise RuntimeError(f"{name}: could not arm SetMotion capture: {armed}")

    proc = subprocess.Popen(
        [sys.executable, WRITER, name, str(max_seconds)],
        cwd=REPO,
        stdout=subprocess.PIPE,
        stderr=subprocess.STDOUT,
        text=True,
    )
    fired = drained = None
    stances = set()
    samples_valid = True
    t0 = time.time()
    try:
        deadline = t0 + max_seconds + 2.0
        while time.time() < deadline:
            state = probe.rpc.action_state()
            if not state.get("inWorld") or state.get("error"):
                samples_valid = False
            stances.add(state.get("stance"))
            elapsed = time.time() - t0
            if state.get("action_active") and fired is None:
                fired = elapsed
            if fired is not None and not state.get("action_active"):
                drained = elapsed
                break
            if proc.poll() is not None and fired is None:
                break
            time.sleep(0.01)
        output = proc.communicate(timeout=max_seconds + 2.0)[0]
    finally:
        if proc.poll() is None:
            proc.terminate()
            proc.wait(timeout=3)
        calls = probe.rpc.capture_off()

    end = probe.rpc.action_state()
    matching = [c for c in calls if c.get("motion", "").lower() == motion]
    ok = (
        proc.returncode == 0
        and len(matching) == 1
        and matching[0].get("fOn") == 1
        and len(calls) == 1
        and fired is not None
        and drained is not None
        and samples_valid
        and stances == {READY}
        and end.get("stance") == READY
        and not end.get("action_active")
    )
    return {
        "name": name,
        "motion": motion,
        "ok": ok,
        "setmotion_calls": calls,
        "fired_at_s": fired,
        "drained_at_s": drained,
        "action_duration_s": (drained - fired) if fired is not None and drained is not None else None,
        "stance_values_seen": sorted(s for s in stances if s),
        "samples_valid": samples_valid,
        "end": end,
        "writer_output": output.strip().splitlines(),
    }


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--log", default=None, help="optional ASCII JSONL probe log")
    ap.add_argument("--max-seconds", type=float, default=4.0)
    args = ap.parse_args()
    log = Log(args.log)
    probe = Probe(log)
    results = []
    try:
        probe.open()
        if not _is_setmotion(_prologue(probe, "SetMotion", "0x18C140")):
            raise RuntimeError("SetMotion prologue mismatch")
        for name in ("nod", "cheer", "laugh"):
            result = verify_one(probe, name, args.max_seconds)
            results.append(result)
            print(json.dumps(result, sort_keys=True))
            if not result["ok"]:
                return 1
    finally:
        probe.close()
        log.close()
    print(json.dumps({"ok": True, "verified": [r["name"] for r in results]}, sort_keys=True))
    return 0


if __name__ == "__main__":
    sys.exit(main())
