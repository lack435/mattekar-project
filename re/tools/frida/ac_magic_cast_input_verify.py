#!/usr/bin/env python3
"""Verify the v26 shared-memory MAGIC-CAST input channel against the live client.

The v26 bridge drives casts: the writer stores spell_id + bumps cast_seq in the
bridge input region, and the bridge (on its own EndScene hook) calls the client's
own ClientMagicSystem::CastSpell exactly once per new sequence. This harness is the
end-to-end gate for that path -- distinct from ac_magic_cast.py, which drives casts
through the cast.js frida DRIVER (that owns EndScene via replaceFast and CANNOT
coexist with the injected bridge, which also hooks EndScene).

The merged passive probe (magic_cast_probe.js) is the ONLY oracle: it hooks the send
funnel, the CastSpell producer chain, the UI busy counter, and the server UseDone
read-only, and reads live m_cBusy + mana. It never owns EndScene and never calls into
the client, so it coexists with the bridge and its Interceptor.attach hooks fire for
the casts the BRIDGE issues (the bridge's CastSpell call is ordinary native code, not
a nested frida hook, so there is no nested-hook blindness).

It demonstrates, per re/offsets/magic-cast.md:
  1. one known self-buff -> exactly one CastSpell chain + one outbound 0x4A order;
  2. m_cBusy goes baseline -> +1 -> baseline through the server UseDone (0x1C7);
  3. three sequential accepted casts each return to baseline (no accumulation);
  4. an invalid spell id -> no order and no busy change (CastSpell no-ops silently);
  5. a stale / disabled-written cast_seq never replays a cast (the bridge latch).

PRECONDITIONS (checked or documented, never inferred):
  - a caster character in-world with the v26 bridge injected;
  - for the ACCEPTED cases (1-3), the character is in a SETTLED MAGIC stance -- the
    SERVER accepts a cast only from a settled magic stance, and this channel does NOT
    manage stance (draw the wand and wait ~3 s before running). A cast from an
    unsettled/wrong stance still emits the order and still balances m_cBusy, but the
    server refuses it (no mana drop); the harness reports accept vs refuse from mana.

  py ac_magic_cast_input_verify.py --self-buff 0x6            # spell id 0x6 (Heal Self I)
  py ac_magic_cast_input_verify.py --self-buff 0x6 --log cast.jsonl
"""
from __future__ import annotations

import argparse
import atexit
import ctypes
import json
import mmap
import os
import struct
import sys
import time
from ctypes import wintypes

import frida
import ac_frida_target  # attaches to this checkout's client by pid (#4718)

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.abspath(os.path.join(HERE, "..", "..", ".."))
PROBE_JS = os.path.join(HERE, "magic_cast_probe.js")
BRIDGE_TOOLS = os.path.join(REPO, "bridge", "tools")
if BRIDGE_TOOLS not in sys.path:
    sys.path.insert(0, BRIDGE_TOOLS)

from shmem_read import (  # noqa: E402
    NAMES, MAGIC, PROTOCOL_VERSION, CONTROL_SIZE, FRAME_SIZE, INPUT_OFF, TOTAL,
)

AC_INPUT_ENABLED = 1
INPUT_MUTEX_NAMES = ("Global\\AC1Bridge.InputMutex", "Local\\AC1Bridge.InputMutex")
# AcInput field offsets within the input block (see ac_bridge_protocol.h).
OFF_SPELL_ID = 48
OFF_CAST_SEQ = 52
FRAME_PLAYER_OFF = 8  # AcFrameHeader.player_object_id


