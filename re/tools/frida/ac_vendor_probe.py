#!/usr/bin/env python3
"""Live read-only discovery driver for ADR 0017 P5a vendor sessions.

Load this before opening a selected vendor:

    py re/tools/frida/ac_vendor_probe.py --watch 45

The driver appends every hook event and the final retained snapshot to
vendor_probe_capture.jsonl. It never stages, buys, sells, or sends a shop event.
"""
import argparse
import json
import os
import time

import frida
import ac_frida_target  # attaches to this checkout's client by pid (#4718)

import _load

HERE = os.path.dirname(os.path.abspath(__file__))
OUT = os.path.join(HERE, "vendor_probe_capture.jsonl")


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--watch", type=float, default=45.0)
    parser.add_argument("--max-items", type=int, default=256)
    parser.add_argument("--disassemble-rva", type=lambda value: int(value, 0))
    parser.add_argument("--instruction-count", type=int, default=64)
    args = parser.parse_args()

    events = []
    started = time.monotonic()

    def on_message(message, data):
        elapsed = time.monotonic() - started
        if message.get("type") == "send":
            payload = message["payload"]
        else:
            payload = {"type": "frida_error", "message": message}
        record = {"elapsed": round(elapsed, 3), "payload": payload}
        events.append(record)
        kind = payload.get("type", "unknown")
        if kind in {
            "ready",
            "recv_open_vendor",
            "vendor_committed",
            "open_vendor_return",
            "recv_close_vendor",
            "close_vendor",
            "vendor_range_exit",
            "shop_event_observed",
            "install_skip",
        }:
            print(json.dumps(record, ensure_ascii=True), flush=True)

    session = ac_frida_target.attach()
    script = _load.load_script(session, "vendor_probe", on_message, HERE)
    try:
        if args.disassemble_rva is not None:
            print(
                json.dumps(
                    script.exports_sync.disassemble(
                        args.disassemble_rva, args.instruction_count
                    ),
                    ensure_ascii=True,
                    indent=2,
                ),
                flush=True,
            )
            return
        print(
            f"vendor probe loaded; open the selected vendor within {args.watch:.0f}s",
            flush=True,
        )
        deadline = time.monotonic() + args.watch
        while time.monotonic() < deadline:
            time.sleep(0.25)
        snapshot = script.exports_sync.snapshot(args.max_items)
        final = {
            "elapsed": round(time.monotonic() - started, 3),
            "payload": {"type": "final_snapshot", "snapshot": snapshot},
        }
        events.append(final)
        print(json.dumps(final, ensure_ascii=True, indent=2), flush=True)
        with open(OUT, "a", encoding="ascii") as handle:
            for record in events:
                handle.write(json.dumps(record, ensure_ascii=True) + "\n")
        print(f"capture: {OUT}", flush=True)
    finally:
        try:
            script.unload()
        except Exception:
            pass
        try:
            session.detach()
        except Exception:
            pass


if __name__ == "__main__":
    main()
