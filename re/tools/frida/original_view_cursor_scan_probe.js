// original_view_cursor_scan_probe.js -- ADR 0022 P0 native cursor scan.
//
// Moves only the hidden client's logical pointer. It records the top-level
// plugin boundary, the retail UI element under each point, and the client-owned
// cursor DID selected after dispatch. It never presses a button or invokes a
// gameplay action.
'use strict';

const clientModule = Process.getModuleByName('acclient.exe');
const IMAGE_BASE = clientModule.base;
const CLIENT_MODULE_SIZE = 0x56d000;
const SET_CURSOR_RVA = 0x05a910;
const UI_MANAGER_GLOBAL_RVA = 0x43e03c;
const UI_ELEMENT_LIST_OFFSET = 20;
const UI_LAST_CURSOR_DID_OFFSET = 564;
const UI_LAST_CURSOR_HOT_X_OFFSET = 568;
const UI_LAST_CURSOR_HOT_Y_OFFSET = 572;
const UI_LAST_ENTERED_OFFSET = 584;
const UI_ELEMENT_ID_OFFSET = 740;
const UI_ELEMENT_CURSOR_DID_OFFSET = 1360;
const UI_ELEMENT_FLAGS_OFFSET = 1364;
const WM_MOUSEMOVE = 0x0200;

function bytesMatch(address, expected) {
  return expected.every((value, index) => address.add(index).readU8() === value);
}

const setCursorAddress = IMAGE_BASE.add(SET_CURSOR_RVA);
if (clientModule.size !== CLIENT_MODULE_SIZE ||
    !bytesMatch(setCursorAddress,
      [0x8a, 0x44, 0x24, 0x10, 0x83, 0xec, 0x08, 0x53,
        0x8b, 0x5c, 0x24, 0x14, 0x57, 0x8b, 0x7c, 0x24, 0x1c])) {
  throw new Error('unsupported acclient final cursor boundary');
}

function exp(moduleName, exportName) {
  return Process.getModuleByName(moduleName).getExportByName(exportName);
}

const FindWindowW = new NativeFunction(
  exp('user32.dll', 'FindWindowW'), 'pointer', ['pointer', 'pointer'], 'stdcall');
const PostMessageW = new NativeFunction(
  exp('user32.dll', 'PostMessageW'), 'bool',
  ['pointer', 'uint', 'uint', 'int32'], 'stdcall');

function pointLParam(x, y) {
  return ((x & 0xffff) | ((y & 0xffff) << 16)) | 0;
}

const hwnd = FindWindowW(Memory.allocUtf16String('Turbine Device Class'), ptr(0));
if (hwnd.isNull()) throw new Error('client render window not found');
const uiManager = IMAGE_BASE.add(UI_MANAGER_GLOBAL_RVA).readPointer();
if (uiManager.isNull()) throw new Error('UIElementManager is null');

const points = [];
for (let y = 8; y < 768; y += 32) {
  for (let x = 8; x < 1024; x += 32) points.push({x: x, y: y});
}
const namedPoints = [
  {name: 'native_chat_edit', x: 400, y: 740},
  {name: 'door', x: 400, y: 256},
  {name: 'world', x: 800, y: 400},
  {name: 'plugin_text_location', x: 300, y: 296},
  {name: 'top_left', x: 25, y: 55},
  {name: 'center_panel_edge', x: 548, y: 315},
  {name: 'left_edge', x: 3, y: 384},
  {name: 'right_edge', x: 1020, y: 384},
  {name: 'top_edge', x: 512, y: 3},
  {name: 'bottom_edge', x: 512, y: 765}
];
namedPoints.forEach(point => points.push(point));

let current = null;
let nextPoint = 0;
let completed = 0;
let finished = false;
const samples = [];

function readState(point) {
  const entered = uiManager.add(UI_LAST_ENTERED_OFFSET).readPointer();
  return {
    x: point.x,
    y: point.y,
    settleMs: Date.now() - point.postedAt,
    cursorDid: uiManager.add(UI_LAST_CURSOR_DID_OFFSET).readU32(),
    cursorHotX: uiManager.add(UI_LAST_CURSOR_HOT_X_OFFSET).readS32(),
    cursorHotY: uiManager.add(UI_LAST_CURSOR_HOT_Y_OFFSET).readS32(),
    element: entered.toString(),
    elementId: entered.isNull() ? 0 : entered.add(UI_ELEMENT_ID_OFFSET).readU32(),
    elementCursorDid: entered.isNull() ? 0 :
      entered.add(UI_ELEMENT_CURSOR_DID_OFFSET).readU32(),
    elementFlags: entered.isNull() ? 0 :
      entered.add(UI_ELEMENT_FLAGS_OFFSET).readU32(),
    name: point.name || null,
    setCursorCalls: point.setCursorCalls || [],
    finalBoundaryObserved: point.setCursorCalls !== undefined &&
      point.setCursorCalls.some(call => call.committedDid ===
        uiManager.add(UI_LAST_CURSOR_DID_OFFSET).readU32())
  };
}

Interceptor.attach(setCursorAddress, {
  onEnter(args) {
    this.probePoint = current;
    this.probeRequestedDid = args[0].toUInt32();
    this.probeHotX = args[1].toInt32();
    this.probeHotY = args[2].toInt32();
  },
  onLeave() {
    if (this.probePoint === null) return;
    this.probePoint.setCursorCalls.push({
      requestedDid: this.probeRequestedDid,
      requestedHotX: this.probeHotX,
      requestedHotY: this.probeHotY,
      committedDid: uiManager.add(UI_LAST_CURSOR_DID_OFFSET).readU32(),
      threadId: Process.getCurrentThreadId()
    });
  }
});