class Writer:
    """Owns the bridge input region + the named input mutex for the whole run, so we
    can heartbeat, publish casts, and toggle the ENABLED gate with full control."""

    def __init__(self):
        self._mutex = None
        self._seq = 1
        k32 = ctypes.WinDLL("kernel32", use_last_error=True)
        k32.OpenFileMappingW.restype = wintypes.HANDLE
        k32.OpenFileMappingW.argtypes = (wintypes.DWORD, wintypes.BOOL, wintypes.LPCWSTR)
        k32.CreateMutexW.restype = wintypes.HANDLE
        k32.CreateMutexW.argtypes = (ctypes.c_void_p, wintypes.BOOL, wintypes.LPCWSTR)
        k32.WaitForSingleObject.argtypes = (wintypes.HANDLE, wintypes.DWORD)
        k32.ReleaseMutex.argtypes = (wintypes.HANDLE,)
        k32.CloseHandle.argtypes = (wintypes.HANDLE,)
        self._k32 = k32
        h, name = None, None
        for n in NAMES:
            h = k32.OpenFileMappingW(0x0002, False, n)  # FILE_MAP_WRITE
            if h:
                name = n
                break
        if not h:
            raise RuntimeError(f"bridge shared memory {NAMES} not found (bridge injected? in-world?)")
        mutex_name = INPUT_MUTEX_NAMES[0] if name.startswith("Global\\") else INPUT_MUTEX_NAMES[1]
        mutex = k32.CreateMutexW(None, False, mutex_name)
        if not mutex:
            k32.CloseHandle(h)
            raise RuntimeError(f"could not open input-writer mutex {mutex_name}")
        if k32.WaitForSingleObject(mutex, 5000) not in (0, 0x80):
            k32.CloseHandle(mutex)
            k32.CloseHandle(h)
            raise RuntimeError(f"input-writer mutex {mutex_name} is busy; refusing to race another writer")
        self._mutex = mutex
        atexit.register(self.close)
        try:
            self.mm = mmap.mmap(-1, TOTAL, tagname=name, access=mmap.ACCESS_WRITE)
        finally:
            k32.CloseHandle(h)
        magic, version = struct.unpack_from("<2I", self.mm, 0)
        if magic != MAGIC:
            raise RuntimeError("magic mismatch -- bridge not initialized yet?")
        if version != PROTOCOL_VERSION:
            raise RuntimeError(f"protocol drift: bridge v{version}, tool v{PROTOCOL_VERSION}")

    def player_iid(self) -> int:
        (active,) = struct.unpack_from("<I", self.mm, 8)
        base = CONTROL_SIZE + (active & 1) * FRAME_SIZE
        return struct.unpack_from("<I", self.mm, base + FRAME_PLAYER_OFF)[0]

    def cast_seq(self) -> int:
        return struct.unpack_from("<I", self.mm, INPUT_OFF + OFF_CAST_SEQ)[0]

    def _write_input(self, flags: int, buttons: int = 0) -> None:
        struct.pack_into("<3I", self.mm, INPUT_OFF, self._seq, flags, buttons)
        self._seq += 1

    def heartbeat(self, seconds: float, flags: int = AC_INPUT_ENABLED) -> None:
        end = time.time() + seconds
        while time.time() < end:
            self._write_input(flags)
            time.sleep(1 / 120)

    def heartbeat_frame(self, flags: int = AC_INPUT_ENABLED) -> None:
        """One heartbeat frame -- keeps the bridge non-stale during a measurement poll
        (a real UE writer heartbeats every frame). The heartbeat bumps input.seq only,
        NOT cast_seq, so it never re-fires the one-shot cast."""
        self._write_input(flags)

    def publish_cast(self, spell_id: int) -> int:
        # v34 publishes the adjacent v26 spell/counter fields as one aligned 64-bit pair.
        seq = (self.cast_seq() + 1) & 0xFFFFFFFF
        struct.pack_into("<Q", self.mm, INPUT_OFF + OFF_SPELL_ID,
                         (seq << 32) | (spell_id & 0xFFFFFFFF))
        return seq

    def close(self) -> None:
        if self._mutex is not None:
            self._k32.ReleaseMutex(self._mutex)
            self._k32.CloseHandle(self._mutex)
            self._mutex = None
        mm = getattr(self, "mm", None)
        if mm is not None:
            mm.close()
            self.mm = None


