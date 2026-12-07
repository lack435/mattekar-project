#!/usr/bin/env python3
"""Trigger a client recall on the main thread, for load-handshake measurement.

Calls one of the client's own hardcoded recall events (every character has both):
  lifestone   -> Event_TeleToLifestone   @ 0x2A29B0  (bound overworld landblock; terrain load)
  marketplace -> Event_TeleToMarketplace  @ 0x2A2A40  (Marketplace DUNGEON; indoor envcell load)

It queues the call onto an EndScene main-thread pump and exits -- it does NOT hook the ack
leaf (0x2A22A0) or the wire; the injected bridge owns that MinHook and we must not stack on
it. Pair with measure_loadtime.py (the passive AcTeleport observer) to record held_ms.

  py tele_trigger.py lifestone
  py tele_trigger.py marketplace
"""
import os
import sys
import time

import frida
import ac_frida_target  # attaches to this checkout's client by pid (#4718)

# The embedded JS below carries a `// #include _endscene.js` marker that _load resolves.
# This script is run as `py re/tools/frida/tele_trigger.py` from the repo root, so its own
# directory is not on sys.path -- put it there so the sibling loader imports.
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import _load  # noqa: E402

EVENTS = {
    "lifestone": 0x2A29B0,
    "marketplace": 0x2A2A40,
}

JS = r"""
const RVA = %d;
const m = Process.getModuleByName('acclient.exe');
const fEvent = new NativeFunction(m.base.add(RVA), 'bool', [], 'mscdecl');
const q = [];

// EndScene resolution -- the shared, Decal-safe resolver. Never hardcode a d3d9.dll RVA;
// see _endscene.js for the rule, the ADR 0008 B0(a) Decal guard, and the incident that
// taught us both. It defines resolveEndScene(), getEndSceneAddr(), endSceneLooksSane()
// and endSceneRva().
//
// The Python side resolves this marker (_load.resolve_includes) before create_script. If
// that ever stops happening the line stays a comment, resolveEndScene is undefined, and
// the try/catch below records the ReferenceError as g_pumpError: no hook installed, and
// fire() rejects with the reason instead of queueing a recall that never runs.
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
  fire() { return new Promise((res, rej) => {
    // Without a pump nothing drains q, so fire() would hang forever. Fail loudly:
    // this queues a RECALL, and a caller must not think it fired when it did not.
    if (g_pumpError !== null) { rej(new Error('no main-thread pump: ' + g_pumpError)); return; }
    q.push(() => { try { res(!!fEvent()); } catch (e) { rej(new Error(String(e))); } });
  }); },
};
"""


def main():
    if len(sys.argv) != 2 or sys.argv[1] not in EVENTS:
        sys.exit(f"usage: {sys.argv[0]} {{{'|'.join(EVENTS)}}}")
    dest = sys.argv[1]
    sess = ac_frida_target.attach()
    # Resolve the include AFTER the % substitution: any literal '%' in the included text
    # would otherwise be eaten by printf formatting.
    sc = sess.create_script(_load.resolve_includes(JS % EVENTS[dest]))
    sc.load()
    print(f">>> Event_TeleTo{dest.capitalize()}()  (recall; ~16-19s windup, then teleport)")
    print(f"    returned: {sc.exports_sync.fire()}")
    time.sleep(0.3)  # let the queued call drain on the next EndScene before detaching
    try:
        sc.unload()
        sess.detach()
    except Exception:
        pass
    return 0


if __name__ == "__main__":
    sys.exit(main())
