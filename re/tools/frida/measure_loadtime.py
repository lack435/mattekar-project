#!/usr/bin/env python3
"""Measure real destination-ready latency for the ADR 0012 load handshake.

Passive observer (frida-free, READ-ONLY: it never writes the shared region): watches the
v27 AcTeleport channel the bridge publishes and records one row per teleport -- destination
landblock/cell, indoor vs outdoor, and held_ms at release -- classifying each release as a
UE-ready release or the 15s wall-clock fail-safe. Use it to size that fail-safe from
measured worst-case latency (ADR 0012 P1 open question: "No measured stream time").

Ground truth is AcTeleport.held_ms, which the bridge itself maintains: AC_TP_ACTIVE goes set
when the bridge WITHHOLDS the client's 0xA1 ack, held_ms rises while withheld, and it clears
when the bridge replays the ack (a UE ue_ready match) or the fail-safe fires. So with a LIVE
UE driving ue_ready, held_ms at release IS the end-to-end UE destination-ready latency; with
NO live UE every hold runs to the fail-safe and you are measuring the backstop, not streaming.

Trigger teleports however you like (recall items, portals, client teleport events) while this
runs; each hold->release prints a row. Ctrl-C to stop and print a summary.

  py measure_loadtime.py                 # watch until Ctrl-C
  py measure_loadtime.py --failsafe-ms 30000   # override the bridge fail-safe constant
"""
import argparse
import mmap
import os
import struct
import sys
import time

sys.path.insert(0, os.path.abspath(os.path.join(
    os.path.dirname(__file__), "..", "..", "..", "bridge", "tools")))
import shmem_read as S  # noqa: E402

POLL_S = 0.02  # 50 Hz: fine enough that held_ms (bridge-maintained) is read at release


def open_ro():
    for name in S.NAMES:
        try:
            return mmap.mmap(-1, S.TOTAL, tagname=name, access=mmap.ACCESS_READ), name
        except OSError:
            continue
    sys.exit("v27 shared section not found -- is the bridge injected and a character in-world?")


def read_teleport(mm):
    # Seqlock read: retry if the writer is mid-update (odd seq) or laps us mid-read.
    for _ in range(8):
        seq0, flags, tele, lb, cell, held = struct.unpack_from("<6I", mm, S.TELEPORT_OFF)
        if seq0 & 1:
            continue
        seq1 = struct.unpack_from("<I", mm, S.TELEPORT_OFF)[0]
        if seq1 == seq0:
            return {"active": bool(flags & 1), "teleport_seq": tele, "dest_lb": lb,
                    "dest_cell": cell, "held_ms": held}
    return None


def indoors(cell_id):
    return (cell_id & 0xFFFF) >= 0x0100


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--failsafe-ms", type=int, default=30000,
                    help="bridge wall-clock fail-safe (a release at/above this is the backstop)")
    args = ap.parse_args()
    # A release within this margin of the fail-safe is counted as a fail-safe, not UE-ready.
    failsafe_floor = args.failsafe_ms - 500

    mm, name = open_ro()
    print(f"opened {name} (read-only); watching AcTeleport. Ctrl-C to stop.")
    print(f"{'#':>2} {'dest_lb':>7} {'kind':>7} {'dest_cell':>10} {'held_ms':>8}  release")
    print("-" * 52)

    rows = []            # (dest_lb, indoors, dest_cell, held_ms, failsafe)
    recorded = set()     # teleport_seq values already logged
    baseline_seq = None  # the seq present at startup (a prior, already-released hold -- skip it)
    n = 0
    # Detect a RELEASE by teleport_seq, not the active edge: the bridge retains the release
    # publish (active=false, held_ms=X, teleport_seq=N) in the channel until the NEXT hold, so
    # a completed teleport is observable as "not active, held_ms>0, a seq we haven't logged" --
    # this catches even a sub-poll-brief warm release that edge-detection would miss.
    try:
        while True:
            tp = read_teleport(mm)
            if tp is not None:
                seq = tp["teleport_seq"]
                if baseline_seq is None:
                    # Only skip a PRE-EXISTING released hold at startup; if a hold is active now,
                    # let it be recorded when it releases.
                    baseline_seq = seq if not tp["active"] else None
                    if baseline_seq is not None and tp["held_ms"] > 0:
                        recorded.add(seq)  # a stale completed hold from before we attached
                if (not tp["active"] and seq > 0 and seq not in recorded
                        and tp["held_ms"] > 0):
                    recorded.add(seq)
                    lb, cell, held = tp["dest_lb"], tp["dest_cell"], tp["held_ms"]
                    failsafe = held >= failsafe_floor
                    kind = "indoor" if indoors(cell) else "outdoor"
                    rows.append((lb, indoors(cell), cell, held, failsafe))
                    n += 1
                    tag = "FAIL-SAFE" if failsafe else "ue_ready"
                    print(f"{n:>2} 0x{lb:04X} {kind:>7} 0x{cell:08X} {held:>8}  {tag}")
            time.sleep(POLL_S)
    except KeyboardInterrupt:
        pass

    print("\n==== SUMMARY ====")
    if not rows:
        print("  no teleports observed.")
        return 0
    ready = [r for r in rows if not r[4]]
    failsafe = [r for r in rows if r[4]]
    print(f"  teleports: {len(rows)}  (ue_ready releases: {len(ready)}, fail-safe: {len(failsafe)})")
    if ready:
        worst = max(ready, key=lambda r: r[3])
        margin = args.failsafe_ms - worst[3]
        print(f"  worst ue_ready latency: {worst[3]} ms "
              f"(dest lb=0x{worst[0]:04X} {'indoor' if worst[1] else 'outdoor'})")
        print(f"  fail-safe margin at worst case: {margin} ms below the {args.failsafe_ms} ms backstop")
    if failsafe:
        print(f"  WARNING: {len(failsafe)} teleport(s) hit the fail-safe -- either UE was not "
              f"driving ue_ready, or real stream time exceeded the backstop. Not a stream-time "
              f"measurement for those rows.")
    return 0


if __name__ == "__main__":
    sys.exit(main())
