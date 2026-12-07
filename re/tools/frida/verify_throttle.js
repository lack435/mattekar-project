// verify_throttle.js -- live proof of the background-FPS un-throttle patch.
//
// Counts d3d9 EndScene calls (frame rate) and exposes RPC to read the client's
// Device::m_bIsActiveApp gate and to apply / revert the exact 1-byte code patch
// the bridge uses (Device::DoFrameSleep gate 0x4392c1: jne 0x75 -> jmp 0xeb).
// Read-only except for patch()/unpatch(), which the driver brackets and reverts.
'use strict';

const base = Process.getModuleByName('acclient.exe').base; // 0x400000 (no ASLR)
const ACTIVE = base.add(0x438197);  // Device::m_bIsActiveApp (VA 0x838197)
const GATE   = base.add(0x392c1);   // DoFrameSleep gate      (VA 0x4392c1)

// EndScene resolution -- the shared, Decal-safe resolver. Never hardcode a d3d9.dll RVA;
// see _endscene.js for the rule, the ADR 0008 B0(a) Decal guard this file never had, and
// the incident that taught us both. (This file used to hardcode 0x666d0; that RVA drifted,
// so the counter below stayed at 0 and every measured rate was a silent 0.0/s.)
//
// If a loader does not substitute this marker it stays a comment, resolveEndScene is
// undefined, and the try/catch below records the ReferenceError: no hook, honest error,
// live client. verify_throttle.py MUST load this via _load.read_script for that reason.
// #include _endscene.js

let endscene = 0;
try {
  // Resolves (with the retry CreateDevice needs over RDP) and sanity-checks, or throws.
  // Fires once per rendered frame -- this counter IS the measurement.
  const es = resolveEndScene();
  Interceptor.attach(es, { onEnter() { endscene++; } });
  send({ type: 'pump', ok: true, endScene: es.toString(), rva: endSceneRva(es) });
} catch (e) {
  // No fallback RVA on purpose: a guessed address is what broke this in the first place.
  // Without the counter every window reads 0.0 frames/s, which would look like a fully
  // throttled client rather than a broken probe -- so say so loudly and let the driver
  // abort instead of publishing a fabricated verdict.
  send({ type: 'pump', ok: false, error: String(e && e.message ? e.message : e) });
}

rpc.exports = {
  snap() { const v = endscene; endscene = 0; return v; }, // frames since last snap
  active() { return ACTIVE.readU8(); },
  gate() { return GATE.readU8(); },
  patch() { Memory.protect(GATE, 1, 'rwx'); GATE.writeU8(0xeb); return GATE.readU8(); },
  unpatch() { Memory.protect(GATE, 1, 'rwx'); GATE.writeU8(0x75); return GATE.readU8(); },
  base() { return base.toString(); },
};
