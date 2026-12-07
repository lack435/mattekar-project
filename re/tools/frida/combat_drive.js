// combat_drive.js -- DRIVER ONLY (no notification-leaf hooks), so it is safe to run
// alongside the injected v28 bridge, which owns the MinHooks on the combat
// notification leaves. Reuses P0's proven attack sequence (ui_events_probe.js):
// select/auto-target -> setCombatMode(equipped default) -> SetRequestedAttackHeight ->
// EndAttackRequest(height, power). The ONLY hook here is the d3d9 EndScene queue used
// to run these client calls on the main thread (that coexists with the bridge -- P0
// ran the same queue against an injected bridge).
'use strict';

const m = Process.getModuleByName('acclient.exe');
const B = m.base;
const G_SELECTED = 0x471E54;

const DRV = {
  GetCombatSystem: 0x16B210, SetCombatMode: 0x16CB80, SetRequestedAttackHeight: 0x16D640,
  EndAttackRequest: 0x16CE30, AutoTarget: 0x16C9D0, GetDefaultCombatMode: 0x16C050,
  SetSelectedObject: 0x18D110, GetUISystem: 0x164D30, ExamineObject: 0x1657B0,
};
const fGetCombatSystem = new NativeFunction(B.add(DRV.GetCombatSystem), 'pointer', [], 'mscdecl');
const fSetCombatMode = new NativeFunction(B.add(DRV.SetCombatMode), 'void', ['pointer', 'int', 'int'], 'thiscall');
const fSetHeight = new NativeFunction(B.add(DRV.SetRequestedAttackHeight), 'void', ['pointer', 'int'], 'thiscall');
const fEndAttack = new NativeFunction(B.add(DRV.EndAttackRequest), 'void', ['pointer', 'int', 'float'], 'thiscall');
const fAutoTarget = new NativeFunction(B.add(DRV.AutoTarget), 'void', ['pointer'], 'thiscall');
const fDefaultMode = new NativeFunction(B.add(DRV.GetDefaultCombatMode), 'int', ['pointer', 'int'], 'thiscall');
const fSetSelected = new NativeFunction(B.add(DRV.SetSelectedObject), 'void', ['uint32', 'int'], 'mscdecl');
const fGetUISystem = new NativeFunction(B.add(DRV.GetUISystem), 'pointer', [], 'mscdecl');
const fExamine = new NativeFunction(B.add(DRV.ExamineObject), 'void', ['pointer', 'uint32'], 'thiscall');

function readSelected() { try { return B.add(G_SELECTED).readU32() >>> 0; } catch (e) { return 0; } }

// CAUTION: this inline-hooks the SAME d3d9 EndScene entry the bridge MinHooks. Two
// inline-patch engines (Frida + MinHook) on one entry point is engine/version-sensitive
// -- proven to coexist on this build (P0), but re-verify if either is upgraded. This is
// the ONLY hook here; the driver never touches the combat notification leaves the bridge owns.
//
// Never hardcode the d3d9.dll RVA either: d3d9.dll is a system dll and Windows Update
// moves its internals (the 0x666D0 this file used to trust now lands mid-function). The
// resolver, the ADR 0008 B0(a) Decal guard this file never had, and the incident all live
// in _endscene.js, which the marker below pulls in.
//
// If a loader does not substitute the marker it stays a comment, resolveEndScene is
// undefined, and the try/catch below records the ReferenceError as g_pumpError: no pump,
// honest error, live client.
// #include _endscene.js

const g_pending = [];
// null once the pump is live; otherwise why we refused to install it.
let g_pumpError = 'EndScene not resolved';
try {
  // Resolves (with the retry CreateDevice needs over RDP) and sanity-checks, or throws.
  const es = resolveEndScene();
  Interceptor.attach(es, { onEnter() {
    while (g_pending.length) { const j = g_pending.shift(); try { j(); } catch (e) {} }
  } });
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
  selected() { return readSelected(); },
  select(iid) { return onMain(() => { fSetSelected(iid >>> 0, 0); return readSelected(); }); },
  autoTarget() { return onMain(() => { fAutoTarget(fGetCombatSystem()); return readSelected(); }); },
  setCombatMode(mode) { return onMain(() => { fSetCombatMode(fGetCombatSystem(), mode | 0, 1); return true; }); },
  defaultMode() { return onMain(() => fDefaultMode(fGetCombatSystem(), 1) | 0); },
  attack(height, power) {
    return onMain(() => {
      const cs = fGetCombatSystem();
      fSetHeight(cs, height | 0);
      fEndAttack(cs, height | 0, Math.fround(power));
      return true;
    });
  },
  examine(iid) {
    return onMain(() => {
      const ui = fGetUISystem();
      if (ui.isNull()) { return 'no-uisystem'; }
      fExamine(ui, iid >>> 0);
      return 'ok';
    });
  },
};
send({ type: 'ready', selected: readSelected() });
