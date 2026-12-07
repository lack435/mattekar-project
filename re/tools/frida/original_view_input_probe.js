// original_view_input_probe.js -- ADR 0022 P0 correlated input-arbitration probe.
//
// Runs a small, reversible G/text-entry sequence through the current client
// window procedure on the render/main thread. It observes three boundaries:
// the plugin-owned top WndProc, the client's native OnMessage entry, and the
// native key-hit handler's explicit consumed result. For injected G key-down,
// an explicit not-consumed result is changed to consumed before action-map
// dispatch, modeling the reserved Original View toggle without implementing a
// player-facing mode. No physical input or unrelated client event is changed.
'use strict';

const IMAGE_BASE = Process.getModuleByName('acclient.exe').base;
const INPUT_SINGLETON_RVA = 0x437ff4;
const CALL_KEY_HIT_RVA = 0x030ea0;
const FIRE_ACTION_RVA = 0x0328c0;
const INPUT_ON_MESSAGE_RVA = 0x28abc0;
const PSZ = Process.pointerSize;

const WM_KEYDOWN = 0x0100;
const WM_KEYUP = 0x0101;
const WM_CHAR = 0x0102;
const WM_IME_STARTCOMPOSITION = 0x010d;
const WM_IME_ENDCOMPOSITION = 0x010e;
const WM_IME_COMPOSITION = 0x010f;
const VK_G = 0x47;
const VK_RETURN = 0x0d;
const VK_ESCAPE = 0x1b;
const VK_SHIFT = 0x10;
const SC_G = 0x22;
const SC_RETURN = 0x1c;
const SC_ESCAPE = 0x01;
const SC_SHIFT = 0x2a;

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

function moduleAt(address) {
  const module = Process.findModuleByAddress(address);
  return module === null ? null : {
    name: module.name,
    offset: address.sub(module.base).toString()
  };
}

function hexBytes(address, count) {
  return Array.from(new Uint8Array(address.readByteArray(count)))
    .map(value => value.toString(16).padStart(2, '0')).join(' ');
}

function followRelativeJumps(address) {
  const chain = [address];
  let currentAddress = address;
  for (let depth = 0; depth < 8; depth++) {
    if (currentAddress.readU8() !== 0xe9) break;
    const displacement = currentAddress.add(1).readS32();
    currentAddress = currentAddress.add(5 + displacement);
    chain.push(currentAddress);
  }
  return {entry: address, effective: currentAddress, chain: chain};
}

function keyboardLParam(scanCode, down, repeat) {
  let value = repeat ? 2 : 1;
  value |= (scanCode & 0xff) << 16;
  if (repeat) value = (value | 0x40000000) >>> 0;
  if (!down) value = (value | 0xc0000000) >>> 0;
  return value | 0;
}

const inputManager = IMAGE_BASE.add(INPUT_SINGLETON_RVA).readPointer();
if (inputManager.isNull()) throw new Error('ICIDM input singleton is null');
const inputVtable = inputManager.readPointer();
const getTextMode = new NativeFunction(inputVtable.add(43 * PSZ).readPointer(),
  'bool', ['pointer'], 'thiscall');

const className = Memory.allocUtf16String('Turbine Device Class');
const hwnd = FindWindowW(className, ptr(0));
if (hwnd.isNull()) throw new Error('client render window not found');
const wndProc = ptr(GetWindowLongW(hwnd, -4) >>> 0);
if (wndProc.isNull()) throw new Error('client window procedure is null');

const callKeyHit = followRelativeJumps(IMAGE_BASE.add(CALL_KEY_HIT_RVA));
const fireAction = followRelativeJumps(IMAGE_BASE.add(FIRE_ACTION_RVA));
const inputOnMessage = followRelativeJumps(IMAGE_BASE.add(INPUT_ON_MESSAGE_RVA));

let current = null;
let sequence = 0;
let frame = 0;
let finished = false;
let reservedGHeld = false;
let chatOpenedByProbe = false;
const results = [];
const pending = [];

Interceptor.attach(wndProc, {
  onEnter(args) {
    this.probe = null;
    const message = args[1].toUInt32();
    const wParam = args[2].toUInt32();
    const lParam = args[3].toUInt32();
    const index = pending.findIndex(event => event.message === message &&
      event.wParam === wParam && event.lParam === lParam);
    if (index < 0) return;
    const event = pending.splice(index, 1)[0];
    event.textModeBefore = !!getTextMode(inputManager);
    this.probe = event;
    current = event;
  },
  onLeave(retval) {
    if (this.probe === null) return;
    const event = this.probe;
    event.wndProcResult = retval.toInt32();
    event.textModeAfter = !!getTextMode(inputManager);
    if (event.label === 'enter_chat_down' && event.textModeAfter) {
      chatOpenedByProbe = true;
    } else if (event.label === 'escape_chat_up' && !event.textModeAfter) {
      chatOpenedByProbe = false;
    }
    event.pluginConsumed = !event.clientOnMessageReached;
    event.nativeTextConsumed = event.clientOnMessageReached &&
      event.textModeBefore && (event.message === WM_KEYDOWN ||
        event.message === WM_KEYUP || event.message === WM_CHAR);
    event.explicitNotConsumed = event.clientOnMessageReached &&
      !event.nativeTextConsumed && event.keyHit !== undefined &&
      !event.keyHit.originalConsumed;
    results.push(event);
    current = null;
  }
});

