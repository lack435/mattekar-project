// original_view_pointer_probe.js -- ADR 0022 P0 pointer-arbitration probe.
//
// Posts reversible pointer gestures to one Decal toolbar pixel and one empty
// world pixel. It correlates the outer plugin WndProc, the retail Device
// WndProc, the UI key-hit handler, and native action dispatch. The probe does
// not suppress or duplicate any event.
'use strict';

const IMAGE_BASE = Process.getModuleByName('acclient.exe').base;
const DEVICE_WNDPROC_RVA = 0x039860;
const INPUT_SINGLETON_RVA = 0x437ff4;
const CALL_KEY_HIT_RVA = 0x030ea0;
const FIRE_ACTION_RVA = 0x0328c0;
const UI_MANAGER_GLOBAL_RVA = 0x43e03c;
const UI_LAST_ENTERED_OFFSET = 584;
const UI_ELEMENT_ID_OFFSET = 740;
const SMARTBOX_ELEMENT_ID = 0x1000049a;

const WM_MOUSEMOVE = 0x0200;
const WM_LBUTTONDOWN = 0x0201;
const WM_LBUTTONUP = 0x0202;
const MK_LBUTTON = 0x0001;

function exp(moduleName, exportName) {
  return Process.getModuleByName(moduleName).getExportByName(exportName);
}

const FindWindowW = new NativeFunction(
  exp('user32.dll', 'FindWindowW'), 'pointer', ['pointer', 'pointer'], 'stdcall');
const GetWindowLongW = new NativeFunction(
  exp('user32.dll', 'GetWindowLongW'), 'int32', ['pointer', 'int'], 'stdcall');
const PostMessageW = new NativeFunction(
  exp('user32.dll', 'PostMessageW'), 'bool',
  ['pointer', 'uint', 'uint', 'int32'], 'stdcall');

function lParam(x, y) {
  return ((x & 0xffff) | ((y & 0xffff) << 16)) | 0;
}

function followRelativeJumps(address) {
  let currentAddress = address;
  for (let depth = 0; depth < 8; depth++) {
    if (currentAddress.readU8() !== 0xe9) break;
    currentAddress = currentAddress.add(5 + currentAddress.add(1).readS32());
  }
  return currentAddress;
}

const className = Memory.allocUtf16String('Turbine Device Class');
const hwnd = FindWindowW(className, ptr(0));
if (hwnd.isNull()) throw new Error('client render window not found');
const outerWndProc = ptr(GetWindowLongW(hwnd, -4) >>> 0);
const deviceWndProc = IMAGE_BASE.add(DEVICE_WNDPROC_RVA);
const callKeyHit = followRelativeJumps(IMAGE_BASE.add(CALL_KEY_HIT_RVA));
const fireAction = followRelativeJumps(IMAGE_BASE.add(FIRE_ACTION_RVA));
const inputManager = IMAGE_BASE.add(INPUT_SINGLETON_RVA).readPointer();
const uiManager = IMAGE_BASE.add(UI_MANAGER_GLOBAL_RVA).readPointer();
if (uiManager.isNull()) throw new Error('UIElementManager is null');

let sequence = 0;
let frame = 0;
let current = null;
let finished = false;
let probeButtonHeld = false;
const pending = [];
const results = [];

function findPending(message, wParam, packed) {
  return pending.findIndex(event => event.message === message &&
    event.wParam === wParam && event.lParam === packed);
}

