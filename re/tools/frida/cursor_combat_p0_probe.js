// cursor_combat_p0_probe.js -- ADR 0023 P0 red-combat boundary proof.
//
// Precondition: the test character has a melee weapon equipped and is in melee
// combat mode. The probe transitions through noncombat and back to melee on the
// client UI thread, observes the downstream SetCursor calls, and restores the
// original combat state. It never attacks a target.
'use strict';

const CLIENT_MODULE_SIZE = 0x56d000;
const UPDATE_CURSOR_RVA = 0x1653d0;
const SET_CURSOR_RVA = 0x05a910;
const GET_DID_BY_ENUM_RVA = 0x015640;
const GET_COMBAT_SYSTEM_RVA = 0x16b210;
const SET_COMBAT_MODE_RVA = 0x16cb80;
const UI_SYSTEM_GLOBAL_RVA = 0x471354;
const UI_MANAGER_GLOBAL_RVA = 0x43e03c;
const UI_BUSY_OFFSET = 0x14;
const UI_LAST_CURSOR_DID_OFFSET = 0x234;
const COMBAT_MODE_OFFSET = 0x1c;
const COMBAT_PENDING_MODE_OFFSET = 0x20;
const CURSOR_ENUM_CATEGORY = 6;
const COMBAT_MODE_NONCOMBAT = 1;
const COMBAT_MODE_MELEE = 2;
const PROBE_TIMER_ID = 0x434f4443;

function bytesMatch(address, expected) {
  return expected.every((value, index) => address.add(index).readU8() === value);
}

function guardedAddress(module, rva, signature, label) {
  const address = module.base.add(rva);
  if (module.size !== CLIENT_MODULE_SIZE ||
      address.compare(module.base) < 0 ||
      address.add(signature.length).compare(module.base.add(module.size)) > 0 ||
      !bytesMatch(address, signature)) {
    throw new Error('unsupported acclient ' + label + ' boundary');
  }
  return address;
}

function evaluateCombatCursorResult(result) {
  const defaultDids = [result.cursorDids.arrow, result.cursorDids.action];
  const combatDids = [result.cursorDids.combat, result.cursorDids.combatAction];
  const defaultBoundary = result.setCursorSamples.some(sample =>
    sample.scenario === 'enter_noncombat' && sample.insideUpdate === true &&
    sample.after.busy === 0 && defaultDids.indexOf(sample.after.did) !== -1);
  const combatBoundary = result.setCursorSamples.some(sample =>
    sample.scenario === 'enter_melee' && sample.insideUpdate === true &&
    sample.after.busy === 0 && combatDids.indexOf(sample.after.did) !== -1);
  const noncombatScenario = result.scenarios.find(event =>
    event.scenario === 'enter_noncombat');
  const meleeScenario = result.scenarios.find(event =>
    event.scenario === 'enter_melee');
  const transitionsObserved = noncombatScenario !== undefined &&
    noncombatScenario.after.combatMode === COMBAT_MODE_NONCOMBAT &&
    meleeScenario !== undefined &&
    meleeScenario.after.combatMode === COMBAT_MODE_MELEE;
  const cleanupRestored = result.finalState.combatMode ===
      result.initialState.combatMode &&
    result.finalState.pendingCombatMode === result.initialState.pendingCombatMode &&
    result.finalState.busy === result.initialState.busy;
  return {
    ok: result.initialState.combatMode === COMBAT_MODE_MELEE &&
      result.initialState.busy === 0 && defaultBoundary && combatBoundary &&
      transitionsObserved && cleanupRestored,
    defaultBoundary: defaultBoundary,
    combatBoundary: combatBoundary,
    transitionsObserved: transitionsObserved,
    cleanupRestored: cleanupRestored
  };
}

