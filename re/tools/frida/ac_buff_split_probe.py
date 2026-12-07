#!/usr/bin/env python3
"""Run buff_split_probe.js once against the live client and print its messages (#1926)."""

import argparse
import json
import time

import frida
import ac_frida_target  # attaches to this checkout's client by pid (#4718)

import _load


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--timeout", type=float, default=30.0)
    args = parser.parse_args()
    started = time.monotonic()
    finished = {"done": False}

    def on_message(message, data):
        payload = message.get("payload") if message.get("type") == "send" else message
        print(json.dumps({"s": round(time.monotonic() - started, 3), "p": payload},
                         ensure_ascii=True), flush=True)
        if isinstance(payload, dict) and payload.get("type") in ("done", "abort"):
            finished["done"] = True
        if message.get("type") == "error":
            finished["done"] = True

    session = ac_frida_target.attach()
    script = _load.load_script(session, "buff_split_probe", on_message)
    try:
        deadline = time.monotonic() + args.timeout
        while not finished["done"] and time.monotonic() < deadline:
            time.sleep(0.1)
        if not finished["done"]:
            print(json.dumps({"timeout": args.timeout}), flush=True)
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
