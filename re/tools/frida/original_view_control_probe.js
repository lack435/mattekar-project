// original_view_control_probe.js -- ADR 0022 P0 gameplay-control probe.
//
// Exercises bounded native keyboard, RMB-look, wheel, repeat, modifier, and
// focus-loss paths. Every posted press has a paired release and focus state is
// restored. Direct CameraManager calls prove the native mouse-look seam by
// observing client-owned CameraSet mutation; scene setup is restored separately.
'use strict';

const IMAGE_BASE = Process.getModuleByName('acclient.exe').base;
const INPUT_SINGLETON_RVA = 0x437ff4;
const SMARTBOX_GLOBAL_RVA = 0x43da58;
const FIRE_ACTION_RVA = 0x0328c0;
const FIRE_INPUT_RVA = 0x289890;
const CALL_KEY_HIT_RVA = 0x030ea0;
const RELEASE_PRESSED_KEYS_RVA = 0x28a620;
const CAMERA_MOUSE_LOOK_RVA = 0x056260;
const SMARTBOX_CAMERA_OFFSET = 160;

const WM_SETFOCUS = 0x0007;
const WM_KILLFOCUS = 0x0008;
const WM_KEYDOWN = 0x0100;
const WM_KEYUP = 0x0101;
const WM_MOUSEMOVE = 0x0200;
const WM_RBUTTONDOWN = 0x0204;
const WM_RBUTTONUP = 0x0205;
const WM_MOUSEWHEEL = 0x020a;
const MK_RBUTTON = 0x0002;
const VK_W = 0x57;
const VK_C = 0x43;
const VK_SHIFT = 0x10;
const SC_W = 0x11;
const SC_C = 0x2e;
const SC_SHIFT = 0x2a;
const FOCUS_OFFSET = 1005;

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

function followRelativeJumps(address) {
  let currentAddress = address;
  for (let depth = 0; depth < 8; depth++) {
    if (currentAddress.readU8() !== 0xe9) break;
    currentAddress = currentAddress.add(5 + currentAddress.add(1).readS32());
  }
  return currentAddress;
}

function keyLParam(scanCode, down, repeat) {
  let value = repeat ? 2 : 1;
  value |= (scanCode & 0xff) << 16;
  if (repeat || !down) value = (value | 0x40000000) >>> 0;
  if (!down) value = (value | 0x80000000) >>> 0;
  return value | 0;
}

function pointLParam(x, y) {
  return ((x & 0xffff) | ((y & 0xffff) << 16)) | 0;
}

const hwnd = FindWindowW(Memory.allocUtf16String('Turbine Device Class'), ptr(0));
if (hwnd.isNull()) throw new Error('client render window not found');
const wndProc = ptr(GetWindowLongW(hwnd, -4) >>> 0);
const inputManager = IMAGE_BASE.add(INPUT_SINGLETON_RVA).readPointer();
if (inputManager.isNull()) throw new Error('ICIDM input singleton is null');
const smartBox = IMAGE_BASE.add(SMARTBOX_GLOBAL_RVA).readPointer();
if (smartBox.isNull()) throw new Error('SmartBox is null');
const cameraManager = smartBox.add(SMARTBOX_CAMERA_OFFSET).readPointer();
if (cameraManager.isNull()) throw new Error('CameraManager is null');
const cameraSet = cameraManager.add(0xbc).readPointer();
if (cameraSet.isNull()) throw new Error('CameraSet is null');
const focusBefore = inputManager.add(FOCUS_OFFSET).readU8() !== 0;
const cameraMouseLook = new NativeFunction(
  IMAGE_BASE.add(CAMERA_MOUSE_LOOK_RVA), 'void', ['pointer', 'int', 'int'], 'thiscall');
const cameraBefore = {
  x: cameraSet.add(64).readS16(),
  y: cameraSet.add(66).readS16(),
  time: cameraSet.add(128).readDouble()
};

let frame = 0;
let sequence = 0;
let current = null;
let finished = false;
let releasePressedKeysCalls = 0;
let combatToggleParity = 0;
let cleanupRequested = false;
let cleanupResolve = null;
const pending = [];
const results = [];
const mouseLookCalls = [];

Interceptor.attach(wndProc, {
  onEnter(args) {
    this.probe = null;
    const message = args[1].toUInt32();
    const wParam = args[2].toUInt32();
    const lParam = args[3].toUInt32();
    const index = pending.findIndex(event => event.message === message &&
      event.wParam === wParam && event.lParam === lParam);
    if (index < 0) return;
    this.probe = pending.splice(index, 1)[0];
    current = this.probe;
  },
  onLeave(retval) {
    if (this.probe === null) return;
    this.probe.wndProcResult = retval.toInt32();
    this.probe.focusAfter = inputManager.add(FOCUS_OFFSET).readU8() !== 0;
    results.push(this.probe);
    current = null;
  }
});

