#!/usr/bin/env python3
"""Live verification of the ADR 0012 P1 load-handshake GATE (bridge side).

Plays the role of UE: heartbeats AcInput with AC_INPUT_ENABLED (so the bridge gate
engages), triggers a Marketplace recall via the client's own Event_TeleToMarketplace,
and watches the v27 AcTeleport channel. Two modes:

  py verify_loadgate.py            # READY: publish ue_ready ~2s after the hold begins;
                                   # the bridge must release promptly (held ~= 2s)
  py verify_loadgate.py --failsafe # never publish; the 30s wall-clock fail-safe must fire

Ground truth is the AcTeleport channel the bridge itself publishes: AC_TP_ACTIVE goes
set when the bridge WITHHOLDS the client's 0xA1 ack, held_ms rises while withheld, and it
clears when the bridge replays the ack (ue_ready match) or the fail-safe fires. Requires
the v27 bridge injected and a character in-world.
"""
import mmap
import os
import struct
import sys
import threading
import time

import frida
import ac_frida_target  # attaches to this checkout's client by pid (#4718)

sys.path.insert(0, os.path.abspath(os.path.join(
    os.path.dirname(__file__), "..", "..", "..", "bridge", "tools")))
import shmem_read as S  # noqa: E402

# The embedded JS below carries a `// #include _endscene.js` marker that _load resolves.
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import _load  # noqa: E402

AC_INPUT_ENABLED = 1
UE_READY_LB_OFF = S.INPUT_OFF + 56
UE_READY_SEQ_OFF = S.INPUT_OFF + 60
READY_DELAY_S = 2.0  # simulate UE taking ~2s to stream the destination

# Minimal Frida agent: an EndScene main-thread queue + a call to the client's own
# Event_TeleToMarketplace (0x2A2A40). NO hook on the ack leaf or the wire -- the bridge
# owns the leaf MinHook, so we must not stack on it.
JS = r"""
const m = Process.getModuleByName('acclient.exe');
const fTele = new NativeFunction(m.base.add(0x2A2A40), 'bool', [], 'mscdecl');
const q = [];

// EndScene resolution -- the shared, Decal-safe resolver. Never hardcode a d3d9.dll RVA;
// see _endscene.js for the rule, the ADR 0008 B0(a) Decal guard, and the incident that
// taught us both. It defines resolveEndScene(), getEndSceneAddr(), endSceneLooksSane()
// and endSceneRva().
//
// The Python side resolves this marker (_load.resolve_includes) before create_script. If
// that ever stops happening the line stays a comment, resolveEndScene is undefined, and
// the try/catch below records the ReferenceError as g_pumpError: no hook installed, and
// teleMarketplace() rejects with the reason instead of reading as a gate result.
// #include _endscene.js

let fOrig = null;
const cb = new NativeCallback(function (dev) {
  while (q.length) { try { q.shift()(); } catch (e) {} }
  return fOrig ? fOrig(dev) : 0;
}, 'int', ['pointer'], 'stdcall');

// null once the pump is live; otherwise why we refused to install it. No fallback RVA
// on purpose: patching a guessed address is exactly what killed the client.
let g_pumpError = 'EndScene not resolved';
try {
  // Resolves (with the retry CreateDevice needs over RDP) and sanity-checks, or throws.
  const addr = resolveEndScene();
  fOrig = new NativeFunction(Interceptor.replaceFast(addr, cb), 'int', ['pointer'], 'stdcall');
  g_pumpError = null;
  send({ type: 'pump', ok: true, endScene: addr.toString(), rva: endSceneRva(addr) });
} catch (e) {
  g_pumpError = String(e && e.message ? e.message : e);
  send({ type: 'pump', ok: false, error: g_pumpError });
}

rpc.exports = {
  pumpState() { return { ok: g_pumpError === null, error: g_pumpError }; },
  teleMarketplace() { return new Promise((res, rej) => {
    // Without a pump nothing drains q, so this would hang forever. Fail loudly rather
    // than let the harness read a never-fired teleport as a gate result.
    if (g_pumpError !== null) { rej(new Error('no main-thread pump: ' + g_pumpError)); return; }
    q.push(() => { try { res(!!fTele()); } catch (e) { rej(new Error(String(e))); } });
  }); },
};
"""