Interceptor.attach(inputOnMessage.effective, {
  onEnter(args) {
    if (current === null) return;
    const message = args[0].add(4).readU32();
    if (message === current.message) {
      current.clientOnMessageReached = true;
    }
  }
});

Interceptor.attach(callKeyHit.effective, {
  onEnter(args) {
    this.probe = current;
    if (this.probe === null) return;
    const qualified = args[0];
    this.outAction = args[1];
    this.probe.keyHit = {
      key: qualified.readU32(),
      metamode: qualified.add(4).readU32(),
      activation: qualified.add(8).readU32()
    };
  },
  onLeave(retval) {
    if (this.probe === null || this.probe.keyHit === undefined) return;
    const consumed = (retval.toUInt32() & 0xff) !== 0;
    this.probe.keyHit.originalConsumed = consumed;
    if (this.outAction !== undefined && !this.outAction.isNull()) {
      this.probe.keyHit.matchedAction = this.outAction.readU32();
    }
    if (this.probe.reserveG && !this.probe.keyDown && reservedGHeld) {
      retval.replace(ptr(1));
      this.probe.keyHit.returnedConsumed = true;
      this.probe.pairedReleaseSuppressed = true;
      reservedGHeld = false;
    } else if (this.probe.reserveG && this.probe.keyDown &&
        !this.probe.textModeBefore && !consumed) {
      retval.replace(ptr(1));
      this.probe.keyHit.returnedConsumed = true;
      this.probe.wouldToggle = true;
      reservedGHeld = true;
    } else {
      this.probe.keyHit.returnedConsumed = consumed;
    }
  }
});

Interceptor.attach(fireAction.effective, {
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
  },
  onLeave() {
    if (this.probe === null || this.action === undefined) return;
    this.probe.actions.push(this.action);
  }
});

function dispatch(label, message, wParam, lParam, reserveG, keyDown) {
  const event = {
    seq: ++sequence,
    label: label,
    message: message,
    wParam: wParam,
    lParam: lParam >>> 0,
    reserveG: !!reserveG,
    keyDown: !!keyDown,
    clientOnMessageReached: false,
    actions: []
  };
  pending.push(event);
  if (!PostMessageW(hwnd, message, wParam, lParam)) {
    pending.pop();
    throw new Error('PostMessageW failed for ' + label);
  }
}

function key(label, vk, scanCode, down, reserveG) {
  dispatch(label, down ? WM_KEYDOWN : WM_KEYUP, vk,
    keyboardLParam(scanCode, down, false), reserveG, down);
}

