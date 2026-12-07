// setmotion.js -- PoC: drive movement by calling ACCmdInterp::SetMotion(motion, fOn)
// directly (keymap-independent, no MovementParameters). Capture the ACCmdInterp
// instance + real forward command from one keypress, then replay with no key.
//
// Addresses (acclient.exe base 0x400000; Chorizite, prologue-verified for our build):
//   ACCmdInterp::SetMotion  0x0058C140  void(this, uint motion, bool fOn)  __thiscall
//   player_object global    0x00844D68  CPhysicsObj**   (for position readout)
//   EndScene  d3d9.dll, resolved AT RUN TIME (per-frame, MAIN THREAD -- we call from
//             here). Never hardcode its RVA: d3d9.dll is a system dll and Windows
//             Update moves it. See _endscene.js, which is where that resolver and its
//             whole rationale now live -- this file includes it rather than carrying a
//             copy. (This file used to say `+0x666D0`; that RVA drifted and is exactly
//             the bug _endscene.js exists to prevent.)
'use strict';
const m = Process.getModuleByName('acclient.exe');
const SETMOTION = m.base.add(0x18C140);
const PLAYER_PP = m.base.add(0x444D68);
const PHYS_ORIGIN = 132;

function player() { try { return PLAYER_PP.readPointer(); } catch (e) { return NULL; } }
function origin() {
  const p = player(); if (p.isNull()) return null;
  try { return { x: p.add(PHYS_ORIGIN).readFloat(), y: p.add(PHYS_ORIGIN + 4).readFloat(),
                 z: p.add(PHYS_ORIGIN + 8).readFloat() }; } catch (e) { return null; }
}

const fSetMotion = new NativeFunction(SETMOTION, 'void', ['pointer', 'uint32', 'int'], 'thiscall');

// capture real SetMotion calls (to grab the ACCmdInterp `this` + the motion value)
let g_cap = false;
const g_captures = [];
Interceptor.attach(SETMOTION, {
  onEnter() {
    if (!g_cap) return;
    const sp = this.context.esp;
    let motion = 0, fOn = 0;
    try { motion = sp.add(4).readU32() >>> 0; fOn = sp.add(8).readInt32(); } catch (e) {}
    g_captures.push({ inst: this.context.ecx.toString(), motion: motion, fOn: fOn });
  }
});

// EndScene resolution -- the shared, Decal-safe resolver. Never hardcode a d3d9.dll RVA;
// see _endscene.js for the rule, the ADR 0008 B0(a) Decal guard this file never had, and
// the incident that taught us both.
//
// If a loader does not substitute this marker it stays a comment, resolveEndScene is
// undefined, and the try/catch below records the ReferenceError as g_pumpError: no pump,
// honest error, live client.
// #include _endscene.js

// main-thread call queue, drained inside EndScene
const g_pending = [];
// null once the pump is live; otherwise why we refused to install it.
let g_pumpError = 'EndScene not resolved';
try {
  // Resolves (with the retry CreateDevice needs over RDP) and sanity-checks, or throws.
  const es = resolveEndScene();
  Interceptor.attach(es, { onEnter() { while (g_pending.length) { const j = g_pending.shift();
    try { j(); } catch (e) { send({ type: 'callerr', msg: '' + e }); } } } });
  g_pumpError = null;
  send({ type: 'pump', ok: true, endScene: es.toString(), rva: endSceneRva(es) });
} catch (e) {
  // No fallback RVA on purpose: a guessed address is what broke this in the first place.
  g_pumpError = String(e && e.message ? e.message : e);
  send({ type: 'pump', ok: false, error: g_pumpError });
}

function callSetMotion(instStr, motion, fOn) {
  return new Promise((resolve, reject) => {
    // Without a pump nothing drains this queue, so the caller would hang forever waiting
    // for a motion that was never issued. Reject with the real reason instead.
    if (g_pumpError !== null) { reject(new Error('no main-thread pump: ' + g_pumpError)); return; }
    g_pending.push(() => { fSetMotion(ptr(instStr), motion >>> 0, fOn | 0); resolve(true); });
  });
}

// Locate the ACCmdInterp instance by scanning rw memory for its vtable pointer
// (0x7e4bd0; holds OnAction@0x58c1a0 + vecDelDtor@0x58cab0). Validate: instance+8
// must equal the player CPhysicsObj (SetMotion does `mov eax,[ecx+8]`).
const ACCMDINTERP_VTABLE = m.base.add(0x3E4BD0); // 0x7E4BD0 - image base
function findInstance() {
  const want = ACCMDINTERP_VTABLE;
  const pat = (function (v) { const a = v.toUInt32 ? v.toUInt32() : (v >>> 0);
    return [a & 0xff, (a >> 8) & 0xff, (a >> 16) & 0xff, (a >> 24) & 0xff]
      .map((b) => ('0' + b.toString(16)).slice(-2)).join(' '); })(want);
  const pl = player();
  for (const r of Process.enumerateRanges('rw-')) {
    let hits = [];
    try { hits = Memory.scanSync(r.base, r.size, pat); } catch (e) { continue; }
    for (const h of hits) {
      try {
        if (!h.address.readPointer().equals(want)) continue;       // vptr@0
        if (h.address.add(8).readPointer().equals(pl)) return h.address.toString(); // +8 == player
      } catch (e) {}
    }
  }
  return null;
}

rpc.exports = {
  player: () => player().toString(),
  origin: origin,
  findInstance: findInstance,
  captureOn: () => { g_cap = true; g_captures.length = 0; return true; },
  captureOff: () => { g_cap = false; return g_captures.slice(); },
  setMotion: callSetMotion,
};
send({ type: 'ready', player: player().toString() });