function runLiveProbe() {
  const module = Process.getModuleByName('acclient.exe');
  const updateCursor = guardedAddress(module, UPDATE_CURSOR_RVA,
    [0x83, 0xec, 0x08, 0x53, 0x55, 0x56, 0x57, 0x89,
      0x4c, 0x24, 0x10, 0xe8, 0x40, 0xc9, 0xee, 0xff], 'cursor update');
  const setCursorAddress = guardedAddress(module, SET_CURSOR_RVA,
    [0x8a, 0x44, 0x24, 0x10, 0x83, 0xec, 0x08, 0x53,
      0x8b, 0x5c, 0x24, 0x14, 0x57, 0x8b, 0x7c, 0x24, 0x1c],
    'final cursor');
  const getDidByEnumAddress = guardedAddress(module, GET_DID_BY_ENUM_RVA,
    [0x8b, 0x44, 0x24, 0x0c, 0x8b, 0x4c, 0x24, 0x08,
      0x56, 0x8b, 0x74, 0x24, 0x08, 0x50, 0x51, 0x56], 'cursor enum');
  const getCombatSystemAddress = guardedAddress(module, GET_COMBAT_SYSTEM_RVA,
    [0xa1, 0x6c, 0x16, 0x87, 0x00, 0xc3], 'combat system');
  const setCombatModeAddress = guardedAddress(module, SET_COMBAT_MODE_RVA,
    [0x51, 0x53, 0x56, 0x8b, 0xf1, 0x8b, 0x46, 0x1c], 'combat mode');

  const user32 = Process.getModuleByName('user32.dll');
  const findWindow = new NativeFunction(user32.getExportByName('FindWindowW'),
    'pointer', ['pointer', 'pointer'], 'stdcall');
  const setTimer = new NativeFunction(user32.getExportByName('SetTimer'),
    'uint32', ['pointer', 'uint32', 'uint32', 'pointer'], 'stdcall');
  const killTimer = new NativeFunction(user32.getExportByName('KillTimer'),
    'bool', ['pointer', 'uint32'], 'stdcall');
  const getDidByEnum = new NativeFunction(getDidByEnumAddress, 'pointer',
    ['pointer', 'int', 'int'], 'mscdecl');
  const getCombatSystem = new NativeFunction(
    getCombatSystemAddress, 'pointer', [], 'mscdecl');
  const setCombatMode = new NativeFunction(setCombatModeAddress, 'void',
    ['pointer', 'int', 'int'], 'thiscall');

  const hwnd = findWindow(Memory.allocUtf16String('Turbine Device Class'), ptr(0));
  if (hwnd.isNull()) throw new Error('client render window not found');
  const ui = module.base.add(UI_SYSTEM_GLOBAL_RVA).readPointer();
  const uiManager = module.base.add(UI_MANAGER_GLOBAL_RVA).readPointer();
  const combatSystem = getCombatSystem();
  if (ui.isNull() || uiManager.isNull() || combatSystem.isNull()) {
    throw new Error('client combat cursor state is unavailable');
  }

  function didForCursorEnum(value) {
    const result = Memory.alloc(4);
    result.writeU32(0);
    if (!getDidByEnum(result, value, CURSOR_ENUM_CATEGORY).equals(result)) {
      throw new Error('cursor enum lookup returned an unexpected pointer');
    }
    return result.readU32();
  }

  const cursorDids = {
    arrow: didForCursorEnum(1),
    action: didForCursorEnum(2),
    combat: didForCursorEnum(3),
    combatAction: didForCursorEnum(4)
  };
  let currentScenario = 'baseline';
  let updateDepth = 0;
  const setCursorSamples = [];
  const scenarios = [];

  function state() {
    return {
      tickMs: Date.now(),
      threadId: Process.getCurrentThreadId(),
      scenario: currentScenario,
      did: uiManager.add(UI_LAST_CURSOR_DID_OFFSET).readU32(),
      busy: ui.add(UI_BUSY_OFFSET).readS32(),
      combatMode: combatSystem.add(COMBAT_MODE_OFFSET).readU32(),
      pendingCombatMode: combatSystem.add(COMBAT_PENDING_MODE_OFFSET).readU32()
    };
  }

  const initialState = state();
  if (initialState.combatMode !== COMBAT_MODE_MELEE || initialState.busy !== 0) {
    throw new Error('equip a melee weapon and enter melee mode before this probe');
  }

  Interceptor.attach(updateCursor, {
    onEnter() { updateDepth++; },
    onLeave() { updateDepth--; }
  });
  Interceptor.attach(setCursorAddress, {
    onEnter(args) {
      this.probeBefore = state();
      this.probeRequestedDid = args[0].toUInt32();
      this.probeInsideUpdate = updateDepth > 0;
    },
    onLeave() {
      setCursorSamples.push({
        scenario: currentScenario,
        requestedDid: this.probeRequestedDid,
        insideUpdate: this.probeInsideUpdate,
        before: this.probeBefore,
        after: state()
      });
    }
  });

  const stages = [
    {delay: 500, scenario: 'enter_noncombat', mode: COMBAT_MODE_NONCOMBAT},
    {delay: 2000, scenario: 'enter_melee', mode: COMBAT_MODE_MELEE},
    {delay: 3500, scenario: 'restore_combat', mode: initialState.combatMode}
  ];
  let nextStage = 0;
  let priorDelay = 0;
  let timerCallback = null;

  function scheduleNextStage() {
    if (nextStage >= stages.length) return;
    const relativeDelay = stages[nextStage].delay - priorDelay;
    if (setTimer(hwnd, PROBE_TIMER_ID, relativeDelay, timerCallback) === 0) {
      send({type: 'cursor_combat_p0_error',
        error: 'SetTimer failed for ' + stages[nextStage].scenario});
    }
  }

  timerCallback = new NativeCallback(function (timerHwnd, message, timerId) {
    killTimer(timerHwnd, timerId);
    if (nextStage >= stages.length) return;
    const stage = stages[nextStage++];
    priorDelay = stage.delay;
    currentScenario = stage.scenario;
    const before = state();
    let error = null;
    try {
      setCombatMode(getCombatSystem(), stage.mode, 1);
    } catch (caught) {
      error = String(caught);
    }
    scenarios.push({
      scenario: stage.scenario,
      before: before,
      after: state(),
      error: error
    });
    scheduleNextStage();
  }, 'void', ['pointer', 'uint32', 'uint32', 'uint32'], 'stdcall');
  scheduleNextStage();

  setTimeout(function () {
    const result = {
      cursorDids: cursorDids,
      initialState: initialState,
      finalState: state(),
      setCursorSamples: setCursorSamples,
      scenarios: scenarios
    };
    send(Object.assign(
      {type: 'cursor_combat_p0_result'}, result, evaluateCombatCursorResult(result)));
  }, 5000);

  send({
    type: 'cursor_combat_p0_ready',
    updateCursor: updateCursor.toString(),
    setCursor: setCursorAddress.toString(),
    initialState: initialState,
    cursorDids: cursorDids
  });
}

if (typeof Interceptor !== 'undefined' && typeof Process !== 'undefined') {
  runLiveProbe();
} else {
  module.exports = {evaluateCombatCursorResult: evaluateCombatCursorResult};
}
