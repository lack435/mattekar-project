// Controlled C0 acceptance probe for one retail combat-bar height-button hold.
//
// Preconditions are established outside this script: a melee or missile weapon
// is wielded, the corresponding combat mode is settled, and an attackable target
// is selected. The script calls the same two ClientCombatSystem functions used by
// gmCombatUI: SetRequestedAttackHeight on press and EndAttackRequest(height, -1)
// on release. It never computes attack power. The client applies its slider,
// UseChargeAttack, and AutoRepeatAttack rules. Calls made from an EndScene hook
// are intentionally not used for wire proof: Frida does not re-enter another
// Interceptor on the same thread for this nested call chain. Wire acceptance is
// captured by the passive missile_wire_probe.js while bridge input drives it.
'use strict';

globalThis.COMBAT_BAR_QUIET = true;
// #include combat_bar_probe.js
// #include _endscene.js

const HOLD_HEIGHT = 2;
const HOLD_MS = 700;
const FINISH_MS = 2600;
const SAMPLE_MS = 100;
const CB_GET_COMBAT_SYSTEM_RVA = 0x16B210;
const CB_SET_HEIGHT_RVA = 0x16D640;
const CB_END_ATTACK_RVA = 0x16CE30;
const CB_SELECTED_IID_RVA = 0x471E54;

const cbGetCombatSystem = new NativeFunction(B.add(CB_GET_COMBAT_SYSTEM_RVA),
  'pointer', [], 'mscdecl');
const cbSetHeight = new NativeFunction(B.add(CB_SET_HEIGHT_RVA),
  'void', ['pointer', 'int'], 'thiscall');
const cbEndAttack = new NativeFunction(B.add(CB_END_ATTACK_RVA),
  'void', ['pointer', 'int', 'float'], 'thiscall');

function cbSelected() {
  try { return B.add(CB_SELECTED_IID_RVA).readU32() >>> 0; }
  catch (e) { return 0; }
}

let cbStartMs = null;
let cbLastSample = -1;
let cbArmed = false;
let cbReleased = false;
let cbFinished = false;
let cbPumpError = null;
let cbRelease = null;

try {
  const cbEndScene = resolveEndScene();
  Interceptor.attach(cbEndScene, {
    onEnter() {
      const now = Date.now();
      if (cbStartMs === null) cbStartMs = now;
      const elapsed = now - cbStartMs;
      if (!cbArmed) {
        cbArmed = true;
        const cs = cbGetCombatSystem();
        cbSetHeight(cs, HOLD_HEIGHT);
        send({ type: 'combat_bar_scenario', phase: 'pressed', elapsed,
               selected: cbSelected(), snapshot: snapshot('pressed') });
      }
      const sample = Math.floor(elapsed / SAMPLE_MS);
      if (sample !== cbLastSample && !cbFinished) {
        cbLastSample = sample;
        send({ type: 'combat_bar_sample', elapsed, combat: combatState() });
      }
      if (!cbReleased && elapsed >= HOLD_MS) {
        cbReleased = true;
        const before = snapshot('before_release');
        cbEndAttack(cbGetCombatSystem(), HOLD_HEIGHT, -1.0);
        const after = snapshot('after_release');
        cbRelease = {
          elapsed,
          charge: before.combat.latestPowerBarLevel,
          slider: before.combat.uiRequestedPower,
          requestedPowerAfter: after.combat.requestedAttackPower,
        };
        send({ type: 'combat_bar_scenario', phase: 'released', elapsed,
               before, after });
      }
      if (!cbFinished && elapsed >= FINISH_MS) {
        cbFinished = true;
        const finalSnapshot = snapshot('finished');
        send({
          type: 'combat_bar_summary',
          height: HOLD_HEIGHT,
          holdMs: HOLD_MS,
          selected: cbSelected(),
          release: cbRelease,
          options: finalSnapshot.options,
          finalCombat: finalSnapshot.combat,
        });
        send({ type: 'combat_bar_scenario', phase: 'finished', elapsed,
               selected: cbSelected(), snapshot: finalSnapshot });
      }
    },
  });
  send({ type: 'combat_bar_scenario_ready', height: HOLD_HEIGHT, holdMs: HOLD_MS,
         finishMs: FINISH_MS,
         endScene: cbEndScene.toString(), endSceneRva: endSceneRva(cbEndScene) });
} catch (e) {
  cbPumpError = String(e && e.message ? e.message : e);
  send({ type: 'combat_bar_scenario_error', error: cbPumpError });
}
