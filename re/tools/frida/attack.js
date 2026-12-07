// attack.js -- PoC: make the local player melee-attack by calling ClientCombatSystem.
//
// AC melee attack is a charge/release on the SAME combat singleton as jump:
//   1. target        -- ClientCombatSystem reads the currently-SELECTED object
//                        (GetAttackTarget -> the selected-iid global @ 0x00871E54,
//                        which ACCWeenieObject::SetSelectedObject writes -- so the
//                        existing select path chooses the attack target).
//   2. combat mode   -- SetCombatMode(MELEE) (2); sends ChangeCombatMode to server.
//   3. arm           -- SetRequestedAttackHeight(h) begins the request (calls
//                        StartAttackRequest); the power bar then builds over real time
//                        inside the client's own UseTime (we do NOT drive it).
//   4. release/fire  -- EndAttackRequest(h, power): power<0 uses the charged bar; an
//                        explicit 0..1 fires at that power. ExecuteAttack then calls the
//                        CM_Combat melee send-leaf (0x2AAB70) -> server attack GameAction.
//      In SIMPLE (non-advanced) combat mode the client also AUTO-fires in UseTime once
//      the bar reaches the UI power level -- so an armed request can fire on its own.
//
// Ground truth: we hook the CM_Combat melee/missile send-leaves so a real attack going
// out to the server is observable regardless of which path (manual release vs auto-fire)
// triggered it.
//
// Addresses (acclient.exe base 0x400000; Chorizite build-matched, prologue-verified --
// each cross-checks the verified jump/select anchors in re/offsets/client-functions.md):
//   ClientCombatSystem::GetCombatSystem (static)  0x0056B210  ClientCombatSystem* ()        __cdecl
//   ClientCombatSystem::SetCombatMode             0x0056CB80  void(this, COMBAT_MODE, bool) __thiscall
//   ClientCombatSystem::SetRequestedAttackHeight  0x0056D640  void(this, ATTACK_HEIGHT)     __thiscall
//   ClientCombatSystem::StartAttackRequest        0x0056CD90  void(this)                    __thiscall
//   ClientCombatSystem::EndAttackRequest          0x0056CE30  void(this, ATTACK_HEIGHT, float) __thiscall
//   ClientCombatSystem::GetAttackTarget           0x0056B630  uint(this)                    __thiscall
//   ClientCombatSystem::GetPowerBarLevel          0x0056BB20  float(this)                   __thiscall
//   ClientCombatSystem::AutoTarget                0x0056C9D0  void(this)                    __thiscall
//   ACCWeenieObject::SetSelectedObject (static)   0x0058D110  void(iid, reselect)           __cdecl
//   GetWeenieObject (static)                      0x005583F0  ACCWeenieObject*(iid)         __cdecl
//   CM_Combat melee attack send-leaf              0x006AAB70  (target, height, power)
//   CM_Combat missile attack send-leaf            0x006AACC0  (target, height, power)
//   selected-object iid global                    0x00871E54  uint32
//   EndScene  d3d9.dll, resolved AT RUN TIME (per-frame, MAIN THREAD -- queued calls run
//             here). Never hardcode its RVA: d3d9.dll is a system dll and Windows Update
//             moves it. See _endscene.js, which is where that resolver and its whole
//             rationale now live -- this file includes it rather than carrying a copy.
'use strict';
const m = Process.getModuleByName('acclient.exe');
const RVA = {
  GetCombatSystem: 0x16B210, SetCombatMode: 0x16CB80, SetRequestedAttackHeight: 0x16D640,
  StartAttackRequest: 0x16CD90, EndAttackRequest: 0x16CE30, GetAttackTarget: 0x16B630,
  GetPowerBarLevel: 0x16BB20, AutoTarget: 0x16C9D0, SetSelectedObject: 0x18D110,
  GetWeenieObject: 0x1583F0, MeleeSend: 0x2AAB70, MissileSend: 0x2AACC0,
};
const SELECTED_IID = m.base.add(0x471E54);

const fGetCombatSystem = new NativeFunction(m.base.add(RVA.GetCombatSystem), 'pointer', [], 'mscdecl');
const fSetCombatMode   = new NativeFunction(m.base.add(RVA.SetCombatMode), 'void', ['pointer', 'int', 'int'], 'thiscall');
const fSetHeight       = new NativeFunction(m.base.add(RVA.SetRequestedAttackHeight), 'void', ['pointer', 'int'], 'thiscall');
const fStartAttack     = new NativeFunction(m.base.add(RVA.StartAttackRequest), 'void', ['pointer'], 'thiscall');
const fEndAttack       = new NativeFunction(m.base.add(RVA.EndAttackRequest), 'void', ['pointer', 'int', 'float'], 'thiscall');
const fGetTarget       = new NativeFunction(m.base.add(RVA.GetAttackTarget), 'uint32', ['pointer'], 'thiscall');
const fGetPower        = new NativeFunction(m.base.add(RVA.GetPowerBarLevel), 'float', ['pointer'], 'thiscall');
const fAutoTarget      = new NativeFunction(m.base.add(RVA.AutoTarget), 'void', ['pointer'], 'thiscall');
const fSetSelected     = new NativeFunction(m.base.add(RVA.SetSelectedObject), 'void', ['uint32', 'int'], 'mscdecl');
const fGetWeenie       = new NativeFunction(m.base.add(RVA.GetWeenieObject), 'pointer', ['uint32'], 'mscdecl');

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

