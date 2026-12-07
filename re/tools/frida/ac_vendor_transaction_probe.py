#!/usr/bin/env python3
"""Queue one explicit P5b vendor transaction through the retail sender."""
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
    parser.add_argument("kind", choices=("buy", "sell"))
    parser.add_argument("vendor_iid", type=parse_int)
    parser.add_argument("currency_wcid", type=parse_int)
    parser.add_argument("item_iid", type=parse_int)
    parser.add_argument("quantity", type=int)
    parser.add_argument("--watch", type=float, default=12.0)
    args = parser.parse_args()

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
        session, "vendor_transaction_probe", on_message, HERE
    )
    try:
        deadline = time.monotonic() + 3.0
        status = script.exports_sync.status()
        while status["vendorIid"] == "0x00000000" and time.monotonic() < deadline:
            time.sleep(0.1)
            status = script.exports_sync.status()
        print(json.dumps({"status": status}, ensure_ascii=True), flush=True)
        script.exports_sync.queue(
            args.kind,
            args.vendor_iid,
            args.currency_wcid,
            [{"iid": args.item_iid, "quantity": args.quantity}],
        )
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