class Probe:
    """The passive magic_cast_probe.js oracle. Read-only; never owns EndScene."""

    def __init__(self):
        self.session = ac_frida_target.attach()
        self.ready = {}
        self.installs = []
        try:
            with open(PROBE_JS, encoding="ascii") as f:
                self.script = self.session.create_script(f.read())
            self.script.on("message", self._on_message)
            self.script.load()
            time.sleep(0.3)
        except Exception:
            self.close()
            raise

    def _on_message(self, msg, data):
        if msg.get("type") != "send":
            return
        p = msg["payload"]
        if p.get("type") == "ready":
            self.ready = p
        elif p.get("type") == "install_skip":
            self.installs.append(p)

    def prologues(self):
        return self.script.exports_sync.prologues()

    def drain(self):
        return self.script.exports_sync.drain()

    def counts(self):
        return self.script.exports_sync.counts()

    def mana(self):
        return self.script.exports_sync.mana()

    def busy_value(self):
        return self.script.exports_sync.busy_value()

    def spell_info(self, spell):
        return self.script.exports_sync.spell_info(spell & 0xFFFFFFFF)

    def close(self):
        sc = getattr(self, "script", None)
        if sc is not None:
            try:
                sc.unload()
            except Exception:
                pass
        try:
            self.session.detach()
        except Exception:
            pass


def _s32(v):
    """m_cBusy is an unsigned uint32 semantically a counter that can UNDERFLOW below
    zero; read as signed so an underflow reads -1, not 4.29e9."""
    if v is None:
        return None
    return v - 0x100000000 if v >= 0x80000000 else v


def poll_series(probe: Probe, writer: "Writer", seconds: float, settle: float = 0.05):
    """Sample mana + live m_cBusy across the post-cast window WHILE heartbeating, so the
    bridge stays non-stale (a real writer heartbeats every frame). The busy DECREMENT is
    the server's UseDone, which lands seconds after the synchronous +1, so the whole
    window must be watched. The heartbeat bumps input.seq only, never cast_seq."""
    end = time.time() + seconds
    series = []
    while time.time() < end:
        writer.heartbeat_frame()
        series.append({"mana": probe.mana(), "busy": probe.busy_value()})
        time.sleep(settle)
    return series


def cast_orders(events):
    return [e for e in events if e.get("type") == "order" and e.get("kind") == "weenie"
            and e.get("opcode") in (0x48, 0x4A)]


def castspell_chain(events):
    return [e for e in events if e.get("type") == "chain" and e.get("name") == "CastSpell"]


def drive_and_measure(probe: Probe, writer: Writer, label: str, spell_id, *,
                      publish: bool, post_wait: float):
    """Snapshot, drive one cast (or a no-op stale case), poll the window, and measure
    the busy trajectory + accept signal exactly like ac_magic_cast.py's scenario()."""
    probe.drain()
    # Prime a heartbeat so the bridge is FRESH (not past STALE_MS) at publish time --
    # otherwise the stale gate, not CastSpell, decides whether the cast dispatches, and
    # the invalid-spell scenario would pass vacuously.
    writer.heartbeat(0.4)
    counts0 = probe.counts()
    busy0 = probe.busy_value()
    mana0 = probe.mana()
    published_seq = writer.publish_cast(spell_id) if publish else None
    series = poll_series(probe, writer, post_wait)
    d = probe.drain()
    counts1 = probe.counts()
    busy1 = probe.busy_value()
    mana1 = probe.mana()
    for ev in d["events"]:
        ev["scenario"] = label
    busies = [_s32(busy0)] + [_s32(s["busy"]) for s in series] + [_s32(busy1)]
    busies = [b for b in busies if b is not None]
    manas = [m for m in ([mana0] + [s["mana"] for s in series] + [mana1]) if m is not None]
    orders = cast_orders(d["events"])
    return {
        "label": label,
        "published_cast_seq": published_seq,
        "orders": orders,
        "order_opcodes": [hex(o["opcode"]) for o in orders],
        "castspell_chain_count": len(castspell_chain(d["events"])),
        "counts_delta": {k: counts1[k] - counts0[k] for k in counts0},
        "busy_before": _s32(busy0), "busy_after": _s32(busy1),
        "busy_peak": max(busies) if busies else None,
        "busy_min": min(busies) if busies else None,
        "busy_returned_to_baseline": (_s32(busy0) is not None and _s32(busy1) == _s32(busy0)),
        "busy_went_negative": (min(busies) < 0 if busies else False),
        "usedone_seen": any(e.get("type") == "usedone" for e in d["events"]),
        "usedone_etypes": [e.get("etype") for e in d["events"] if e.get("type") == "usedone"],
        "mana_before": mana0, "mana_after": mana1,
        "mana_dropped": (mana0 is not None and manas and min(manas) < mana0),
        "events": d["events"],
    }