Interceptor.attach(followRelativeJumps(IMAGE_BASE.add(FIRE_ACTION_RVA)), {
  onEnter(args) {
    if (current === null) return;
    const event = args[0];
    current.actions.push({
      action: event.readU32(),
      inputMap: event.add(4).readU32(),
      key: event.add(8).readU32(),
      metamode: event.add(12).readU32(),
      activation: event.add(16).readU32(),
      extentBits: event.add(20).readU32(),
      start: event.add(32).readU8() !== 0,
      repeatDelta: event.add(48).readU32(),
      repeatTotal: event.add(52).readU32()
    });
  }
});

Interceptor.attach(IMAGE_BASE.add(FIRE_INPUT_RVA), {
  onEnter(args) {
    if (current === null) return;
    current.fireInputCalls = current.fireInputCalls || [];
    current.fireInputCalls.push({
      control: args[0].toUInt32(),
      controlType: args[1].toUInt32(),
      data: args[2].toUInt32(),
      timestamp: args[3].toUInt32()
    });
  }
});

Interceptor.attach(followRelativeJumps(IMAGE_BASE.add(CALL_KEY_HIT_RVA)), {
  onEnter() {
    this.probe = current;
  },
  onLeave(retval) {
    if (this.probe === null) return;
    this.probe.keyHitConsumed = (retval.toUInt32() & 0xff) !== 0;
  }
});

Interceptor.attach(IMAGE_BASE.add(RELEASE_PRESSED_KEYS_RVA), {
  onEnter() {
    releasePressedKeysCalls++;
  }
});

function applyMouseLook(dx, dy) {
  const call = {
    dx: dx,
    dy: dy,
    beforeX: cameraSet.add(64).readS16(),
    beforeY: cameraSet.add(66).readS16(),
    beforeTime: cameraSet.add(128).readDouble()
  };
  cameraMouseLook(cameraManager, dx, dy);
  call.afterX = cameraSet.add(64).readS16();
  call.afterY = cameraSet.add(66).readS16();
  call.afterTime = cameraSet.add(128).readDouble();
  mouseLookCalls.push(call);
}

function performCleanup() {
  PostMessageW(hwnd, WM_KEYUP, VK_W, keyLParam(SC_W, false, false));
  PostMessageW(hwnd, WM_KEYUP, VK_SHIFT,
    keyLParam(SC_SHIFT, false, false));
  PostMessageW(hwnd, WM_KEYUP, VK_C, keyLParam(SC_C, false, false));
  PostMessageW(hwnd, WM_RBUTTONUP, 0, worldPoint);
  if (combatToggleParity !== 0) {
    PostMessageW(hwnd, WM_KEYDOWN, VK_C, keyLParam(SC_C, true, false));
    PostMessageW(hwnd, WM_KEYUP, VK_C, keyLParam(SC_C, false, false));
    combatToggleParity = 0;
  }
  if (focusBefore) PostMessageW(hwnd, WM_SETFOCUS, 0, 0);
  else PostMessageW(hwnd, WM_KILLFOCUS, 0, 0);
  cameraSet.add(64).writeS16(cameraBefore.x);
  cameraSet.add(66).writeS16(cameraBefore.y);
  cameraSet.add(128).writeDouble(cameraBefore.time);
  cleanupRequested = false;
  if (cleanupResolve !== null) {
    const resolve = cleanupResolve;
    cleanupResolve = null;
    resolve(true);
  }
}

function post(label, message, wParam, lParam) {
  const event = {
    seq: ++sequence,
    label: label,
    message: message,
    wParam: wParam >>> 0,
    lParam: lParam >>> 0,
    actions: []
  };
  pending.push(event);
  if (!PostMessageW(hwnd, message, wParam >>> 0, lParam | 0)) {
    pending.pop();
    throw new Error('PostMessageW failed for ' + label);
  }
}

function key(label, vk, scanCode, down, repeat) {
  post(label, down ? WM_KEYDOWN : WM_KEYUP, vk,
    keyLParam(scanCode, down, repeat));
}

