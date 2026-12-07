#!/usr/bin/env python3
"""Queue one explicit advancement through a retail client receiver."""

import argparse
import json
import os
import time

import frida
import ac_frida_target  # attaches to this checkout's client by pid (#4718)

import _load


HERE = os.path.dirname(os.path.abspath(__file__))


def parse_int(value):
    return int(value, 0)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument(
        "kind", choices=("attribute", "vital", "skill", "train"), nargs="?"
    )
    parser.add_argument("target", type=parse_int, nargs="?")
    parser.add_argument("cost", type=parse_int, nargs="?")
    parser.add_argument("--status-only", action="store_true")
    parser.add_argument("--watch", type=float, default=5.0)
    args = parser.parse_args()

    if not args.status_only and (
        args.kind is None or args.target is None or args.cost is None
    ):
        parser.error("kind, target, and cost are required unless --status-only is used")

    started = time.monotonic()

    def on_message(message, data):
        elapsed = round(time.monotonic() - started, 3)
        payload = message.get("payload") if message.get("type") == "send" else message
        print(
            json.dumps({"elapsed": elapsed, "payload": payload}, ensure_ascii=True),
            flush=True,
        )

    session = ac_frida_target.attach()
    script = _load.load_script(
        session, "character_raise_probe", on_message, HERE
    )
    try:
        status = script.exports_sync.status()
        print(json.dumps({"status": status}, ensure_ascii=True), flush=True)
        if args.status_only:
            return
        script.exports_sync.queue(args.kind, args.target, args.cost)
        time.sleep(args.watch)
        print(
            json.dumps(
                {"final_status": script.exports_sync.status()}, ensure_ascii=True
            ),
            flush=True,
        )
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
