// cursor_recall_p0_probe.js -- ADR 0023 P0 Lifestone Recall boundary proof.
//
// Casts the known Lifestone Recall spell through ClientMagicSystem::CastSpell on
// the client UI thread. The test character may be teleported. The probe records
// every client-authored busy open/close at the final SetCursor boundary and waits
// for the ordinary cast interval plus the later recall/teleport interval.
'use strict';

const CLIENT_MODULE_SIZE = 0x56d000;
const UPDATE_CURSOR_RVA = 0x1653d0;
const SET_CURSOR_RVA = 0x05a910;
const GET_DID_BY_ENUM_RVA = 0x015640;
const GET_COMBAT_SYSTEM_RVA = 0x16b210;
const CAST_SPELL_RVA = 0x168de0;
const UI_SYSTEM_GLOBAL_RVA = 0x471354;
const UI_MANAGER_GLOBAL_RVA = 0x43e03c;
const UI_BUSY_OFFSET = 0x14;
const UI_LAST_CURSOR_DID_OFFSET = 0x234;
const COMBAT_MODE_OFFSET = 0x1c;
const COMBAT_PENDING_MODE_OFFSET = 0x20;
const CURSOR_ENUM_CATEGORY = 6;
const LIFESTONE_RECALL_SPELL = 0x0663;
const COMBAT_MODE_MAGIC = 8;
const PROBE_TIMER_ID = 0x434f4452;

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

function evaluateRecallCursorResult(result) {
  const busyDids = [result.cursorDids.busy, result.cursorDids.busyAction];
  const opens = result.setCursorSamples.filter(sample =>
    sample.after.busy !== 0 && busyDids.indexOf(sample.after.did) !== -1);
  const closes = result.setCursorSamples.filter(sample =>
    sample.after.busy === 0 && busyDids.indexOf(sample.before.did) !== -1 &&
    busyDids.indexOf(sample.after.did) === -1);
  const downstream = opens.concat(closes).every(sample =>
    sample.insideUpdate === true);
  const orderedIntervals = opens.length >= 2 && closes.length >= 2 &&
    opens[0].after.tickMs < closes[0].after.tickMs &&
    closes[0].after.tickMs <= opens[1].after.tickMs &&
    opens[1].after.tickMs < closes[1].after.tickMs;
  const cleanupRestored = result.finalState.busy === result.initialState.busy &&
    result.finalState.combatMode === result.initialState.combatMode &&
    result.finalState.pendingCombatMode === result.initialState.pendingCombatMode;
  return {
    ok: result.initialState.busy === 0 &&
      result.initialState.combatMode === COMBAT_MODE_MAGIC &&
      result.castIssued === true && orderedIntervals && downstream &&
      cleanupRestored,
    busyOpenCount: opens.length,
    busyCloseCount: closes.length,
    orderedIntervals: orderedIntervals,
    downstreamFinalBoundaries: downstream,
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
  const castSpellAddress = guardedAddress(module, CAST_SPELL_RVA,
    [0x81, 0xec, 0x48, 0x01, 0x00, 0x00], 'cast spell');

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
  const castSpell = new NativeFunction(
    castSpellAddress, 'void', ['uint32', 'int'], 'mscdecl');

  const hwnd = findWindow(Memory.allocUtf16String('Turbine Device Class'), ptr(0));
  if (hwnd.isNull()) throw new Error('client render window not found');
  const ui = module.base.add(UI_SYSTEM_GLOBAL_RVA).readPointer();
  const uiManager = module.base.add(UI_MANAGER_GLOBAL_RVA).readPointer();
  const combatSystem = getCombatSystem();
  if (ui.isNull() || uiManager.isNull() || combatSystem.isNull()) {
    throw new Error('client Recall cursor state is unavailable');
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
    busy: didForCursorEnum(14),
    busyAction: didForCursorEnum(15)
  };
  let updateDepth = 0;
  let castIssued = false;
  const setCursorSamples = [];

  function state() {
    return {
      tickMs: Date.now(),
      threadId: Process.getCurrentThreadId(),
      did: uiManager.add(UI_LAST_CURSOR_DID_OFFSET).readU32(),
      busy: ui.add(UI_BUSY_OFFSET).readS32(),
      combatMode: combatSystem.add(COMBAT_MODE_OFFSET).readU32(),
      pendingCombatMode: combatSystem.add(COMBAT_PENDING_MODE_OFFSET).readU32()
    };
  }

  const initialState = state();
  if (initialState.busy !== 0 || initialState.combatMode !== COMBAT_MODE_MAGIC) {
    throw new Error('enter idle magic mode before the Recall probe');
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
        requestedDid: this.probeRequestedDid,
        insideUpdate: this.probeInsideUpdate,
        before: this.probeBefore,
        after: state()
      });
    }
  });

  const timerCallback = new NativeCallback(function (timerHwnd, message, timerId) {
    killTimer(timerHwnd, timerId);
    castIssued = true;
    castSpell(LIFESTONE_RECALL_SPELL, 0);
  }, 'void', ['pointer', 'uint32', 'uint32', 'uint32'], 'stdcall');
  const scheduledTimerId = setTimer(hwnd, PROBE_TIMER_ID, 500, timerCallback);
  if (scheduledTimerId === 0) {
    throw new Error('SetTimer failed for Lifestone Recall');
  }

  setTimeout(function () {
    // Keep the NativeCallback rooted until the one-shot timer has fired.
    void timerCallback;
    const result = {
      spell: LIFESTONE_RECALL_SPELL,
      cursorDids: cursorDids,
      castIssued: castIssued,
      initialState: initialState,
      finalState: state(),
      setCursorSamples: setCursorSamples
    };
    send(Object.assign(
      {type: 'cursor_recall_p0_result'}, result, evaluateRecallCursorResult(result)));
  }, 14500);

  send({
    type: 'cursor_recall_p0_ready',
    spell: LIFESTONE_RECALL_SPELL,
    updateCursor: updateCursor.toString(),
    setCursor: setCursorAddress.toString(),
    initialState: initialState,
    cursorDids: cursorDids
  });
}

if (typeof Interceptor !== 'undefined' && typeof Process !== 'undefined') {
  runLiveProbe();
} else {
  module.exports = {evaluateRecallCursorResult: evaluateRecallCursorResult};
}