const worldPoint = pointLParam(800, 400);
function runStep() {
  switch (frame) {
  case 30: key('w_down', VK_W, SC_W, true, false); break;
  case 40: key('w_repeat', VK_W, SC_W, true, true); break;
  case 50: key('w_up', VK_W, SC_W, false, false); break;
  case 70: key('shift_down', VK_SHIFT, SC_SHIFT, true, false); break;
  case 80: key('shift_w_down', VK_W, SC_W, true, false); break;
  case 90: key('shift_w_up', VK_W, SC_W, false, false); break;
  case 100: key('shift_up', VK_SHIFT, SC_SHIFT, false, false); break;
  case 120: key('combat_down', VK_C, SC_C, true, false); combatToggleParity ^= 1; break;
  case 130: key('combat_up', VK_C, SC_C, false, false); break;
  case 155: key('combat_restore_down', VK_C, SC_C, true, false); combatToggleParity ^= 1; break;
  case 165: key('combat_restore_up', VK_C, SC_C, false, false); break;
  case 185: post('rmb_move', WM_MOUSEMOVE, 0, worldPoint); break;
  case 195: post('rmb_down', WM_RBUTTONDOWN, MK_RBUTTON, worldPoint); break;
  case 205: applyMouseLook(12, -7); break;
  case 215: applyMouseLook(-12, 7); break;
  case 225: post('rmb_up', WM_RBUTTONUP, 0, worldPoint); break;
  case 245: post('wheel_up', WM_MOUSEWHEEL, 120 << 16, worldPoint); break;
  case 265: post('wheel_down', WM_MOUSEWHEEL, 0xff88 << 16, worldPoint); break;
  case 285: post('focus_gain_for_test', WM_SETFOCUS, 0, 0); break;
  case 300: key('focus_w_down', VK_W, SC_W, true, false); break;
  case 315: post('focus_loss', WM_KILLFOCUS, 0, 0); break;
  case 340:
    if (focusBefore) post('focus_restore', WM_SETFOCUS, 0, 0);
    break;
  case 380:
    if (pending.length !== 0) break;
    const byLabel = label => results.find(event => event.label === label);
    finished = true;
    send({
      type: 'original_view_control_result',
      ok: results.length === (focusBefore ? 20 : 19) &&
        byLabel('w_down').actions.length > 0 &&
        byLabel('w_up').actions.length > 0 &&
        byLabel('shift_w_down').actions.length > 0 &&
        byLabel('combat_down').actions.length > 0 &&
        byLabel('rmb_down').actions.length > 0 &&
        byLabel('rmb_up').actions.length > 0 &&
        (byLabel('wheel_up').fireInputCalls || []).length === 2 &&
        (byLabel('wheel_down').fireInputCalls || []).length === 2 &&
        releasePressedKeysCalls > 0 && mouseLookCalls.length === 2 &&
        mouseLookCalls.some(call => call.beforeX !== call.afterX ||
          call.beforeY !== call.afterY || call.beforeTime !== call.afterTime) &&
        inputManager.add(FOCUS_OFFSET).readU8() === (focusBefore ? 1 : 0),
      focusBefore: focusBefore,
      focusAfter: inputManager.add(FOCUS_OFFSET).readU8() !== 0,
      releasePressedKeysCalls: releasePressedKeysCalls,
      mouseLookCalls: mouseLookCalls,
      results: results
    });
    break;
  case 600:
    finished = true;
    send({
      type: 'original_view_control_error',
      error: 'timed out waiting for posted events',
      pending: pending.map(event => event.label),
      results: results
    });
    break;
  }
}

// #include _endscene.js

const endScene = resolveEndScene();
Interceptor.attach(endScene, {
  onEnter() {
    if (cleanupRequested) {
      performCleanup();
      return;
    }
    if (finished) return;
    frame++;
    try {
      runStep();
    } catch (e) {
      finished = true;
      send({type: 'original_view_control_error', error: String(e), frame: frame});
    }
  }
});

send({
  type: 'original_view_control_ready',
  hwnd: hwnd.toString(),
  inputManager: inputManager.toString(),
  cameraManager: cameraManager.toString(),
  cameraSet: cameraSet.toString(),
  focusBefore: focusBefore,
  endScene: endScene.toString()
});

rpc.exports = {
  cleanup() {
    // Queue client-memory restoration onto EndScene. Post releases now as a
    // fail-safe if rendering is stalled and the bounded RPC cannot drain.
    PostMessageW(hwnd, WM_KEYUP, VK_W, keyLParam(SC_W, false, false));
    PostMessageW(hwnd, WM_KEYUP, VK_SHIFT,
      keyLParam(SC_SHIFT, false, false));
    PostMessageW(hwnd, WM_KEYUP, VK_C, keyLParam(SC_C, false, false));
    PostMessageW(hwnd, WM_RBUTTONUP, 0, worldPoint);
    cleanupRequested = true;
    return new Promise(resolve => { cleanupResolve = resolve; });
  }
};