def one_order_for(win, spell_id, player_iid, expect_self):
    """A single outbound cast order carrying our spell id. For a self-targeted spell the
    client MUST resolve target==player (a wrong target is a real regression, not a nit)."""
    orders = win["orders"]
    if len(orders) != 1:
        return False, f"expected 1 order, saw {len(orders)}"
    o = orders[0]
    o_spell = o.get("spell") or 0
    if o_spell != (spell_id & 0xFFFFFFFF):
        return False, f"order spell 0x{o_spell:X} != requested 0x{spell_id:X}"
    if o["opcode"] == 0x4A and expect_self and player_iid:
        tgt = o.get("target") or 0
        if tgt not in (player_iid, 0):
            return False, f"self-buff resolved target 0x{tgt:08X} != player 0x{player_iid:08X}"
    return True, "ok"


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--self-buff", required=True,
                    help="a KNOWN self-targeted spell id to cast (hex ok, e.g. 0x6)")
    ap.add_argument("--log", default=None, help="optional ASCII JSONL result log")
    ap.add_argument("--post-wait", type=float, default=9.0,
                    help="seconds to poll after each cast (covers the server UseDone)")
    args = ap.parse_args()
    spell = int(args.self_buff, 16) if args.self_buff.lower().startswith("0x") else int(args.self_buff)
    if spell <= 0:
        ap.error("--self-buff must be a nonzero spell id")

    log = open(args.log, "w", encoding="ascii") if args.log else None

    def record(obj):
        print(json.dumps({k: v for k, v in obj.items() if k != "events"}, sort_keys=True))
        if log:
            log.write(json.dumps(obj, sort_keys=True) + "\n")
            log.flush()

    probe = None
    writer = None
    results = []
    try:
        probe = Probe()
        # Signature-check every hooked target before trusting the oracle.
        suspect = [n for n, info in probe.prologues().items() if not info.get("ok")]
        if suspect:
            raise RuntimeError(f"probe prologue mismatch on {suspect} -- aborting")
        writer = Writer()
        player = writer.player_iid()
        info = probe.spell_info(spell)
        print(f"attached; probe installed={probe.ready.get('installed')}; "
              f"player=0x{player:08X}; spell 0x{spell:X} info={info}")
        if not info:
            raise RuntimeError(f"spell 0x{spell:X} is not in the client spell table "
                               "(known-spell precondition) -- pick one from the spellbook")
        if not info.get("selfTargeted"):
            print("WARNING: --self-buff spell is NOT self-targeted; a targeted cast needs a "
                  "selected object, and the target check will read the selection, not the player")

        # Prime: heartbeat ENABLED so the bridge latches the CURRENT cast_seq as baseline
        # (a pre-existing count must never fire a phantom cast on attach).
        writer.heartbeat(1.0)

        # 1) one known self-buff -> exactly one CastSpell chain + one 0x4A order.
        w1 = drive_and_measure(probe, writer, "self_buff", spell, publish=True, post_wait=args.post_wait)
        ok_order, order_detail = one_order_for(w1, spell, player, bool(info.get("selfTargeted")))
        w1["one_chain"] = w1["castspell_chain_count"] == 1
        w1["one_order"] = len(w1["orders"]) == 1
        w1["order_detail"] = order_detail
        # 2) busy baseline -> +1 -> baseline through the server UseDone.
        w1["busy_lifecycle_ok"] = (w1["busy_returned_to_baseline"] and not w1["busy_went_negative"]
                                   and w1["usedone_seen"])
        w1["ok"] = (w1["one_chain"] and w1["one_order"] and ok_order
                    and w1["busy_lifecycle_ok"])
        record(w1)
        results.append(w1)

        # 3) three sequential accepted casts each return to baseline (no accumulation).
        rep_ok = True
        baselines = []
        for i in range(3):
            writer.heartbeat(0.4)
            wi = drive_and_measure(probe, writer, f"repeat_{i+1}", spell,
                                   publish=True, post_wait=args.post_wait)
            wi["one_order"] = len(wi["orders"]) == 1
            wi["ok"] = (wi["one_order"] and wi["busy_returned_to_baseline"]
                        and not wi["busy_went_negative"] and wi["usedone_seen"])
            baselines.append(wi["busy_after"])
            rep_ok = rep_ok and wi["ok"]
            record(wi)
            results.append(wi)
        no_accum = all(b == baselines[0] for b in baselines if b is not None)

        # 4) invalid spell -> no order, no busy change (CastSpell no-ops silently).
        invalid = 0xFFFF
        while probe.spell_info(invalid):
            invalid -= 1
        w4 = drive_and_measure(probe, writer, "invalid", invalid, publish=True, post_wait=2.0)
        w4["no_order"] = len(w4["orders"]) == 0
        w4["no_busy_change"] = (w4["busy_returned_to_baseline"] and not w4["busy_went_negative"])
        w4["ok"] = w4["no_order"] and w4["no_busy_change"]
        record(w4)
        results.append(w4)

        # 5) stale / disabled-written cast_seq never replays. Bump cast_seq with a valid
        #    spell WHILE INPUT IS DISABLED (the bridge consumes/latches the counter but
        #    must not cast), then re-enable at the SAME counter (still no cast). This is
        #    the same latch that makes a stale attach value or a reattach inert.
        probe.drain()
        counts0 = probe.counts()
        busy0 = probe.busy_value()
        # write spell + bump cast_seq with ENABLED clear
        seq = (writer.cast_seq() + 1) & 0xFFFFFFFF
        struct.pack_into("<Q", writer.mm, INPUT_OFF + OFF_SPELL_ID,
                         (seq << 32) | (spell & 0xFFFFFFFF))
        writer.heartbeat(1.0, flags=0)            # disabled: bridge latches, must not cast
        writer.heartbeat(1.0, flags=AC_INPUT_ENABLED)  # re-enable at SAME cast_seq: no replay
        d5 = probe.drain()
        counts1 = probe.counts()
        busy1 = probe.busy_value()
        w5 = {
            "label": "stale_no_replay",
            "orders": cast_orders(d5["events"]),
            "order_opcodes": [hex(o["opcode"]) for o in cast_orders(d5["events"])],
            "castspell_chain_count": len(castspell_chain(d5["events"])),
            "busy_before": _s32(busy0), "busy_after": _s32(busy1),
            "counts_delta": {k: counts1[k] - counts0[k] for k in counts0},
            "events": d5["events"],
        }
        w5["no_order"] = len(w5["orders"]) == 0
        w5["no_chain"] = w5["castspell_chain_count"] == 0
        w5["ok"] = w5["no_order"] and w5["no_chain"] and w5["busy_after"] == w5["busy_before"]
        record(w5)
        results.append(w5)

        summary = {
            "ok": all(r["ok"] for r in results) and rep_ok and no_accum,
            "scenario_1_self_buff": w1["ok"],
            "scenario_2_busy_lifecycle": w1["busy_lifecycle_ok"],
            "scenario_3_three_casts_no_accumulation": rep_ok and no_accum,
            "scenario_4_invalid_no_send": w4["ok"],
            "scenario_5_stale_no_replay": w5["ok"],
            "note": ("accepted casts require a settled MAGIC stance; mana_dropped in each "
                     "scenario shows whether the server accepted (refused casts still balance)"),
        }
        record(summary)
        return 0 if summary["ok"] else 1
    finally:
        if writer is not None:
            writer.close()
        if probe is not None:
            probe.close()
        if log:
            log.close()


if __name__ == "__main__":
    sys.exit(main())