Interceptor.attach(outerWndProc, {
  onEnter(args) {
    this.probe = null;
    const message = args[1].toUInt32();
    const wParam = args[2].toUInt32();
    const packed = args[3].toUInt32();
    const index = findPending(message, wParam, packed);
    if (index < 0) return;
    this.probe = pending.splice(index, 1)[0];
    const entered = uiManager.add(UI_LAST_ENTERED_OFFSET).readPointer();
    this.probe.nativeElementBefore = entered.toString();
    this.probe.nativeElementVtableBefore = entered.isNull() ? null :
      entered.readPointer().toString();
    this.probe.nativeElementIdBefore = entered.isNull() ? 0 :
      entered.add(UI_ELEMENT_ID_OFFSET).readU32();
    this.probe.nativeUiOwnerBefore = !entered.isNull() &&
      this.probe.nativeElementIdBefore !== SMARTBOX_ELEMENT_ID;
    current = this.probe;
  },
  onLeave(retval) {
    if (this.probe === null) return;
    const entered = uiManager.add(UI_LAST_ENTERED_OFFSET).readPointer();
    this.probe.outerResult = retval.toInt32();
    this.probe.nativeElement = entered.toString();
    this.probe.nativeElementVtable = entered.isNull() ? null :
      entered.readPointer().toString();
    this.probe.nativeElementId = entered.isNull() ? 0 :
      entered.add(UI_ELEMENT_ID_OFFSET).readU32();
    this.probe.nativeUiOwnerAfter = !entered.isNull() &&
      this.probe.nativeElementId !== SMARTBOX_ELEMENT_ID;
    results.push(this.probe);
    send({type: 'original_view_pointer_event', event: this.probe});
    current = null;
  }
});

Interceptor.attach(deviceWndProc, {
  onEnter(args) {
    if (current === null) return;
    if (args[1].toUInt32() === current.message &&
        args[2].toUInt32() === current.wParam &&
        args[3].toUInt32() === current.lParam) {
      current.deviceWndProcReached = true;
    }
  }
});

Interceptor.attach(callKeyHit, {
  onEnter(args) {
    this.probe = current;
    if (this.probe === null) return;
    const control = args[0];
    this.probe.keyHit = {
      key: control.readU32(),
      metamode: control.add(4).readU32(),
      activation: control.add(8).readU32()
    };
  },
  onLeave(retval) {
    if (this.probe === null || this.probe.keyHit === undefined) return;
    this.probe.keyHit.consumed = (retval.toUInt32() & 0xff) !== 0;
  }
});

Interceptor.attach(fireAction, {
  onEnter(args) {
    this.probe = current;
    if (this.probe === null) return;
    const event = args[0];
    this.action = {
      action: event.readU32(),
      inputMap: event.add(4).readU32(),
      key: event.add(8).readU32(),
      metamode: event.add(12).readU32(),
      activation: event.add(16).readU32(),
      extentBits: event.add(20).readU32()
    };
    this.probe.actions.push(this.action);
  }
});

function post(label, message, wParam, x, y) {
  const packed = lParam(x, y) >>> 0;
  const event = {
    seq: ++sequence,
    label: label,
    message: message,
    wParam: wParam,
    lParam: packed,
    x: x,
    y: y,
    deviceWndProcReached: false,
    actions: []
  };
  pending.push(event);
  if (!PostMessageW(hwnd, message, wParam, packed | 0)) {
    pending.pop();
    throw new Error('PostMessageW failed for ' + label);
  }
  if (message === WM_LBUTTONDOWN) probeButtonHeld = true;
  if (message === WM_LBUTTONUP) probeButtonHeld = false;
}

function requireMove(label, expectPlugin, expectNativeUi) {
  const move = results.find(event => event.label === label);
  if (move === undefined) {
    throw new Error('ownership precondition event missing: ' + label);
  }
  if (expectPlugin) {
    if (move.deviceWndProcReached || move.actions.length !== 0) {
      throw new Error('plugin ownership precondition failed: ' + label);
    }
  } else if (!move.deviceWndProcReached ||
             move.nativeUiOwnerAfter !== expectNativeUi) {
    throw new Error('native ownership precondition failed: ' + label);
  }
}

