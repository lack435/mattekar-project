#!/usr/bin/env python3
"""Run one bounded ADR 0023 cursor probe against the live test client."""

import argparse
import json
import os
import sys
import threading

import frida
import ac_frida_target  # attaches to this checkout's client by pid (#4718)

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import _load


PROBES = {
    "fence": "cursor_fence_p0_probe",
    "state": "cursor_state_p0_probe",
    "combat": "cursor_combat_p0_probe",
    "recall": "cursor_recall_p0_probe",
    "original-target": "original_view_cursor_target_probe",
    "original-scan": "original_view_cursor_scan_probe",
}


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("probe", choices=sorted(PROBES))
    parser.add_argument("--timeout", type=float, default=30.0)
    args = parser.parse_args()
    completed = threading.Event()
    terminal = {"payload": None, "error": None}

    try:
        session = ac_frida_target.attach()
    except Exception as error:
        sys.exit(f"could not attach to acclient.exe: {error}")

    def on_message(message, _data):
        if message.get("type") == "error":
            terminal["error"] = message
            completed.set()
            return
        if message.get("type") != "send":
            return
        payload = message.get("payload", {})
        print(json.dumps(payload, sort_keys=True), flush=True)
        message_type = str(payload.get("type", ""))
        if message_type.endswith("_result") or message_type.endswith("_error"):
            terminal["payload"] = payload
            completed.set()

    script = session.create_script(_load.read_script(PROBES[args.probe]))
    script.on("message", on_message)
    script.load()
    finished = completed.wait(args.timeout)
    try:
        script.unload()
    finally:
        session.detach()
    if not finished:
        sys.exit(f"cursor probe {args.probe} timed out after {args.timeout:g}s")
    if terminal["error"] is not None:
        sys.exit(json.dumps(terminal["error"], sort_keys=True))
    payload = terminal["payload"] or {}
    return 0 if payload.get("ok") is True else 1


if __name__ == "__main__":
    sys.exit(main())