// Ground-truth: log every attack that actually leaves for the server, with its args.
// Both leaves are called (target, height, power) with no `this`, so args[] read
// stack-relative: args[0]=target iid, args[1]=height, args[2] holds the float power
// bit-pattern (reinterpreted below).
function hookSend(name, rva) {
  try {
    Interceptor.attach(m.base.add(rva), { onEnter(args) {
      const scratch = Memory.alloc(4); scratch.writeU32(args[2].toUInt32());
      send({ type: 'attack_sent', leaf: name,
             target: args[0].toUInt32(), height: args[1].toInt32(),
             power: scratch.readFloat() }); } });
  } catch (e) { send({ type: 'warn', msg: 'no ' + name + ' hook: ' + e }); }
}
hookSend('melee', RVA.MeleeSend);
hookSend('missile', RVA.MissileSend);

// Trace ExecuteAttack entry so we know the attack path was actually reached (the gate
// FUN_0056c570 was confirmed to return 1 every frame -- it is a per-frame UI tick, not
// the send gate, so we do NOT hook it here: it floods the log).
try {
  Interceptor.attach(m.base.add(0x16C8C0), {
    onEnter(a) { send({ type: 'exec_enter', height: a[1].toInt32(), fromServer: a[2].toInt32() }); } });
} catch (e) { send({ type: 'warn', msg: 'no exec hook: ' + e }); }

rpc.exports = {
  // hex prologues so the py side can sanity-check the addresses point at real code
  prologues: () => { const out = {};
    for (const k in RVA) { const b = new Uint8Array(m.base.add(RVA[k]).readByteArray(8));
      out[k] = Array.from(b).map((x) => ('0' + x.toString(16)).slice(-2)).join(' '); }
    return out; },
  selectedIid: () => SELECTED_IID.readU32(),
  weenie: (iid) => onMain(() => fGetWeenie(iid >>> 0).toString()),
  select: (iid) => onMain(() => { fSetSelected(iid >>> 0, 0); return SELECTED_IID.readU32(); }),
  setMode: (mode) => onMain(() => { fSetCombatMode(fGetCombatSystem(), mode | 0, 1); return true; }),
  autoTarget: () => onMain(() => { fAutoTarget(fGetCombatSystem()); return SELECTED_IID.readU32(); }),
  attackTarget: () => onMain(() => fGetTarget(fGetCombatSystem()) >>> 0),
  // Which of the given iids does the client consider attackable right now?
  scanAttackable: (iids) => onMain(() => {
    const cs = fGetCombatSystem();
    const fAttackable = new NativeFunction(m.base.add(0x16B340), 'int', ['pointer', 'uint32'], 'thiscall');
    const out = [];
    for (const iid of iids) { try { if (fAttackable(cs, iid >>> 0)) out.push(iid >>> 0); } catch (e) {} }
    return out;
  }),
  power: () => onMain(() => fGetPower(fGetCombatSystem())),
  // diagnostics: combatMode @ cs+0x1c, pendingCombatMode @ cs+0x20 (offsets from the
  // SetCombatMode/SetRequestedAttackHeight prologues -- mov eax,[esi+0x1c] / [ecx+0x24]).
  combatMode: () => onMain(() => fGetCombatSystem().add(0x1c).readInt()),
  // GetDefaultCombatMode(cs, quiet=1) -> COMBAT_MODE for the equipped weapon (2=MELEE,
  // 4=MISSILE, 8=MAGIC, 1=NONCOMBAT). This is what the bridge's auto-mode calls.
  defaultMode: () => onMain(() => {
    const f = new NativeFunction(m.base.add(0x16C050), 'int', ['pointer', 'int'], 'thiscall');
    return f(fGetCombatSystem(), 1);
  }),
  pendingMode: () => onMain(() => fGetCombatSystem().add(0x20).readInt()),
  // force an immediate attack attempt, bypassing the request/build machinery.
  executeAttack: (height) => onMain(() => {
    const fExec = new NativeFunction(m.base.add(0x16C8C0), 'void', ['pointer', 'int', 'int'], 'thiscall');
    fExec(fGetCombatSystem(), height | 0, 0); return true;
  }),
  startAttack: (height) => onMain(() => { fSetHeight(fGetCombatSystem(), height | 0); return true; }),
  endAttack: (height, power) => onMain(() => { fEndAttack(fGetCombatSystem(), height | 0, power); return true; }),
};
send({ type: 'ready', combatSystem: fGetCombatSystem().toString(), selected: SELECTED_IID.readU32() });
