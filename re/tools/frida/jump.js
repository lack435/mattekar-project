// jump.js -- PROVEN PoC: make the local player jump by calling ClientCombatSystem.
//
// AC jump is a charge/release: CommenceJump() arms the (autonomous) jump and starts
// the power-bar build, the level rises over real time, DoJump(autonomous=1) executes
// with that power. The AUTONOMOUS path is client-predicted AND handled by the emulator;
// the non-autonomous path (DoJump(0)) sends GameAction 0xF7C9 which the emulator logs
// as "unhandled" and never moves the character.
//
// Addresses (acclient.exe base 0x400000; Chorizite build-matched, prologue-verified):
//   ClientCombatSystem::GetCombatSystem (static) 0x0056B210  ClientCombatSystem* ()      __cdecl
//   ClientCombatSystem::CommenceJump             0x0056BCD0  void(this)                  __thiscall
//   ClientCombatSystem::DoJump                   0x0056BE50  void(this, bool autonomous) __thiscall
//   ClientCombatSystem::GetJumpPowerLevel        0x0056BD90  float(this)                 __thiscall
//   player_object global                         0x00844D68  CPhysicsObj**   (for Z readout)
//   EndScene  d3d9.dll, resolved AT RUN TIME (per-frame, MAIN THREAD -- we run queued
//             calls here). Never hardcode its RVA: d3d9.dll is a system dll and Windows
//             Update moves it. See _endscene.js, which is where that resolver and its
//             whole rationale now live -- this file includes it rather than copying it.
'use strict';
const m = Process.getModuleByName('acclient.exe');
const RVA = { GetCombatSystem: 0x16B210, CommenceJump: 0x16BCD0, DoJump: 0x16BE50, GetJumpPowerLevel: 0x16BD90 };
const PLAYER_PP = m.base.add(0x444D68);
const PHYS_ORIGIN = 132;

const fGetCombatSystem = new NativeFunction(m.base.add(RVA.GetCombatSystem), 'pointer', [], 'mscdecl');
const fCommenceJump = new NativeFunction(m.base.add(RVA.CommenceJump), 'void', ['pointer'], 'thiscall');
const fDoJump = new NativeFunction(m.base.add(RVA.DoJump), 'void', ['pointer', 'int'], 'thiscall');
const fGetJumpPower = new NativeFunction(m.base.add(RVA.GetJumpPowerLevel), 'float', ['pointer'], 'thiscall');

function playerZ() {
  try { const p = PLAYER_PP.readPointer(); if (p.isNull()) return null;
    return p.add(PHYS_ORIGIN + 8).readFloat(); } catch (e) { return null; }
}

// EndScene resolution -- the shared, Decal-safe resolver. Never hardcode a d3d9.dll RVA;
// see _endscene.js for the rule, the ADR 0008 B0(a) Decal guard this file never had, and
// the incident.
//
// If a loader does not substitute this marker it stays a comment, resolveEndScene is
// undefined, and the try/catch below records the ReferenceError as g_pumpError: no pump,
// honest error, live client.
// #include _endscene.js

// main-thread call queue, drained inside EndScene (game functions must run there)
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
function onMain(fn) {
  return new Promise((res, rej) => {
    // Without a pump nothing drains this queue, so the caller would block until its
    // watchdog fired and then be told the client "is not rendering" -- a misdiagnosis.
    if (g_pumpError !== null) { rej(new Error('no main-thread pump: ' + g_pumpError)); return; }
    g_pending.push(() => res(fn()));
  });
}

rpc.exports = {
  // hex prologues so the py side can sanity-check the addresses point at real code
  prologues: () => { const out = {};
    for (const k in RVA) { const b = new Uint8Array(m.base.add(RVA[k]).readByteArray(8));
      out[k] = Array.from(b).map((x) => ('0' + x.toString(16)).slice(-2)).join(' '); }
    return out; },
  z: () => playerZ(),
  commence: () => onMain(() => { const cs = fGetCombatSystem(); fCommenceJump(cs); return cs.toString(); }),
  power: () => onMain(() => fGetJumpPower(fGetCombatSystem())),
  doJump: (autonomous) => onMain(() => { fDoJump(fGetCombatSystem(), autonomous | 0); return true; }),
};
send({ type: 'ready', combatSystem: fGetCombatSystem().toString(), z: playerZ() });