const timer = setInterval(function () {
  if (finished) return;
  // Do not hook either window procedure here. Frida suppresses a nested hook on
  // the same thread while an enclosing Interceptor callback is active, which
  // would hide the SetCursor call this probe is meant to certify. Instead post
  // one move at a time and sample after the UI thread has had two timer periods
  // to process it.
  if (current !== null) {
    if (Date.now() - current.postedAt < 24) return;
    samples.push(readState(current));
    current = null;
    completed++;
    return;
  }
  if (nextPoint < points.length) {
    const point = points[nextPoint++];
    point.packed = pointLParam(point.x, point.y) >>> 0;
    point.setCursorCalls = [];
    point.postedAt = Date.now();
    current = point;
    if (!PostMessageW(hwnd, WM_MOUSEMOVE, 0, point.packed | 0)) {
      finished = true;
      clearInterval(timer);
      send({type: 'original_view_cursor_scan_error',
        error: 'PostMessageW failed', point: point});
    }
    return;
  }

  finished = true;
  clearInterval(timer);
  const distinct = new Map();
  samples.forEach(sample => {
    const key = sample.cursorDid + ':' + sample.cursorHotX + ':' +
      sample.cursorHotY;
    if (!distinct.has(key)) distinct.set(key, sample);
  });
  const elementArray = uiManager.add(UI_ELEMENT_LIST_OFFSET).readPointer();
  const elementCount = uiManager.add(UI_ELEMENT_LIST_OFFSET + 8).readU32();
  const elementCursorSamples = new Map();
  if (!elementArray.isNull() && elementCount < 100000) {
    for (let i = 0; i < elementCount; i++) {
      const element = elementArray.add(i * Process.pointerSize).readPointer();
      if (element.isNull()) continue;
      const cursorDid = element.add(UI_ELEMENT_CURSOR_DID_OFFSET).readU32();
      if (cursorDid === 0 || elementCursorSamples.has(cursorDid)) continue;
      elementCursorSamples.set(cursorDid, {
        cursorDid: cursorDid,
        element: element.toString(),
        elementId: element.add(UI_ELEMENT_ID_OFFSET).readU32(),
        elementFlags: element.add(UI_ELEMENT_FLAGS_OFFSET).readU32()
      });
    }
  }
  const observedCursorDids = new Set(samples.map(sample => sample.cursorDid));
  const declaredCursorDids = new Set(elementCursorSamples.keys());
  const cursorRoles = {
    arrow: [0x06004d68, 0x06004d6a, 0x06004d6c],
    action: [0x06004d69, 0x06004d6b, 0x06004d6d],
    drag: [0x06006119, 0x06004d72, 0x06004d80],
    resize: [0x06006126, 0x06006127, 0x06006128, 0x06005e66]
  };
  const semanticCoverage = {};
  const semanticPoints = {};
  Object.keys(cursorRoles).forEach(role => {
    const dids = cursorRoles[role];
    semanticCoverage[role] = {
      dids: dids,
      observed: dids.some(did => observedCursorDids.has(did)),
      declaredByLiveElement: dids.some(did => declaredCursorDids.has(did)),
      finalBoundaryObserved: samples.some(sample =>
        dids.indexOf(sample.cursorDid) !== -1 &&
        sample.finalBoundaryObserved === true)
    };
    semanticPoints[role] = samples.filter(
      sample => dids.indexOf(sample.cursorDid) !== -1).slice(0, 64).map(sample => ({
        x: sample.x,
        y: sample.y,
        cursorDid: sample.cursorDid,
        elementId: sample.elementId
      }));
  });
  const nativeTextPoint = samples.find(sample =>
    sample.name === 'native_chat_edit');
  semanticCoverage.text = {
    dids: nativeTextPoint === undefined ? [] : [nativeTextPoint.cursorDid],
    observed: nativeTextPoint !== undefined &&
      cursorRoles.arrow.indexOf(nativeTextPoint.cursorDid) !== -1,
    finalBoundaryObserved: nativeTextPoint !== undefined &&
      nativeTextPoint.finalBoundaryObserved === true,
    clientAuthoredRole: 'Arrow',
    source: 'native chat edit; plugin keyboard ownership is certified separately'
  };
  semanticCoverage.unavailable = {
    dids: [0x06005e6a],
    observed: false,
    declaredByLiveElement: false,
    source: 'target-use state; certify with original_view_cursor_target_probe.js'
  };
  send({
    type: 'original_view_cursor_scan_result',
    ok: completed === points.length,
    pointCount: points.length,
    completed: completed,
    distinct: Array.from(distinct.values()),
    named: samples.filter(sample => sample.name !== null),
    elementCount: elementCount,
    elementCursorSamples: Array.from(elementCursorSamples.values()),
    semanticCoverage: semanticCoverage,
    semanticPoints: semanticPoints,
    semanticCoverageCompleteInThisProbe:
      semanticCoverage.arrow.observed &&
      semanticCoverage.arrow.finalBoundaryObserved &&
      semanticCoverage.action.observed &&
      semanticCoverage.action.finalBoundaryObserved &&
      semanticCoverage.drag.observed &&
      semanticCoverage.drag.finalBoundaryObserved &&
      semanticCoverage.resize.observed &&
      semanticCoverage.resize.finalBoundaryObserved &&
      semanticCoverage.text.observed &&
      semanticCoverage.text.finalBoundaryObserved
  });
}, 12);

send({
  type: 'original_view_cursor_scan_ready',
  hwnd: hwnd.toString(),
  uiManager: uiManager.toString(),
  pointCount: points.length
});
