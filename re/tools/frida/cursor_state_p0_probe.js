// cursor_state_p0_probe.js -- ADR 0023 P0 completion-boundary proof.
//
// The probe is read-only unless SELF_DRIVE is true. In self-drive mode it asks the
// supported client for one accepted self spell and one refused self spell through
// ClientMagicSystem::CastSpell. Both use the normal CastSpell -> busy++ -> server
// UseDone path; raw cast leaves are intentionally never called.
'use strict';

const SELF_DRIVE = true;
const ACCEPTED_SELF_SPELL = 0x0002;
const CLIENT_MODULE_SIZE = 0x56d000;
const UPDATE_CURSOR_RVA = 0x1653d0;
const SET_CURSOR_RVA = 0x05a910;
const GET_DID_BY_ENUM_RVA = 0x015640;
const GET_COMBAT_SYSTEM_RVA = 0x16b210;
const SET_COMBAT_MODE_RVA = 0x16cb80;
const CAST_SPELL_RVA = 0x168de0;
const HANDLE_USE_DONE_RVA = 0x1656a0;
const UI_SYSTEM_GLOBAL_RVA = 0x471354;
const UI_MANAGER_GLOBAL_RVA = 0x43e03c;
const SMARTBOX_FOUND_OBJECT_RVA = 0x43da44;
const UI_BUSY_OFFSET = 0x14;
const UI_TARGET_MODE_OFFSET = 0x2c;
const UI_LAST_CURSOR_DID_OFFSET = 0x234;
const UI_LAST_CURSOR_HOT_X_OFFSET = 0x238;
const UI_LAST_CURSOR_HOT_Y_OFFSET = 0x23c;
const COMBAT_MODE_OFFSET = 0x1c;
const COMBAT_PENDING_MODE_OFFSET = 0x20;
const CURSOR_ENUM_CATEGORY = 6;
const COMBAT_MODE_NONCOMBAT = 1;
const COMBAT_MODE_MAGIC = 8;
const PROBE_TIMER_ID = 0x434f4458;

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