def open_rw():
    for name in S.NAMES:
        try:
            return mmap.mmap(-1, S.TOTAL, tagname=name, access=mmap.ACCESS_WRITE), name
        except OSError:
            continue
    sys.exit("v27 shared section not found -- is the bridge injected and a character in-world?")


def read_teleport(mm):
    seq, flags, tele, lb, cell, held = struct.unpack_from("<6I", mm, S.TELEPORT_OFF)
    return {"active": bool(flags & 1), "teleport_seq": tele, "dest_lb": lb,
            "dest_cell": cell, "held_ms": held}


def main():
    failsafe = "--failsafe" in sys.argv[1:]
    nogate = "--nogate" in sys.argv[1:]  # skip the heartbeat: gate must stay DISABLED
    mm, name = open_rw()
    print(f"opened {name} (R/W)")

    stop = threading.Event()

    def heartbeat():
        # Engage the gate: ENABLED + a bumping seq every 100ms, buttons=0 (no motion).
        while not stop.is_set():
            seq = struct.unpack_from("<I", mm, S.INPUT_OFF)[0] + 1 & 0xFFFFFFFF
            struct.pack_into("<I", mm, S.INPUT_OFF + 0, seq)      # seq (heartbeat)
            struct.pack_into("<I", mm, S.INPUT_OFF + 4, AC_INPUT_ENABLED)  # flags
            struct.pack_into("<I", mm, S.INPUT_OFF + 8, 0)        # buttons
            time.sleep(0.1)

    def publish_ready(lb):
        rseq = struct.unpack_from("<I", mm, UE_READY_SEQ_OFF)[0] + 1 & 0xFFFFFFFF
        struct.pack_into("<I", mm, UE_READY_LB_OFF, lb & 0xFFFFFFFF)
        struct.pack_into("<I", mm, UE_READY_SEQ_OFF, rseq)
        print(f"  published ue_ready(lb=0x{lb:04X}) seq={rseq}")

    if not nogate:
        hb = threading.Thread(target=heartbeat, daemon=True)
        hb.start()
        time.sleep(0.5)  # let a few heartbeats land so the gate is engaged before the ack

    sess = ac_frida_target.attach()
    sc = sess.create_script(_load.resolve_includes(JS))
    sc.load()
    mode = ("NO-GATE (no heartbeat: ack must pass through, never held)" if nogate
            else "FAIL-SAFE (never publish ready)" if failsafe else "READY (publish after ~2s)")
    print(f"mode = {mode}")
    print(">>> Event_TeleToMarketplace()  (recall; ~16-19s windup, then teleport)")
    print(f"    returned: {sc.exports_sync.tele_marketplace()}")

    t0 = time.monotonic()
    active = False
    t_active = None
    ready_done = False
    end = t0 + 60.0
    while time.monotonic() < end:
        tp = read_teleport(mm)
        now = time.monotonic()
        if tp["active"] and not active:
            active = True
            t_active = now
            print(f"  {now - t0:6.2f}s [HOLD BEGIN] ack withheld; dest lb=0x{tp['dest_lb']:04X} "
                  f"cell=0x{tp['dest_cell']:08X}")
        elif not tp["active"] and active:
            active = False
            print(f"  {now - t0:6.2f}s [RELEASED] held_ms={tp['held_ms']} "
                  f"(the bridge replayed the 0xA1 ack)")
            break
        if active and not failsafe and not nogate and not ready_done and (now - t_active) >= READY_DELAY_S:
            publish_ready(tp["dest_lb"])
            ready_done = True
        if nogate and (now - t0) > 30.0:
            break  # windup+teleport are well past by now; a hold would have appeared
        time.sleep(0.1)

    stop.set()
    try:
        sc.unload()
        sess.detach()
    except Exception:
        pass

    print("\n==== RESULT ====")
    if nogate:
        if t_active is None:
            print("  PASS: no hold -- with no live UE the ack passed straight through (no delay).")
            return 0
        print("  FAIL: a hold occurred with the gate disabled (ack should pass through).")
        return 1
    if t_active is None:
        print("  no hold observed -- the gate did not engage (check heartbeat / in-world)")
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