function runStep() {
  switch (frame) {
  case 30:
    key('world_g_down', VK_G, SC_G, true, true);
    break;
  case 40:
    key('world_g_up', VK_G, SC_G, false, true);
    break;
  case 60:
    key('enter_chat_down', VK_RETURN, SC_RETURN, true, false);
    break;
  case 70:
    key('enter_chat_up', VK_RETURN, SC_RETURN, false, false);
    break;
  case 90:
    key('text_g_down', VK_G, SC_G, true, true);
    break;
  case 100:
    dispatch('text_g_char', WM_CHAR, 0x67, 1, false, false);
    break;
  case 110:
    key('text_g_up', VK_G, SC_G, false, true);
    break;
  case 120:
    key('text_shift_down', VK_SHIFT, SC_SHIFT, true, false);
    break;
  case 130:
    key('text_upper_g_down', VK_G, SC_G, true, true);
    break;
  case 140:
    dispatch('text_upper_g_char', WM_CHAR, 0x47, 1, false, false);
    break;
  case 150:
    key('text_upper_g_up', VK_G, SC_G, false, true);
    break;
  case 160:
    key('text_shift_up', VK_SHIFT, SC_SHIFT, false, false);
    break;
  case 170:
    dispatch('text_repeat_g_down', WM_KEYDOWN, VK_G,
      keyboardLParam(SC_G, true, true), true, true);
    break;
  case 180:
    dispatch('text_repeat_g_char', WM_CHAR, 0x67, 2, false, false);
    break;
  case 190:
    key('text_repeat_g_up', VK_G, SC_G, false, true);
    break;
  case 200:
    dispatch('text_ime_start', WM_IME_STARTCOMPOSITION, 0, 0, false, false);
    break;
  case 210:
    dispatch('text_ime_composition', WM_IME_COMPOSITION, 0, 0, false, false);
    break;
  case 220:
    dispatch('text_ime_end', WM_IME_ENDCOMPOSITION, 0, 0, false, false);
    break;
  case 240:
    key('escape_chat_down', VK_ESCAPE, SC_ESCAPE, true, false);
    break;
  case 250:
    key('escape_chat_up', VK_ESCAPE, SC_ESCAPE, false, false);
    break;
  case 290:
    if (pending.length !== 0 || results.length !== 20) break;
    const byLabel = label => results.find(event => event.label === label);
    const textLabels = ['text_g_down', 'text_upper_g_down',
      'text_repeat_g_down'];
    const textGEvents = textLabels.map(byLabel);
    const imeEvents = results.filter(event => event.label.startsWith('text_ime_'));
    finished = true;
    send({
      type: 'original_view_input_result',
      ok: results.length === 20 &&
        byLabel('world_g_down').wouldToggle &&
        byLabel('world_g_down').keyHit.originalConsumed === false &&
        byLabel('world_g_down').keyHit.returnedConsumed === true &&
        byLabel('world_g_down').actions.length === 0 &&
        byLabel('world_g_up').pairedReleaseSuppressed &&
        byLabel('world_g_up').actions.length === 0 &&
        byLabel('enter_chat_down').textModeAfter &&
        textGEvents.every(event => event.textModeBefore &&
          !event.wouldToggle && event.actions.length === 0) &&
        imeEvents.length === 3 &&
        imeEvents.every(event => event.textModeBefore &&
          event.clientOnMessageReached && !event.pluginConsumed &&
          event.actions.length === 0) &&
        !byLabel('escape_chat_up').textModeAfter,
      eventCount: results.length,
      worldG: {
        originalConsumed: byLabel('world_g_down').keyHit.originalConsumed,
        returnedConsumed: byLabel('world_g_down').keyHit.returnedConsumed,
        wouldToggle: !!byLabel('world_g_down').wouldToggle,
        actionCount: byLabel('world_g_down').actions.length,
        releaseSuppressed: !!byLabel('world_g_up').pairedReleaseSuppressed
      },
      nativeText: textGEvents.map(event => ({
        label: event.label,
        textModeBefore: event.textModeBefore,
        wouldToggle: !!event.wouldToggle,
        actionCount: event.actions.length,
        repeat: event.label === 'text_repeat_g_down' ?
          (event.lParam & 0x40000000) !== 0 : false
      })),
      ime: imeEvents.map(event => ({
        label: event.label,
        clientOnMessageReached: event.clientOnMessageReached,
        pluginConsumed: event.pluginConsumed,
        actionCount: event.actions.length
      })),
      textModeAfterEnter: byLabel('enter_chat_down').textModeAfter,
      textModeAfterEscape: byLabel('escape_chat_up').textModeAfter
    });
    break;
  case 550:
    finished = true;
    send({
      type: 'original_view_input_error',
      error: 'timed out waiting for posted probe events',
      pending: pending.map(event => event.label),
      eventCount: results.length
    });
    break;
  }
}

// Run the active sequence on the same thread and cadence as the bridge's
// existing main-thread input application.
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
      send({type: 'original_view_input_error', error: String(e), frame: frame});
    }
  }
});

send({
  type: 'original_view_input_ready',
  hwnd: hwnd.toString(),
  wndProc: wndProc.toString(),
  wndProcModule: moduleAt(wndProc),
  inputManager: inputManager.toString(),
  callKeyHit: callKeyHit.entry.toString(),
  callKeyHitEffective: callKeyHit.effective.toString(),
  callKeyHitChain: callKeyHit.chain.map(address => address.toString()),
  callKeyHitBytes: hexBytes(callKeyHit.entry, 16),
  fireAction: fireAction.entry.toString(),
  fireActionEffective: fireAction.effective.toString(),
  fireActionChain: fireAction.chain.map(address => address.toString()),
  fireActionBytes: hexBytes(fireAction.entry, 16),
  inputOnMessage: inputOnMessage.entry.toString(),
  inputOnMessageEffective: inputOnMessage.effective.toString(),
  inputOnMessageChain: inputOnMessage.chain.map(address => address.toString()),
  inputOnMessageBytes: hexBytes(inputOnMessage.entry, 16),
  endScene: endScene.toString(),
  endSceneRva: endSceneRva(endScene)
});

rpc.exports = {
  cleanup() {
    PostMessageW(hwnd, WM_KEYUP, VK_G, keyboardLParam(SC_G, false, false));
    PostMessageW(hwnd, WM_KEYUP, VK_SHIFT,
      keyboardLParam(SC_SHIFT, false, false));
    PostMessageW(hwnd, WM_KEYUP, VK_RETURN,
      keyboardLParam(SC_RETURN, false, false));
    reservedGHeld = false;
    if (chatOpenedByProbe) {
      PostMessageW(hwnd, WM_KEYDOWN, VK_ESCAPE,
        keyboardLParam(SC_ESCAPE, true, false));
      PostMessageW(hwnd, WM_KEYUP, VK_ESCAPE,
        keyboardLParam(SC_ESCAPE, false, false));
      chatOpenedByProbe = false;
    }
    return true;
  }
};
