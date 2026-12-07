// original_view_cursor_target_probe.js -- ADR 0022 P0 targeted-use cursor proof.
//
// Prerequisite: use a real item that enters TARGET_MODE_USE_TARGET before
// loading this probe. The probe moves only the hidden client's logical pointer.
// It correlates the native compatibility predicate with the cursor DID selected
// by the retail client, then exits target mode through the client's own setter.
'use strict';

const TARGET_MODE_NONE = 0;
const TARGET_MODE_USE_TARGET = 3;

function releaseOwnedPoint(currentPoint, capturedPoint) {
  return currentPoint === capturedPoint ? null : currentPoint;
}

function evaluateTargetCursorResult(
    samples, cursorDids, beforeCleanupMode, afterCleanupMode,
    forcedFailure) {
  const noTargetSamples = samples.filter(sample => sample.foundObject === 0);
  const compatibleSamples = samples.filter(sample => sample.compatible === true);
  const incompatibleSamples = samples.filter(sample =>
    sample.compatible === false);
  const semanticCorrelationsExact = samples.length > 0 && samples.every(sample => {
    if (sample.foundObject === 0) {
      return sample.compatible === null &&
        sample.compatibilityTarget === 0 &&
        sample.compatibilityTargetingObject === 0 &&
        sample.cursorDid === cursorDids.noTarget;
    }
    if (sample.compatibilityTarget !== sample.foundObject) return false;
    if (sample.compatibilityTargetingObject !== sample.targetingObject) {
      return false;
    }
    if (sample.compatible === true) {
      return sample.cursorDid === cursorDids.compatible;
    }
    if (sample.compatible === false) {
      return sample.cursorDid === cursorDids.incompatible;
    }
    return false;
  });
  const boundarySamples = samples.filter(sample => sample.setCursorObserved === true);
  const boundaryCorrelationsExact = boundarySamples.length > 0 &&
    boundarySamples.every(sample => sample.setCursorDid === sample.cursorDid);
  const boundaryNoTarget = boundarySamples.filter(sample => sample.foundObject === 0);
  const boundaryCompatible = boundarySamples.filter(sample => sample.compatible === true);
  const boundaryIncompatible = boundarySamples.filter(sample =>
    sample.compatible === false);
  const finalBoundaryCoverage = boundaryNoTarget.length > 0 &&
    boundaryCompatible.length > 0 && boundaryIncompatible.length > 0;
  const correlationsExact = semanticCorrelationsExact &&
    boundaryCorrelationsExact && finalBoundaryCoverage;
  const cleanupComplete = beforeCleanupMode === TARGET_MODE_USE_TARGET &&
    afterCleanupMode === TARGET_MODE_NONE;

  let blocker = forcedFailure || null;
  if (blocker === null && noTargetSamples.length === 0) {
    blocker = 'no_target_transition_missing';
  } else if (blocker === null && compatibleSamples.length === 0) {
    blocker = 'compatible_transition_missing';
  } else if (blocker === null && incompatibleSamples.length === 0) {
    blocker = 'incompatible_transition_missing';
  } else if (blocker === null && !correlationsExact) {
    blocker = 'cursor_compatibility_mismatch';
  } else if (blocker === null && !cleanupComplete) {
    blocker = 'target_mode_cleanup_failed';
  }

  return {
    ok: blocker === null,
    blocker: blocker,
    sampleCount: samples.length,
    noTargetCount: noTargetSamples.length,
    compatibleCount: compatibleSamples.length,
    incompatibleCount: incompatibleSamples.length,
    finalBoundaryCount: boundarySamples.length,
    finalBoundaryNoTargetCount: boundaryNoTarget.length,
    finalBoundaryCompatibleCount: boundaryCompatible.length,
    finalBoundaryIncompatibleCount: boundaryIncompatible.length,
    noTargetExample: noTargetSamples[0] || null,
    compatibleExample: compatibleSamples[0] || null,
    incompatibleExample: incompatibleSamples[0] || null,
    semanticCorrelationsExact: semanticCorrelationsExact,
    boundaryCorrelationsExact: boundaryCorrelationsExact,
    finalBoundaryCoverage: finalBoundaryCoverage,
    correlationsExact: correlationsExact,
    cleanupComplete: cleanupComplete
  };
}

