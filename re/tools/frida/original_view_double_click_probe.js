// original_view_double_click_probe.js -- ADR 0022 P0 exact world-use probe.
//
// Verifies one displayed client pixel through the native render picker, then
// posts one ordinary Windows double-click gesture at that same pixel. The
// result requires exactly one ItemHolder::UseObject call for the picked iid.
'use strict';

const IMAGE_BASE = Process.getModuleByName('acclient.exe').base;
const SMARTBOX_FIND_OBJECT_RVA = 0x051ca0;
const SMARTBOX_GET_FOUND_RVA = 0x051d20;
const SMARTBOX_DRAW_NO_BLIT_RVA = 0x054cc0;
const ITEM_HOLDER_USE_RVA = 0x1898b0;
const SET_SELECTED_RVA = 0x18d110;
const SELECTED_IID_RVA = 0x471e54;
const X = 400;
const Y = 256;

const WM_MOUSEMOVE = 0x0200;
const WM_LBUTTONDOWN = 0x0201;
const WM_LBUTTONUP = 0x0202;
const WM_LBUTTONDBLCLK = 0x0203;
const MK_LBUTTON = 0x0001;

function exp(moduleName, exportName) {
  return Process.getModuleByName(moduleName).getExportByName(exportName);
}

const FindWindowW = new NativeFunction(
  exp('user32.dll', 'FindWindowW'), 'pointer', ['pointer', 'pointer'], 'stdcall');
const PostMessageW = new NativeFunction(
  exp('user32.dll', 'PostMessageW'), 'bool',
  ['pointer', 'uint', 'uint', 'int32'], 'stdcall');
const findObject = new NativeFunction(
  IMAGE_BASE.add(SMARTBOX_FIND_OBJECT_RVA), 'bool', ['uint', 'uint']);
const getFoundObject = new NativeFunction(
  IMAGE_BASE.add(SMARTBOX_GET_FOUND_RVA), 'uint', []);
const setSelectedObject = new NativeFunction(
  IMAGE_BASE.add(SET_SELECTED_RVA), 'void', ['uint', 'int'], 'mscdecl');

const hwnd = FindWindowW(Memory.allocUtf16String('Turbine Device Class'), ptr(0));
if (hwnd.isNull()) throw new Error('client render window not found');

const packed = ((X & 0xffff) | ((Y & 0xffff) << 16)) | 0;
const selectedBefore = IMAGE_BASE.add(SELECTED_IID_RVA).readU32();
let frame = 0;
let pickedIid = 0;
let pickerArmed = false;
let gesturePosted = false;
let finished = false;
let cleanupRequested = false;
let cleanupResolve = null;
const useCalls = [];

Interceptor.attach(IMAGE_BASE.add(ITEM_HOLDER_USE_RVA), {
  onEnter(args) {
    useCalls.push({iid: args[0].toUInt32(), a1: args[1].toUInt32(), a2: args[2].toUInt32()});
  }
});

Interceptor.attach(IMAGE_BASE.add(SMARTBOX_DRAW_NO_BLIT_RVA), {
  onEnter() {
    if (finished || frame < 15 || pickedIid !== 0) return;
    findObject(X, Y);
    pickerArmed = true;
  },
  onLeave() {
    if (!pickerArmed || pickedIid !== 0) return;
    pickedIid = getFoundObject();
    pickerArmed = false;
  }
});

function post(message, wParam) {
  if (!PostMessageW(hwnd, message, wParam, packed)) {
    throw new Error('PostMessageW failed for 0x' + message.toString(16));
  }
}

// #include _endscene.js

const endScene = resolveEndScene();
Interceptor.attach(endScene, {
  onEnter() {
    if (cleanupRequested) {
      findObject(0, 0);
      setSelectedObject(selectedBefore, 0);
      cleanupRequested = false;
      const resolve = cleanupResolve;
      cleanupResolve = null;
      if (resolve !== null) resolve(true);
      return;
    }
    if (finished) return;
    frame++;
    try {
      if (!gesturePosted && frame >= 30) {
        if (pickedIid === 0) throw new Error('native picker returned no object');
        post(WM_MOUSEMOVE, 0);
        post(WM_LBUTTONDOWN, MK_LBUTTON);
        post(WM_LBUTTONUP, 0);
        post(WM_LBUTTONDBLCLK, MK_LBUTTON);
        post(WM_LBUTTONUP, 0);
        gesturePosted = true;
      }
      if (gesturePosted && frame >= 150) {
        const selectedAfter = IMAGE_BASE.add(SELECTED_IID_RVA).readU32();
        const matching = useCalls.filter(call => call.iid === pickedIid);
        finished = true;
        findObject(0, 0);
        setSelectedObject(selectedBefore, 0);
        const selectedRestored = IMAGE_BASE.add(SELECTED_IID_RVA).readU32();
        send({
          type: 'original_view_double_click_result',
          ok: pickedIid !== 0 && matching.length === 1 && useCalls.length === 1 &&
            selectedRestored === selectedBefore,
          pixel: {x: X, y: Y},
          pickedIid: pickedIid,
          selectedBefore: selectedBefore,
          selectedAfter: selectedAfter,
          selectedRestored: selectedRestored,
          useCalls: useCalls
        });
      }
    } catch (e) {
      finished = true;
      findObject(0, 0);
      setSelectedObject(selectedBefore, 0);
      send({type: 'original_view_double_click_error', error: String(e), frame: frame});
    }
  }
});

send({
  type: 'original_view_double_click_ready',
  pixel: {x: X, y: Y},
  selectedBefore: selectedBefore,
  endScene: endScene.toString()
});

rpc.exports = {
  cleanup() {
    PostMessageW(hwnd, WM_LBUTTONUP, 0, packed);
    cleanupRequested = true;
    return new Promise(resolve => { cleanupResolve = resolve; });
  }
};