function summarize(
    samples, useDoneSamples, scenarioEvents, cursorDids, setCursorSamples) {
  setCursorSamples = setCursorSamples || [];
  const states = samples.concat(scenarioEvents.map(event => event.after));
  const busy = states.filter(sample => sample.busy !== 0);
  const idle = states.filter(sample => sample.busy === 0);
  const busyDidMatches = busy.length > 0 && busy.every(sample =>
    sample.did === (sample.foundObject === 0 ? cursorDids.busy : cursorDids.busyAction));
  const useDoneEnds = useDoneSamples.filter(sample => sample.busyAfter === 0);
  const stationaryEndsCommitted = useDoneEnds.length > 0 && useDoneEnds.every(sample =>
    sample.updateCountAfter > sample.updateCountBefore &&
    sample.didAfter !== cursorDids.busy && sample.didAfter !== cursorDids.busyAction);
  const accepted = scenarioEvents.find(event => event.scenario === 'accepted_cast');
  const refused = scenarioEvents.find(event => event.scenario === 'refused_cast');
  const busyDids = [cursorDids.busy, cursorDids.busyAction];
  const directBusyOpenScenarios = new Set(setCursorSamples.filter(sample =>
    sample.before.busy !== 0 && sample.after.busy !== 0 &&
    busyDids.indexOf(sample.after.did) !== -1).map(sample => sample.scenario));
  const directBusyCloseScenarios = new Set(setCursorSamples.filter(sample =>
    sample.before.busy === 0 && sample.after.busy === 0 &&
    busyDids.indexOf(sample.before.did) !== -1 &&
    busyDids.indexOf(sample.after.did) === -1).map(sample => sample.scenario));
  const directBusyBoundaries = ['accepted_cast', 'refused_cast'].every(scenario =>
    directBusyOpenScenarios.has(scenario) && directBusyCloseScenarios.has(scenario));
  const modeExpectations = {
    enter_noncombat_before: [cursorDids.arrow, cursorDids.action],
    enter_magic: [cursorDids.spell, cursorDids.spellAction]
  };
  const directGlobalModeScenarios = Object.keys(modeExpectations).filter(scenario =>
    setCursorSamples.some(sample => sample.scenario === scenario &&
      sample.after.busy === 0 &&
      modeExpectations[scenario].indexOf(sample.after.did) !== -1));
  const directGlobalModeBoundaries = directGlobalModeScenarios.length ===
    Object.keys(modeExpectations).length;
  return {
    ok: busy.length > 0 && idle.length > 0 && busyDidMatches &&
      stationaryEndsCommitted && accepted !== undefined && refused !== undefined &&
      directBusyBoundaries && directGlobalModeBoundaries,
    sampleCount: samples.length,
    busySampleCount: busy.length,
    idleSampleCount: idle.length,
    busyDidMatches: busyDidMatches,
    useDoneCount: useDoneSamples.length,
    useDoneEndsCount: useDoneEnds.length,
    stationaryEndsCommitted: stationaryEndsCommitted,
    directBusyOpenScenarios: Array.from(directBusyOpenScenarios),
    directBusyCloseScenarios: Array.from(directBusyCloseScenarios),
    directBusyBoundaries: directBusyBoundaries,
    directGlobalModeScenarios: directGlobalModeScenarios,
    directGlobalModeBoundaries: directGlobalModeBoundaries,
    acceptedScenarioIssued: accepted !== undefined,
    refusedScenarioIssued: refused !== undefined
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
  const castSpellAddress = guardedAddress(module, CAST_SPELL_RVA,
    [0x81, 0xec, 0x48, 0x01, 0x00, 0x00], 'cast spell');
  const handleUseDoneAddress = guardedAddress(module, HANDLE_USE_DONE_RVA,
    [0xa1, 0x54, 0x13, 0x87, 0x00, 0x8b, 0xc8, 0x83,
      0xc0, 0x14, 0x56, 0x8b, 0x30, 0x4e], 'UseDone');

  const user32 = Process.getModuleByName('user32.dll');
  const findWindow = new NativeFunction(user32.getExportByName('FindWindowW'),
    'pointer', ['pointer', 'pointer'], 'stdcall');
  const setTimer = new NativeFunction(user32.getExportByName('SetTimer'),
    'uint32', ['pointer', 'uint32', 'uint32', 'pointer'], 'stdcall');
  const killTimer = new NativeFunction(user32.getExportByName('KillTimer'),
    'bool', ['pointer', 'uint32'], 'stdcall');
  const getDidByEnum = new NativeFunction(getDidByEnumAddress, 'pointer',
    ['pointer', 'int', 'int'], 'mscdecl');
  const getCombatSystem = new NativeFunction(getCombatSystemAddress, 'pointer', [], 'mscdecl');
  const setCombatMode = new NativeFunction(setCombatModeAddress, 'void',
    ['pointer', 'int', 'int'], 'thiscall');
  const castSpell = new NativeFunction(castSpellAddress, 'void',
    ['uint32', 'int'], 'mscdecl');

  const hwnd = findWindow(Memory.allocUtf16String('Turbine Device Class'), ptr(0));
  if (hwnd.isNull()) throw new Error('client render window not found');
  const ui = module.base.add(UI_SYSTEM_GLOBAL_RVA).readPointer();
  const uiManager = module.base.add(UI_MANAGER_GLOBAL_RVA).readPointer();
  if (ui.isNull() || uiManager.isNull()) throw new Error('client UI state is unavailable');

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
    combatAction: didForCursorEnum(4),
    spell: didForCursorEnum(5),
    spellAction: didForCursorEnum(6),
    busy: didForCursorEnum(14),
    busyAction: didForCursorEnum(15)
  };
  const cursorEnumMap = [];
  for (let value = 0; value <= 64; ++value) {
    const did = didForCursorEnum(value);
    if (did !== 0) cursorEnumMap.push({value: value, did: did});
  }
  const combatSystem = getCombatSystem();
  if (combatSystem.isNull()) throw new Error('ClientCombatSystem is null');
  const samples = [];
  const useDoneSamples = [];
  const scenarioEvents = [];
  const setCursorSamples = [];
  let updateCount = 0;
  let updateDepth = 0;
  let currentScenario = 'baseline';

  function state() {
    return {
      tickMs: Date.now(),
      threadId: Process.getCurrentThreadId(),
      scenario: currentScenario,
      did: uiManager.add(UI_LAST_CURSOR_DID_OFFSET).readU32(),
      hotX: uiManager.add(UI_LAST_CURSOR_HOT_X_OFFSET).readS32(),
      hotY: uiManager.add(UI_LAST_CURSOR_HOT_Y_OFFSET).readS32(),
      busy: ui.add(UI_BUSY_OFFSET).readS32(),
      targetMode: ui.add(UI_TARGET_MODE_OFFSET).readU32(),
      foundObject: module.base.add(SMARTBOX_FOUND_OBJECT_RVA).readU32(),
      combatMode: combatSystem.add(COMBAT_MODE_OFFSET).readU32(),
      pendingCombatMode: combatSystem.add(COMBAT_PENDING_MODE_OFFSET).readU32()
    };
  }

  const initialState = state();
  if (initialState.busy !== 0) {
    throw new Error('client is already busy; refusing to self-drive P0 actions');
  }

  Interceptor.attach(updateCursor, {
    onEnter() {
      updateDepth++;
      this.before = state();
    },
    onLeave() {
      const after = state();
      after.update = ++updateCount;
      after.didBefore = this.before.did;
      after.busyBefore = this.before.busy;
      samples.push(after);
      send({type: 'cursor_state_p0_update', sample: after});
      updateDepth--;
    }
  });

  Interceptor.attach(setCursorAddress, {
    onEnter(args) {
      this.probeBefore = state();
      this.probeRequestedDid = args[0].toUInt32();
      this.probeInsideUpdate = updateDepth > 0;
    },
    onLeave() {
      const sample = {
        scenario: currentScenario,
        requestedDid: this.probeRequestedDid,
        insideUpdate: this.probeInsideUpdate,
        before: this.probeBefore,
        after: state()
      };
      setCursorSamples.push(sample);
      send({type: 'cursor_state_p0_set_cursor', sample: sample});
    }
  });

  Interceptor.attach(handleUseDoneAddress, {
    onEnter() {
      this.before = state();
      this.updateCountBefore = updateCount;
    },
    onLeave() {
      const after = state();
      const sample = {
        scenario: currentScenario,
        busyBefore: this.before.busy,
        busyAfter: after.busy,
        didBefore: this.before.did,
        didAfter: after.did,
        updateCountBefore: this.updateCountBefore,
        updateCountAfter: updateCount,
        threadId: Process.getCurrentThreadId()
      };
      useDoneSamples.push(sample);
      send({type: 'cursor_state_p0_use_done', sample: sample});
    }
  });

  const stages = SELF_DRIVE ? [
    {delay: 500, scenario: 'enter_noncombat_before', run: function () {
      setCombatMode(getCombatSystem(), COMBAT_MODE_NONCOMBAT, 1);
    }},
    {delay: 2000, scenario: 'enter_magic', run: function () {
      setCombatMode(getCombatSystem(), COMBAT_MODE_MAGIC, 1);
    }},
    {delay: 3500, scenario: 'accepted_cast', run: function () {
      castSpell(ACCEPTED_SELF_SPELL, 0);
    }},
    {delay: 7500, scenario: 'enter_noncombat_refusal', run: function () {
      setCombatMode(getCombatSystem(), COMBAT_MODE_NONCOMBAT, 1);
    }},
    {delay: 10000, scenario: 'refused_cast', run: function () {
      castSpell(ACCEPTED_SELF_SPELL, 0);
    }},
    {delay: 12000, scenario: 'restore_combat', run: function () {
      setCombatMode(combatSystem, initialState.combatMode, 1);
    }}
  ] : [];
  let nextStage = 0;
  let priorDelay = 0;
  let timerCallback = null;

  function scheduleNextStage() {
    if (nextStage >= stages.length) return;
    const relativeDelay = stages[nextStage].delay - priorDelay;
    if (setTimer(hwnd, PROBE_TIMER_ID, relativeDelay, timerCallback) === 0) {
      send({type: 'cursor_state_p0_error',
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
    try { stage.run(); } catch (caught) { error = String(caught); }
    const after = state();
    const event = {scenario: stage.scenario, before: before, after: after, error: error};
    scenarioEvents.push(event);
    send({type: 'cursor_state_p0_scenario', event: event});
    scheduleNextStage();
  }, 'void', ['pointer', 'uint32', 'uint32', 'uint32'], 'stdcall');
  scheduleNextStage();

  setTimeout(function () {
    const verdict = summarize(
      samples, useDoneSamples, scenarioEvents, cursorDids, setCursorSamples);
    const finalState = state();
    const cleanupRestored = finalState.combatMode === initialState.combatMode &&
      finalState.pendingCombatMode === initialState.pendingCombatMode;
    const busyBaselineRestored = finalState.busy === initialState.busy;
    send(Object.assign({
      type: 'cursor_state_p0_result',
      cursorDids: cursorDids,
      cursorEnumMap: cursorEnumMap,
      initialState: initialState,
      finalState: finalState,
      cleanupRestored: cleanupRestored,
      busyBaselineRestored: busyBaselineRestored,
      samples: samples,
      setCursorSamples: setCursorSamples,
      useDoneSamples: useDoneSamples,
      scenarios: scenarioEvents
    }, verdict, {ok: verdict.ok && cleanupRestored && busyBaselineRestored}));
  }, 14500);

  send({
    type: 'cursor_state_p0_ready',
    selfDrive: SELF_DRIVE,
    clientModuleSize: module.size,
    updateCursor: updateCursor.toString(),
    handleUseDone: handleUseDoneAddress.toString(),
    cursorDids: cursorDids,
    cursorEnumMap: cursorEnumMap,
    initialState: initialState
  });
}

if (typeof Interceptor !== 'undefined' && typeof Process !== 'undefined') {
  runLiveProbe();
} else {
  module.exports = {summarize: summarize};
}