function runLiveProbe() {
const CLIENT_MODULE_SIZE = 0x56d000;
const CLIENT_UI_GET_RVA = 0x164d30;
const CLIENT_UI_SET_TARGET_MODE_RVA = 0x1656e0;
const CLIENT_UI_UPDATE_CURSOR_RVA = 0x1653d0;
const UI_MANAGER_SET_CURSOR_RVA = 0x05a910;
const DB_GET_DID_BY_ENUM_RVA = 0x015640;
const TARGET_COMPATIBLE_RVA = 0x188ea0;
const UI_MANAGER_GLOBAL_RVA = 0x43e03c;
const SMARTBOX_FOUND_OBJECT_RVA = 0x43da44;
const TARGETING_OBJECT_RVA = 0x471ae4;

const CLIENT_UI_TARGET_MODE_OFFSET = 44;
const UI_LAST_CURSOR_DID_OFFSET = 564;
const UI_LAST_CURSOR_HOT_X_OFFSET = 568;
const UI_LAST_CURSOR_HOT_Y_OFFSET = 572;

const CURSOR_ENUM_CATEGORY = 6;
const CURSOR_ENUM_NO_TARGET = 0x27;
const CURSOR_ENUM_COMPATIBLE = 0x28;
const CURSOR_ENUM_INCOMPATIBLE = 0x29;
const WM_MOUSEMOVE = 0x0200;
const SCAN_TICK_MS = 24;
const WATCHDOG_IDLE_MS = 5000;

const clientModule = Process.getModuleByName('acclient.exe');
const IMAGE_BASE = clientModule.base;

function exp(moduleName, exportName) {
  return Process.getModuleByName(moduleName).getExportByName(exportName);
}

function bytesMatch(address, expected) {
  return expected.every((value, index) => address.add(index).readU8() === value);
}

function addressInClient(address, width) {
  return address.compare(IMAGE_BASE) >= 0 &&
    address.add(width).compare(IMAGE_BASE.add(clientModule.size)) <= 0;
}

function guardedClientAddress(rva, signature) {
  const address = IMAGE_BASE.add(rva);
  if (clientModule.size !== CLIENT_MODULE_SIZE ||
      !addressInClient(address, signature.length) ||
      !bytesMatch(address, signature)) {
    throw new Error('unsupported acclient targeted-cursor build');
  }
  return address;
}

const getClientUiAddress = guardedClientAddress(
  CLIENT_UI_GET_RVA, [0xa1, 0x54, 0x13, 0x87, 0x00, 0xc3]);
const setTargetModeAddress = guardedClientAddress(
  CLIENT_UI_SET_TARGET_MODE_RVA,
  [0x8b, 0x44, 0x24, 0x04, 0x56, 0x8b, 0xf1, 0x39,
    0x46, 0x2c, 0x74, 0x5d, 0x33, 0xd2, 0x3b, 0xc2]);
const updateCursorAddress = guardedClientAddress(
  CLIENT_UI_UPDATE_CURSOR_RVA,
  [0x83, 0xec, 0x08, 0x53, 0x55, 0x56, 0x57, 0x89,
    0x4c, 0x24, 0x10, 0xe8, 0x40, 0xc9, 0xee, 0xff]);
const setCursorAddress = guardedClientAddress(
  UI_MANAGER_SET_CURSOR_RVA,
  [0x8a, 0x44, 0x24, 0x10, 0x83, 0xec, 0x08, 0x53,
    0x8b, 0x5c, 0x24, 0x14, 0x57, 0x8b, 0x7c, 0x24, 0x1c]);
const getDidByEnumAddress = guardedClientAddress(
  DB_GET_DID_BY_ENUM_RVA,
  [0x8b, 0x44, 0x24, 0x0c, 0x8b, 0x4c, 0x24, 0x08,
    0x56, 0x8b, 0x74, 0x24, 0x08, 0x50, 0x51, 0x56]);
const targetCompatibleAddress = guardedClientAddress(
  TARGET_COMPATIBLE_RVA,
  [0x53, 0x8b, 0x5c, 0x24, 0x08, 0x85, 0xdb, 0x56,
    0x57, 0x0f, 0x84, 0x84, 0x00, 0x00, 0x00, 0xa1]);

const FindWindowW = new NativeFunction(
  exp('user32.dll', 'FindWindowW'), 'pointer',
  ['pointer', 'pointer'], 'stdcall');
const GetWindowLongW = new NativeFunction(
  exp('user32.dll', 'GetWindowLongW'), 'int32',
  ['pointer', 'int'], 'stdcall');
const GetClientRect = new NativeFunction(
  exp('user32.dll', 'GetClientRect'), 'bool',
  ['pointer', 'pointer'], 'stdcall');
const PostMessageW = new NativeFunction(
  exp('user32.dll', 'PostMessageW'), 'bool',
  ['pointer', 'uint', 'uint', 'int32'], 'stdcall');
const GetClientUi = new NativeFunction(
  getClientUiAddress, 'pointer', [], 'mscdecl');
const SetTargetMode = new NativeFunction(
  setTargetModeAddress, 'void', ['pointer', 'int'], 'thiscall');
const GetDidByEnum = new NativeFunction(
  getDidByEnumAddress, 'pointer',
  ['pointer', 'int', 'int'], 'mscdecl');

function pointLParam(x, y) {
  return ((x & 0xffff) | ((y & 0xffff) << 16)) | 0;
}

function didForCursorEnum(value) {
  const result = Memory.alloc(4);
  result.writeU32(0);
  const returned = GetDidByEnum(result, value, CURSOR_ENUM_CATEGORY);
  if (!returned.equals(result)) {
    throw new Error('cursor enum lookup returned an unexpected result pointer');
  }
  return result.readU32();
}

const hwnd = FindWindowW(Memory.allocUtf16String('Turbine Device Class'), ptr(0));
if (hwnd.isNull()) throw new Error('client render window not found');
const outerWndProc = ptr(GetWindowLongW(hwnd, -4) >>> 0);
if (outerWndProc.isNull()) throw new Error('client outer WndProc is null');

const clientRect = Memory.alloc(16);
if (!GetClientRect(hwnd, clientRect)) throw new Error('GetClientRect failed');
const clientWidth = clientRect.add(8).readS32();
const clientHeight = clientRect.add(12).readS32();
if (clientWidth < 64 || clientHeight < 64 ||
    clientWidth > 0x7fff || clientHeight > 0x7fff) {
  throw new Error('client dimensions are outside the probe bounds');
}

const clientUi = GetClientUi();
if (clientUi.isNull()) throw new Error('ClientUISystem is null');
const uiManager = IMAGE_BASE.add(UI_MANAGER_GLOBAL_RVA).readPointer();
if (uiManager.isNull()) throw new Error('UIElementManager is null');

const initialTargetMode = clientUi.add(CLIENT_UI_TARGET_MODE_OFFSET).readU32();
const initialTargetingObject = IMAGE_BASE.add(TARGETING_OBJECT_RVA).readU32();
const cursorDids = {
  noTarget: didForCursorEnum(CURSOR_ENUM_NO_TARGET),
  compatible: didForCursorEnum(CURSOR_ENUM_COMPATIBLE),
  incompatible: didForCursorEnum(CURSOR_ENUM_INCOMPATIBLE)
};

if (initialTargetMode !== TARGET_MODE_USE_TARGET) {
  throw new Error('TARGET_MODE_USE_TARGET is not active');
}
if (initialTargetingObject === 0) {
  throw new Error('targeting object is zero');
}
if (cursorDids.noTarget === 0 || cursorDids.compatible === 0 ||
    cursorDids.incompatible === 0 ||
    new Set(Object.values(cursorDids)).size !== 3) {
  throw new Error('cursor enum mapping is invalid');
}

const points = [];
for (let y = 8; y < clientHeight; y += 32) {
  for (let x = 8; x < clientWidth; x += 32) points.push({x: x, y: y});
}

let nextPoint = 0;
let current = null;
let lastPostedPoint = null;
let compatibilitySeq = 0;
let lastCompatibility = null;
const updateByThread = new Map();
let finished = false;
let cleanupQueued = false;
let cleanupPending = false;
let forcedFailure = null;
let timer = null;
let watchdogTimer = null;
let watchdogFinalTimer = null;
const samples = [];
const sampleKeys = new Set();

function requestFailure(message) {
  if (forcedFailure === null) forcedFailure = message;
  queueCleanup();
}

Interceptor.attach(targetCompatibleAddress, {
  onEnter(args) {
    this.probeCaptureValid = false;
    try {
      this.target = args[0].toUInt32();
      this.targetingObject = IMAGE_BASE.add(TARGETING_OBJECT_RVA).readU32();
      this.probeThreadId = Process.getCurrentThreadId();
      this.probeCaptureValid = true;
    } catch (error) {
      requestFailure('target compatibility entry failed: ' + error.message);
    }
  },
  onLeave(retval) {
    if (!this.probeCaptureValid) return;
    try {
      lastCompatibility = {
        seq: ++compatibilitySeq,
        target: this.target,
        targetingObject: this.targetingObject,
        threadId: this.probeThreadId,
        compatible: (retval.toUInt32() & 0xff) !== 0
      };
    } catch (error) {
      requestFailure('target compatibility exit failed: ' + error.message);
    }
  }
});

Interceptor.attach(setCursorAddress, {
  onEnter(args) {
    this.probeUpdate = updateByThread.get(Process.getCurrentThreadId()) || null;
    this.probeRequestedDid = args[0].toUInt32();
    this.probeHotX = args[1].toInt32();
    this.probeHotY = args[2].toInt32();
  },
  onLeave() {
    if (this.probeUpdate === null) return;
    this.probeUpdate.setCursorCalls.push({
      requestedDid: this.probeRequestedDid,
      requestedHotX: this.probeHotX,
      requestedHotY: this.probeHotY,
      committedDid: uiManager.add(UI_LAST_CURSOR_DID_OFFSET).readU32(),
      threadId: Process.getCurrentThreadId()
    });
  }
});

function cursorState() {
  return {
    did: uiManager.add(UI_LAST_CURSOR_DID_OFFSET).readU32(),
    hotX: uiManager.add(UI_LAST_CURSOR_HOT_X_OFFSET).readS32(),
    hotY: uiManager.add(UI_LAST_CURSOR_HOT_Y_OFFSET).readS32()
  };
}

function clearTimers() {
  if (timer !== null) clearInterval(timer);
  if (watchdogTimer !== null) clearTimeout(watchdogTimer);
  if (watchdogFinalTimer !== null) clearTimeout(watchdogFinalTimer);
}

function emitCleanupFailure(message) {
  finished = true;
  clearTimers();
  send({
    type: 'original_view_cursor_target_error',
    error: message,
    cleanupComplete: false,
    sampleCount: samples.length
  });
}

function postCleanup(force) {
  if (finished) return;
  if (!force && current !== null) {
    cleanupPending = true;
    return;
  }
  cleanupPending = false;
  cleanupQueued = true;
  current = {
    cleanup: true,
    x: clientWidth - 5,
    y: clientHeight - 5,
    packed: pointLParam(clientWidth - 5, clientHeight - 5) >>> 0
  };
  if (!PostMessageW(hwnd, WM_MOUSEMOVE, 0, current.packed | 0)) {
    emitCleanupFailure('cleanup PostMessageW failed');
  }
}

function queueCleanup() {
  if (cleanupQueued || cleanupPending || finished) return;
  postCleanup(false);
}

function finishOnClientThread() {
  if (finished) return;
  const beforeCleanupMode = clientUi.add(CLIENT_UI_TARGET_MODE_OFFSET).readU32();
  try {
    SetTargetMode(clientUi, TARGET_MODE_NONE);
    const afterCleanupMode = clientUi.add(CLIENT_UI_TARGET_MODE_OFFSET).readU32();
    const afterCleanupCursor = cursorState();
    const verdict = evaluateTargetCursorResult(
      samples, cursorDids, beforeCleanupMode, afterCleanupMode, forcedFailure);

    current = null;
    finished = true;
    clearTimers();
    send(Object.assign({
      type: 'original_view_cursor_target_result',
      initialTargetMode: initialTargetMode,
      initialTargetingObject: initialTargetingObject,
      cursorDids: cursorDids,
      beforeCleanupMode: beforeCleanupMode,
      afterCleanupMode: afterCleanupMode,
      afterCleanupCursor: afterCleanupCursor
    }, verdict));
  } catch (error) {
    emitCleanupFailure('target-mode cleanup failed: ' + error.message);
  }
}

Interceptor.attach(updateCursorAddress, {
  onEnter() {
    this.capture = null;
    try {
      if (finished || cleanupQueued || lastPostedPoint === null) return;
      const mode = clientUi.add(CLIENT_UI_TARGET_MODE_OFFSET).readU32();
      const targetingObject = IMAGE_BASE.add(TARGETING_OBJECT_RVA).readU32();
      if (mode !== TARGET_MODE_USE_TARGET ||
          targetingObject !== initialTargetingObject) return;
      this.capture = {
        point: lastPostedPoint,
        threadId: Process.getCurrentThreadId(),
          targetMode: mode,
          targetingObject: targetingObject,
          foundObject: IMAGE_BASE.add(SMARTBOX_FOUND_OBJECT_RVA).readU32(),
          compatibilitySeqStart: compatibilitySeq,
          setCursorCalls: []
        };
        updateByThread.set(this.capture.threadId, this.capture);
    } catch (error) {
      requestFailure('cursor update entry failed: ' + error.message);
    }
  },
  onLeave() {
    if (this.capture === null) return;
      try {
        const cursor = cursorState();
        const finalSetCursor = this.capture.setCursorCalls.length === 0 ? null :
          this.capture.setCursorCalls[this.capture.setCursorCalls.length - 1];
      const compatibility = lastCompatibility !== null &&
        lastCompatibility.seq > this.capture.compatibilitySeqStart &&
        lastCompatibility.target === this.capture.foundObject &&
        lastCompatibility.targetingObject === this.capture.targetingObject &&
        lastCompatibility.threadId === this.capture.threadId ?
        lastCompatibility : null;
      const compatible = this.capture.foundObject === 0 ? null :
        compatibility === null ? 'unobserved' : compatibility.compatible;
      const key = this.capture.point.index + ':' +
        this.capture.foundObject + ':' + compatible + ':' +
        (compatibility === null ? 0 : compatibility.target) + ':' + cursor.did;
      if (sampleKeys.has(key)) return;
      sampleKeys.add(key);
      samples.push({
        x: this.capture.point.x,
        y: this.capture.point.y,
        targetMode: this.capture.targetMode,
        targetingObject: this.capture.targetingObject,
        foundObject: this.capture.foundObject,
        compatible: compatible,
        compatibilityTarget: compatibility === null ? 0 :
          compatibility.target,
        compatibilityTargetingObject: compatibility === null ? 0 :
          compatibility.targetingObject,
          cursorDid: cursor.did,
          cursorHotX: cursor.hotX,
          cursorHotY: cursor.hotY,
          setCursorObserved: finalSetCursor !== null,
          setCursorDid: finalSetCursor === null ? 0 :
            finalSetCursor.committedDid,
          setCursorRequestedDid: finalSetCursor === null ? 0 :
            finalSetCursor.requestedDid,
          setCursorCallCount: this.capture.setCursorCalls.length
        });
      } catch (error) {
        requestFailure('cursor update exit failed: ' + error.message);
      } finally {
        if (updateByThread.get(this.capture.threadId) === this.capture) {
          updateByThread.delete(this.capture.threadId);
        }
      }
  }
});

Interceptor.attach(outerWndProc, {
  onEnter(args) {
    this.point = null;
    try {
      if (finished) return;
      if (current === null || args[1].toUInt32() !== WM_MOUSEMOVE ||
          args[3].toUInt32() !== current.packed) return;
      this.point = current;
    } catch (error) {
      requestFailure('outer WndProc entry failed: ' + error.message);
    }
  },
  onLeave() {
    try {
      if (finished || this.point === null) return;
      if (this.point.cleanup) {
        current = releaseOwnedPoint(current, this.point);
        finishOnClientThread();
        return;
      }
      current = releaseOwnedPoint(current, this.point);
      if (cleanupPending && !finished) postCleanup(false);
      armWatchdog();
    } catch (error) {
      requestFailure('outer WndProc exit failed: ' + error.message);
    }
  }
});

timer = setInterval(function () {
  try {
    if (finished || cleanupQueued || cleanupPending || current !== null) return;
    const hasNoTarget = samples.some(sample => sample.foundObject === 0 &&
      sample.compatible === null && sample.cursorDid === cursorDids.noTarget);
    const hasCompatible = samples.some(sample => sample.compatible === true &&
      sample.cursorDid === cursorDids.compatible);
    const hasIncompatible = samples.some(sample => sample.compatible === false &&
      sample.cursorDid === cursorDids.incompatible);
    if ((hasNoTarget && hasCompatible && hasIncompatible) ||
        nextPoint >= points.length) {
      queueCleanup();
      return;
    }

    const point = points[nextPoint++];
    point.index = nextPoint - 1;
    point.packed = pointLParam(point.x, point.y) >>> 0;
    current = point;
    lastPostedPoint = point;
    if (!PostMessageW(hwnd, WM_MOUSEMOVE, 0, point.packed | 0)) {
      current = null;
      requestFailure('scan PostMessageW failed');
    }
  } catch (error) {
    requestFailure('cursor scan timer failed: ' + error.message);
  }
}, SCAN_TICK_MS);

function armWatchdog() {
  if (finished) return;
  if (watchdogTimer !== null) clearTimeout(watchdogTimer);
  watchdogTimer = setTimeout(function () {
    if (finished) return;
    if (forcedFailure === null) forcedFailure = 'probe inactivity watchdog';
    // A prior mouse message may have been dropped. Replace its ownership token
    // and retry cleanup once; the WndProc hook clears only the token it captured.
    postCleanup(true);
    watchdogFinalTimer = setTimeout(function () {
      if (!finished) {
        emitCleanupFailure(
          'cleanup message not observed before watchdog deadline');
      }
    }, WATCHDOG_IDLE_MS);
  }, WATCHDOG_IDLE_MS);
}

armWatchdog();

send({
  type: 'original_view_cursor_target_ready',
  hwnd: hwnd.toString(),
  outerWndProc: outerWndProc.toString(),
  clientUi: clientUi.toString(),
  uiManager: uiManager.toString(),
  clientModuleSize: clientModule.size,
  clientWidth: clientWidth,
  clientHeight: clientHeight,
  pointCount: points.length,
  initialTargetMode: initialTargetMode,
  initialTargetingObject: initialTargetingObject,
  cursorDids: cursorDids
});
}

if (typeof Interceptor !== 'undefined' && typeof Process !== 'undefined') {
  runLiveProbe();
} else {
  module.exports = {
    evaluateTargetCursorResult: evaluateTargetCursorResult,
    releaseOwnedPoint: releaseOwnedPoint,
    TARGET_MODE_NONE: TARGET_MODE_NONE,
    TARGET_MODE_USE_TARGET: TARGET_MODE_USE_TARGET
  };
}
