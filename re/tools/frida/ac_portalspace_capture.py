#!/usr/bin/env python3
"""Capture the whole portal-space gap as a backbuffer time-series + blit counts.

py portal_series_run.py [lifestone|marketplace]
Writes gapNN.png for each captured frame + prints the per-frame timeline summary.
"""
import os
import sys
import time

import frida
import ac_frida_target  # attaches to this checkout's client by pid (#4718)
from PIL import Image

import _load  # sibling: resolves the script's `// #include _endscene.js`

HERE = os.path.dirname(os.path.abspath(__file__))
OUT = os.path.join(HERE, "series")


def main():
    dest = sys.argv[1] if len(sys.argv) > 1 else "marketplace"
    os.makedirs(OUT, exist_ok=True)
    for f in os.listdir(OUT):
        if f.endswith(".png"):
            os.remove(os.path.join(OUT, f))

    sess = ac_frida_target.attach()
    sc = sess.create_script(_load.read_script("portalspace_capture", HERE))

    saved = []

    def on_message(msg, data):
        if msg.get("type") == "send":
            p = msg["payload"]
            if p.get("type") == "frame":
                w, h, pitch = p["w"], p["h"], p["pitch"]
                img = Image.frombuffer("RGBA", (w, h), bytes(data), "raw", "BGRA", pitch, 1).convert("RGB")
                out = os.path.join(OUT, f"{p['tag']}.png")
                img.save(out)
                saved.append((p["tag"], p["meta"]))
                print(f"  saved {p['tag']}  meta={p['meta']}")
            else:
                print("  evt:", p)
        else:
            print("  err:", msg)

    sc.on("message", on_message)
    sc.load()

    sc.exports_sync.start()
    fire = sc.exports_sync.fire_lifestone if dest == "lifestone" else sc.exports_sync.fire_marketplace
    print(f">>> firing {dest} recall; time-series capturing the gap")
    print("    recall returned:", fire())

    t_end = time.time() + 34
    while time.time() < t_end:
        time.sleep(1.0)
        st = sc.exports_sync.stats()
        # stop early if we already grabbed a full set and the gap is over
        if st["capCount"] >= 40:
            break

    tl = sc.exports_sync.timeline()
    print("\n=== gap timeline summary ===")
    for k, v in tl.items():
        if k != "blitFrameSample":
            print(f"  {k:18} = {v}")
    print("  blitFrameSample:", tl["blitFrameSample"])
    print(f"\n  {len(saved)} frames saved to {OUT}")

    time.sleep(0.5)
    try:
        sc.unload(); sess.detach()
    except Exception:
        pass
    return 0


if __name__ == "__main__":
    sys.exit(main())