function runStep() {
  try {
    switch (frame) {
  case 30: post('plugin_move', WM_MOUSEMOVE, 0, 195, 10); break;
  case 40:
    requireMove('plugin_move', true, false);
    post('plugin_down', WM_LBUTTONDOWN, MK_LBUTTON, 195, 10);
    break;
  case 50: post('plugin_up', WM_LBUTTONUP, 0, 195, 10); break;
  case 80: post('plugin_restore_move', WM_MOUSEMOVE, 0, 195, 10); break;
  case 90:
    requireMove('plugin_restore_move', true, false);
    post('plugin_restore_down', WM_LBUTTONDOWN, MK_LBUTTON, 195, 10);
    break;
  case 100: post('plugin_restore_up', WM_LBUTTONUP, 0, 195, 10); break;
  case 120: post('native_chat_move', WM_MOUSEMOVE, 0, 100, 752); break;
  case 130:
    requireMove('native_chat_move', false, true);
    post('native_chat_down', WM_LBUTTONDOWN, MK_LBUTTON, 100, 752);
    break;
  case 140: post('native_chat_up', WM_LBUTTONUP, 0, 100, 752); break;
  case 170: post('world_move', WM_MOUSEMOVE, 0, 800, 400); break;
  case 180:
    requireMove('world_move', false, false);
    post('world_down', WM_LBUTTONDOWN, MK_LBUTTON, 800, 400);
    break;
  case 190: post('world_up', WM_LBUTTONUP, 0, 800, 400); break;
  case 230:
    if (pending.length !== 0 || results.length !== 12) break;
    const pluginDown = results.find(event => event.label === 'plugin_down');
    const pluginUp = results.find(event => event.label === 'plugin_up');
    const nativeDown = results.find(event => event.label === 'native_chat_down');
    const nativeUp = results.find(event => event.label === 'native_chat_up');
    const worldDown = results.find(event => event.label === 'world_down');
    const worldUp = results.find(event => event.label === 'world_up');
    finished = true;
    send({
      type: 'original_view_pointer_result',
      ok: results.length === 12 &&
        !pluginDown.deviceWndProcReached && !pluginUp.deviceWndProcReached &&
        pluginDown.actions.length === 0 && pluginUp.actions.length === 0 &&
        nativeDown.deviceWndProcReached && nativeUp.deviceWndProcReached &&
        nativeDown.nativeUiOwnerBefore && nativeDown.actions.length === 1 &&
        worldDown.deviceWndProcReached && worldUp.deviceWndProcReached &&
        !worldDown.nativeUiOwnerBefore && worldDown.actions.length === 1,
      inputManager: inputManager.toString(),
      results: results
    });
    break;
  case 400:
    finished = true;
    send({
      type: 'original_view_pointer_error',
      error: 'timed out waiting for posted probe events',
      pending: pending.map(event => event.label),
      results: results
    });
    break;
    }
  } catch (e) {
    if (probeButtonHeld) {
      PostMessageW(hwnd, WM_LBUTTONUP, 0, 0);
      probeButtonHeld = false;
    }
    finished = true;
    send({
      type: 'original_view_pointer_error',
      error: String(e),
      results: results
    });
  }
}

// #include _endscene.js

const endScene = resolveEndScene();
Interceptor.attach(endScene, {
  onEnter() {
    if (finished) return;
    frame++;
    try {
      runStep();
    } catch (e) {
      finished = true;
      send({type: 'original_view_pointer_error', error: String(e), frame: frame});
    }
  }
});

send({
  type: 'original_view_pointer_ready',
  hwnd: hwnd.toString(),
  outerWndProc: outerWndProc.toString(),
  deviceWndProc: deviceWndProc.toString(),
  callKeyHit: callKeyHit.toString(),
  fireAction: fireAction.toString()
});

rpc.exports = {
  cleanup() {
    if (probeButtonHeld) {
      PostMessageW(hwnd, WM_LBUTTONUP, 0, lParam(800, 400));
      probeButtonHeld = false;
    }
    return true;
  }
};
