// original_view_plugin_text_probe.js -- ADR 0022 P0 plugin text/IME probe.
//
// The probe activates the exact installed DHS IView, captures its IEdit control,
// sends G text/modifier/repeat plus an IME lifecycle, restores the original text,
// and returns the view to its prior activation state. All COM calls run inside
// DHS::WindowMessage on the client thread. Every text event must remain above
// Device::WndProc and produce no retail gameplay action.
'use strict';

function evaluatePluginTextResult(
    results, dhsImeImports, decalControlsImeImports) {
  const textEvents = results.filter(event =>
    event.label.startsWith('plugin_g_') ||
    event.label.startsWith('plugin_upper_g_') ||
    event.label.startsWith('plugin_repeat_g_') ||
    event.label.startsWith('plugin_captured_g_') ||
    event.label.startsWith('plugin_shift_') ||
    event.label.startsWith('plugin_ime_'));
  const imeEvents = textEvents.filter(event =>
    event.label.startsWith('plugin_ime_'));
  const keyedTextEvents = textEvents.filter(event =>
    !event.label.startsWith('plugin_ime_'));
  const keyedTextSafe = keyedTextEvents.length === 7 &&
    keyedTextEvents.every(event => event.keyHitCalls === 0 &&
      event.actionCalls === 0);
  const eventByLabel = label => results.find(event => event.label === label);
  const prepareEvent = eventByLabel('prepare_plugin_edit');
  const lowerEvent = eventByLabel('plugin_g_char');
  const upperEvent = eventByLabel('plugin_upper_g_char');
  const repeatEvent = eventByLabel('plugin_repeat_g_char');
  const shiftDownEvent = eventByLabel('plugin_shift_down');
  const shiftUpEvent = eventByLabel('plugin_shift_up');
  const gDownEvent = eventByLabel('plugin_captured_g_down');
  const gUpEvent = eventByLabel('plugin_captured_g_up');
  const restoreEvent = eventByLabel('restore_plugin_edit');
  const baselineText = prepareEvent === undefined ? null :
    prepareEvent.editTextAfter;
  const pluginCapturePrepared = prepareEvent !== undefined &&
    prepareEvent.viewValidated && prepareEvent.editCaptureHr === 0 &&
    baselineText !== null;
  const counterEndpointsPresent = prepareEvent !== undefined &&
    restoreEvent !== undefined &&
    typeof prepareEvent.keyHitTotalAfterPrepare === 'number' &&
    typeof prepareEvent.actionTotalAfterPrepare === 'number' &&
    typeof restoreEvent.keyHitTotalBeforeRestore === 'number' &&
    typeof restoreEvent.actionTotalBeforeRestore === 'number';
  const keyHitTotalDelta = !counterEndpointsPresent ? null :
    restoreEvent.keyHitTotalBeforeRestore - prepareEvent.keyHitTotalAfterPrepare;
  const actionTotalDelta = !counterEndpointsPresent ? null :
    restoreEvent.actionTotalBeforeRestore - prepareEvent.actionTotalAfterPrepare;
  const unscopedGameplaySuppressed = counterEndpointsPresent &&
    keyHitTotalDelta === 0 &&
    actionTotalDelta === 0;
  const capturedPressesOwned = [lowerEvent, upperEvent, repeatEvent,
    shiftDownEvent, gDownEvent].every(event =>
    event !== undefined && !event.deviceWndProcReached);
  const releasePassThroughObserved = shiftUpEvent !== undefined &&
    shiftUpEvent.deviceWndProcReached && gUpEvent !== undefined &&
    gUpEvent.deviceWndProcReached;
  // The installed IEdit treats one WM_CHAR as one character even when the low
  // repeat word is two. The captured G key-down is translated by the real client
  // pump into one later WM_CHAR before key-up.
  const keyedTextMutated = pluginCapturePrepared &&
    lowerEvent !== undefined && lowerEvent.editTextAfter === baselineText + 'g' &&
    upperEvent !== undefined && upperEvent.editTextAfter === baselineText + 'gG' &&
    repeatEvent !== undefined && repeatEvent.editTextAfter === baselineText + 'gGg' &&
    shiftDownEvent !== undefined &&
      shiftDownEvent.editTextAfter === baselineText + 'gGg' &&
    shiftUpEvent !== undefined &&
      shiftUpEvent.editTextAfter === baselineText + 'gGg' &&
    gDownEvent !== undefined &&
      gDownEvent.editTextAfter === baselineText + 'gGg' &&
    gUpEvent !== undefined &&
      gUpEvent.editTextAfter === baselineText + 'gGgg';
  const imeGameplaySuppressed = imeEvents.length === 3 &&
    imeEvents.every(event => event.keyHitCalls === 0 &&
      event.actionCalls === 0);
  const imeDhsObserved = imeEvents.length === 3 && imeEvents.every(event =>
    event.dhsWindowMessageCalls === 1 &&
      event.dhsConsumedBeforeRaw === 0);
  const imeDhsPassThrough = imeDhsObserved && imeEvents.every(event =>
    event.dhsConsumedAfterRaw === 0);
  const imeRetailForwardingObserved = imeEvents.length === 3 &&
    imeEvents.every(event => event.deviceWndProcReached);
  // This inventories only the static import tables. An empty result does not
  // rule out delay-loading, GetProcAddress, or managed IME handling.
  const imeImportTableEmpty = dhsImeImports.length === 0 &&
    decalControlsImeImports.length === 0;
  const imeTextUnchanged = keyedTextMutated && imeEvents.every(event =>
    event.editTextAfter === baselineText + 'gGgg');
  const restored = restoreEvent !== undefined &&
    restoreEvent.editTextBeforeRestore === baselineText + 'gGgg' &&
    restoreEvent.editTextAfterRestore === baselineText &&
    restoreEvent.viewStateRestored;
  let blocker = null;
  if (results.length !== 12 || textEvents.length !== 10 ||
      keyedTextEvents.length !== 7 || imeEvents.length !== 3) {
    blocker = 'plugin_text_event_matrix_incomplete';
  } else if (!pluginCapturePrepared) {
    blocker = 'plugin_edit_capture_failed';
  } else if (!unscopedGameplaySuppressed) {
    blocker = 'plugin_unscoped_gameplay_action';
  } else if (!keyedTextSafe || !capturedPressesOwned) {
    blocker = 'plugin_keyed_text_not_owned';
  } else if (!releasePassThroughObserved) {
    blocker = 'plugin_release_forwarding_changed';
  } else if (!keyedTextMutated) {
    blocker = 'plugin_keyed_text_not_mutated';
  } else if (!imeGameplaySuppressed) {
    blocker = 'plugin_ime_reached_gameplay';
  } else if (!imeDhsObserved) {
    blocker = 'plugin_ime_dispatch_unobserved';
  } else if (!imeDhsPassThrough) {
    blocker = 'plugin_ime_baseline_changed';
  } else if (!imeRetailForwardingObserved) {
    blocker = 'plugin_ime_forwarding_changed';
  } else if (!imeTextUnchanged) {
    blocker = 'plugin_ime_text_changed_without_payload';
  } else if (!restored) {
    blocker = 'plugin_text_cleanup_failed';
  }
  return {
    ok: blocker === null,
    blocker: blocker,
    keyedTextOwned: keyedTextSafe && capturedPressesOwned,
    keyedTextSafe: keyedTextSafe,
    capturedPressesOwned: capturedPressesOwned,
    releasePassThroughObserved: releasePassThroughObserved,
    keyedTextMutated: keyedTextMutated,
    pluginCapturePrepared: pluginCapturePrepared,
    unscopedGameplaySuppressed: unscopedGameplaySuppressed,
    keyHitTotalDelta: keyHitTotalDelta,
    actionTotalDelta: actionTotalDelta,
    baselineText: baselineText,
    imeGameplaySuppressed: imeGameplaySuppressed,
    imeDhsObserved: imeDhsObserved,
    imeDhsPassThrough: imeDhsPassThrough,
    imeRetailForwardingObserved: imeRetailForwardingObserved,
    imeCompositionPayloadCertified: false,
    imeImportTableEmpty: imeImportTableEmpty,
    imeTextUnchanged: imeTextUnchanged,
    restored: restored,
    dhsImeImports: dhsImeImports,
    decalControlsImeImports: decalControlsImeImports,
    textEventCount: textEvents.length,
    results: results
  };
}

function runLiveProbe() {
const IMAGE_BASE = Process.getModuleByName('acclient.exe').base;
const DEVICE_WNDPROC_RVA = 0x039860;
const FIRE_ACTION_RVA = 0x0328c0;
const CALL_KEY_HIT_RVA = 0x030ea0;
const DHS_WINDOW_MESSAGE_RVA = 0x0000ac60;
const DHS_MODULE_SIZE = 0x24000;
const DECAL_CONTROLS_MODULE_SIZE = 0x78000;
const INJECT_MODULE_SIZE = 0x6b000;
const DHS_VIEW_FIELD_OFFSET = 0x48;
const DHS_EDIT_FIELD_OFFSET = 0x4c;
const IVIEW_VTABLE_RVA = 0x47a4c;
const IEDIT_VTABLE_RVA = 0x4c56c;
const IVIEW_ACTIVATE_SLOT = 14;
const IVIEW_DEACTIVATE_SLOT = 15;
const IVIEW_GET_ACTIVATED_SLOT = 21;
const IEDIT_CAPTURE_SLOT = 25;
const VT_BSTR = 8;
const DISPATCH_PROPERTYGET = 2;
const DISPATCH_PROPERTYPUT = 4;
const DISPID_PROPERTYPUT = -3;
const MAX_EDIT_TEXT_CHARS = 4096;

const WM_KEYDOWN = 0x0100;
const WM_KEYUP = 0x0101;
const WM_CHAR = 0x0102;
const WM_IME_STARTCOMPOSITION = 0x010d;
const WM_IME_ENDCOMPOSITION = 0x010e;
const WM_IME_COMPOSITION = 0x010f;
const VK_G = 0x47;
const VK_SHIFT = 0x10;
const SC_G = 0x22;
const SC_SHIFT = 0x2a;

function exp(moduleName, exportName) {
  return Process.getModuleByName(moduleName).getExportByName(exportName);
}

function imeImports(module) {
  return module.enumerateImports().filter(item =>
    /imm32/i.test(item.module || '') || /^Imm/.test(item.name || ''))
    .map(item => (item.module || '?') + '!' + item.name);
}

function addressInModule(address, module) {
  return address.compare(module.base) >= 0 &&
    address.compare(module.base.add(module.size)) < 0;
}

function bytesMatch(address, offset, expected) {
  return expected.every((value, index) =>
    address.add(offset + index).readU8() === value);
}

function hasDhsWindowMessageSignature(module, address) {
  if (module.size !== DHS_MODULE_SIZE ||
      !addressInModule(address, module) ||
      !addressInModule(address.add(0x6d), module)) {
    return false;
  }
  // Omit relocated absolute operands and pin the distinctive object/message
  // argument loads plus the stdcall RET 0x18 epilogue. See the live derivation
  // in re/offsets/decal-plugin-text.md.
  return bytesMatch(address, 0x00, [0x55, 0x8b, 0xec, 0x6a, 0xff, 0x68]) &&
    bytesMatch(address, 0x0a,
      [0x64, 0xa1, 0x00, 0x00, 0x00, 0x00, 0x50, 0x51, 0x53, 0x56, 0x57, 0xa1]) &&
    bytesMatch(address, 0x29,
      [0x8b, 0x7d, 0x08, 0x80, 0x7f, 0x7c, 0x00, 0x74, 0x26, 0x33, 0xf6,
       0xb9, 0x04, 0x01, 0x00, 0x00, 0x89, 0x75, 0xfc, 0x66, 0x8b, 0x45,
       0x10, 0x8b, 0x5d, 0x14, 0x89, 0x75, 0x08, 0x66, 0x3b, 0xc1]) &&
    bytesMatch(address, 0x4f,
      [0x83, 0xfb, 0x12, 0x75, 0x1a, 0xc6, 0x47, 0x7d, 0x01, 0x33, 0xc0,
       0x8b, 0x4d, 0xf4, 0x64, 0x89, 0x0d]) &&
    bytesMatch(address, 0x64,
      [0x59, 0x5f, 0x5e, 0x5b, 0x8b, 0xe5, 0x5d, 0xc2, 0x18, 0x00]);
}

const FindWindowW = new NativeFunction(
  exp('user32.dll', 'FindWindowW'), 'pointer', ['pointer', 'pointer'], 'stdcall');
const GetWindowLongW = new NativeFunction(
  exp('user32.dll', 'GetWindowLongW'), 'int32', ['pointer', 'int'], 'stdcall');
const PostMessageW = new NativeFunction(
  exp('user32.dll', 'PostMessageW'), 'bool',
  ['pointer', 'uint', 'uint', 'int32'], 'stdcall');
const SysAllocString = new NativeFunction(
  exp('oleaut32.dll', 'SysAllocString'), 'pointer', ['pointer'], 'stdcall');
const SysFreeString = new NativeFunction(
  exp('oleaut32.dll', 'SysFreeString'), 'void', ['pointer'], 'stdcall');
const SysStringLen = new NativeFunction(
  exp('oleaut32.dll', 'SysStringLen'), 'uint', ['pointer'], 'stdcall');
const VariantClear = new NativeFunction(
  exp('oleaut32.dll', 'VariantClear'), 'int', ['pointer'], 'stdcall');

function keyLParam(scanCode, down, repeat) {
  let value = repeat ? 2 : 1;
  value |= (scanCode & 0xff) << 16;
  if (repeat || !down) value = (value | 0x40000000) >>> 0;
  if (!down) value = (value | 0x80000000) >>> 0;
  return value | 0;
}

const hwnd = FindWindowW(Memory.allocUtf16String('Turbine Device Class'), ptr(0));
if (hwnd.isNull()) throw new Error('client render window not found');
const outerWndProc = ptr(GetWindowLongW(hwnd, -4) >>> 0);
const deviceWndProc = IMAGE_BASE.add(DEVICE_WNDPROC_RVA);
const dhsModule = Process.getModuleByName('DHS.dll');
const decalControlsModule = Process.getModuleByName('decalcontrols.dll');
const injectModule = Process.getModuleByName('Inject.dll');
const dhsWindowMessage = dhsModule.base.add(DHS_WINDOW_MESSAGE_RVA);
if (!hasDhsWindowMessageSignature(dhsModule, dhsWindowMessage) ||
    decalControlsModule.size !== DECAL_CONTROLS_MODULE_SIZE ||
    injectModule.size !== INJECT_MODULE_SIZE) {
  throw new Error('unsupported DHS/decalcontrols/Inject plugin-text build');
}
const dhsImeImports = imeImports(dhsModule);
const decalControlsImeImports = imeImports(decalControlsModule);

function zeroed(size) {
  const value = Memory.alloc(size);
  value.writeByteArray(new Array(size).fill(0));
  return value;
}

function getOwnedInterfaceSlot(object, slot) {
  if (object.isNull()) throw new Error('null COM interface');
  const vtable = object.readPointer();
  if (!addressInModule(vtable, decalControlsModule)) {
    throw new Error('DHS interface vtable owner mismatch');
  }
  const address = vtable.add(slot * Process.pointerSize).readPointer();
  if (!addressInModule(address, decalControlsModule)) {
    throw new Error('DHS interface slot owner mismatch');
  }
  return address;
}

function getInjectInterfaceSlot(object, slot) {
  if (object.isNull()) throw new Error('null Inject COM interface');
  const vtable = object.readPointer();
  const expectedVtable = injectModule.base.add(IVIEW_VTABLE_RVA);
  if (!vtable.equals(expectedVtable)) {
    throw new Error('DHS view vtable mismatch');
  }
  const address = vtable.add(slot * Process.pointerSize).readPointer();
  if (!addressInModule(address, injectModule)) {
    throw new Error('DHS view slot owner mismatch');
  }
  return address;
}

function getInterfaceSlot(object, slot) {
  if (object.isNull()) throw new Error('null COM interface');
  const vtable = object.readPointer();
  const expectedVtable = decalControlsModule.base.add(IEDIT_VTABLE_RVA);
  if (!vtable.equals(expectedVtable)) {
    throw new Error('DHS edit control vtable mismatch');
  }
  return getOwnedInterfaceSlot(object, slot);
}

function getPluginEditControl(pluginObject) {
  if (pluginObject.isNull()) throw new Error('DHS plugin object unavailable');
  const edit = pluginObject.add(DHS_EDIT_FIELD_OFFSET).readPointer();
  if (edit.isNull()) throw new Error('DHS edit control unavailable');
  // Validating slot zero also validates the exact IEdit vtable before any
  // native method is called.
  getInterfaceSlot(edit, 0);
  return edit;
}

function getPluginView(pluginObject) {
  if (pluginObject.isNull()) throw new Error('DHS plugin object unavailable');
  const view = pluginObject.add(DHS_VIEW_FIELD_OFFSET).readPointer();
  if (view.isNull()) throw new Error('DHS view unavailable');
  getInjectInterfaceSlot(view, 0);
  return view;
}

function clearExcepInfo(excepInfo) {
  for (const offset of [4, 8, 12]) {
    const value = excepInfo.add(offset).readPointer();
    if (!value.isNull()) SysFreeString(value);
  }
}

const iidDispatch = Memory.alloc(16);
iidDispatch.writeByteArray([
  0x00, 0x04, 0x02, 0x00, 0x00, 0x00, 0x00, 0x00,
  0xc0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x46
]);
const iidNull = zeroed(16);
const textPropertyName = Memory.allocUtf16String('Text');
let cachedEdit = ptr(0);
let cachedDispatch = ptr(0);
let cachedRelease = null;
let cachedInvoke = null;
let cachedTextDispid = null;

function releaseCachedEditDispatch() {
  if (!cachedDispatch.isNull() && cachedRelease !== null) {
    cachedRelease(cachedDispatch);
  }
  cachedEdit = ptr(0);
  cachedDispatch = ptr(0);
  cachedRelease = null;
  cachedInvoke = null;
  cachedTextDispid = null;
}

function ensureCachedEditDispatch(pluginObject) {
  const edit = getPluginEditControl(pluginObject);
  if (!cachedDispatch.isNull()) {
    if (!edit.equals(cachedEdit)) {
      throw new Error('DHS edit control identity changed during probe');
    }
    return;
  }

  const dispatchOutput = zeroed(Process.pointerSize);
  const queryInterface = new NativeFunction(
    getInterfaceSlot(edit, 0), 'int', ['pointer', 'pointer', 'pointer'], 'stdcall');
  const queryHr = queryInterface(edit, iidDispatch, dispatchOutput);
  const dispatch = dispatchOutput.readPointer();
  if (queryHr < 0 || dispatch.isNull()) {
    throw new Error('DHS edit IDispatch query failed: ' + (queryHr >>> 0));
  }

  // Obtain Release through the returned interface before exact-vtable
  // validation, so every later failure can unwind the QueryInterface AddRef.
  let release = null;
  try {
    release = new NativeFunction(
      getOwnedInterfaceSlot(dispatch, 2), 'uint', ['pointer'], 'stdcall');
    if (!dispatch.equals(edit)) {
      throw new Error('DHS edit IDispatch identity mismatch');
    }
    getInterfaceSlot(dispatch, 2);
    const getIdsOfNames = new NativeFunction(
      getInterfaceSlot(dispatch, 5), 'int',
      ['pointer', 'pointer', 'pointer', 'uint', 'uint', 'pointer'], 'stdcall');
    const invoke = new NativeFunction(
      getInterfaceSlot(dispatch, 6), 'int',
      ['pointer', 'int', 'pointer', 'uint', 'uint', 'pointer', 'pointer',
       'pointer', 'pointer'], 'stdcall');
    const names = zeroed(Process.pointerSize);
    names.writePointer(textPropertyName);
    const dispid = zeroed(4);
    const namesHr = getIdsOfNames(dispatch, iidNull, names, 1, 0, dispid);
    if (namesHr < 0) {
      throw new Error('DHS edit Text DISPID lookup failed: ' + (namesHr >>> 0));
    }
    cachedEdit = edit;
    cachedDispatch = dispatch;
    cachedRelease = release;
    cachedInvoke = invoke;
    cachedTextDispid = dispid.readS32();
  } catch (e) {
    if (release !== null) release(dispatch);
    throw e;
  }
}

function readPluginEditText(pluginObject) {
  ensureCachedEditDispatch(pluginObject);
  const params = zeroed(16);
  const result = zeroed(16);
  const excepInfo = zeroed(32);
  const argumentError = zeroed(4);
  const invokeHr = cachedInvoke(cachedDispatch, cachedTextDispid, iidNull, 0,
    DISPATCH_PROPERTYGET, params, result, excepInfo, argumentError);
  try {
    if (invokeHr < 0) {
      throw new Error('DHS edit Text property failed: ' + (invokeHr >>> 0));
    }
    if (result.readU16() !== VT_BSTR) {
      throw new Error('DHS edit Text returned unexpected VARIANT type: ' +
        result.readU16());
    }
    const value = result.add(8).readPointer();
    const length = value.isNull() ? 0 : SysStringLen(value);
    if (length > MAX_EDIT_TEXT_CHARS) {
      throw new Error('DHS edit Text exceeded diagnostic bound: ' + length);
    }
    return value.isNull() ? '' : value.readUtf16String(length);
  } finally {
    VariantClear(result);
    clearExcepInfo(excepInfo);
  }
}

function setPluginEditText(pluginObject, text) {
  ensureCachedEditDispatch(pluginObject);
  const value = SysAllocString(Memory.allocUtf16String(text));
  if (value.isNull()) throw new Error('DHS edit text allocation failed');
  const argument = zeroed(16);
  argument.writeU16(VT_BSTR);
  argument.add(8).writePointer(value);
  const namedArgument = zeroed(4);
  namedArgument.writeS32(DISPID_PROPERTYPUT);
  const params = zeroed(16);
  params.writePointer(argument);
  params.add(4).writePointer(namedArgument);
  params.add(8).writeU32(1);
  params.add(12).writeU32(1);
  const excepInfo = zeroed(32);
  const argumentError = zeroed(4);
  try {
    const hr = cachedInvoke(cachedDispatch, cachedTextDispid, iidNull, 0,
      DISPATCH_PROPERTYPUT, params, ptr(0), excepInfo, argumentError);
    if (hr < 0) {
      throw new Error('DHS edit Text restore failed: ' + (hr >>> 0));
    }
  } finally {
    clearExcepInfo(excepInfo);
    SysFreeString(value);
  }
}

function getViewActivated(view) {
  const output = zeroed(4);
  const getActivated = new NativeFunction(
    getInjectInterfaceSlot(view, IVIEW_GET_ACTIVATED_SLOT), 'int',
    ['pointer', 'pointer'], 'stdcall');
  const hr = getActivated(view, output);
  if (hr < 0) throw new Error('DHS view Activated failed: ' + (hr >>> 0));
  return output.readS16() !== 0;
}

function preparePluginEdit(pluginObject, event) {
  event.prepareRollbackComplete = true;
  const view = getPluginView(pluginObject);
  const edit = getPluginEditControl(pluginObject);
  const wasActive = getViewActivated(view);
  let activatedHere = false;
  event.viewWasActive = wasActive;
  try {
    if (!wasActive) {
      const activate = new NativeFunction(
        getInjectInterfaceSlot(view, IVIEW_ACTIVATE_SLOT), 'int',
        ['pointer'], 'stdcall');
      const hr = activate(view);
      if (hr < 0) throw new Error('DHS view Activate failed: ' + (hr >>> 0));
      activatedHere = true;
      event.prepareRollbackComplete = false;
    }
    const capture = new NativeFunction(
      getInterfaceSlot(edit, IEDIT_CAPTURE_SLOT), 'int', ['pointer'], 'stdcall');
    const captureHr = capture(edit);
    if (captureHr < 0) {
      throw new Error('DHS edit Capture failed: ' + (captureHr >>> 0));
    }
    event.viewValidated = getViewActivated(view);
    event.editCaptureHr = captureHr >>> 0;
  } catch (e) {
    if (activatedHere) {
      const deactivate = new NativeFunction(
        getInjectInterfaceSlot(view, IVIEW_DEACTIVATE_SLOT), 'int',
        ['pointer'], 'stdcall');
      const rollbackHr = deactivate(view);
      event.prepareRollbackComplete = rollbackHr >= 0 &&
        getViewActivated(view) === wasActive;
    } else {
      event.prepareRollbackComplete = true;
    }
    throw e;
  }
}

function restorePluginEdit(pluginObject, baselineText, viewWasActive, event) {
  const view = getPluginView(pluginObject);
  event.editTextBeforeRestore = readPluginEditText(pluginObject);
  setPluginEditText(pluginObject, baselineText);
  event.editTextAfterRestore = readPluginEditText(pluginObject);
  releaseCachedEditDispatch();
  if (!viewWasActive) {
    const deactivate = new NativeFunction(
      getInjectInterfaceSlot(view, IVIEW_DEACTIVATE_SLOT), 'int',
      ['pointer'], 'stdcall');
    const hr = deactivate(view);
    if (hr < 0) throw new Error('DHS view Deactivate failed: ' + (hr >>> 0));
  }
  event.viewStateRestored = getViewActivated(view) === viewWasActive;
}

function abortPreparedPluginEdit(pluginObject, wasActive, event) {
  const view = getPluginView(pluginObject);
  releaseCachedEditDispatch();
  if (!wasActive && getViewActivated(view)) {
    const deactivate = new NativeFunction(
      getInjectInterfaceSlot(view, IVIEW_DEACTIVATE_SLOT), 'int',
      ['pointer'], 'stdcall');
    const hr = deactivate(view);
    if (hr < 0) throw new Error('DHS view rollback failed: ' + (hr >>> 0));
  }
  event.viewStateRestored = getViewActivated(view) === wasActive;
}

let sequence = 0;
let current = null;
let dhsPluginObject = ptr(0);
let finished = false;
let cleanupComplete = false;
let baselineText = null;
let viewWasActive = false;
let keyHitTotal = 0;
let actionTotal = 0;
let failureMessage = null;
let restoreQueued = false;
let prepareSettled = false;
const pending = [];
const results = [];

Interceptor.attach(outerWndProc, {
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
    this.probe.outerResult = retval.toInt32();
    if (this.probe.label === 'restore_plugin_edit') {
      // restorePluginEdit already captured both sides while the client thread
      // was inside DHS::WindowMessage. Never dereference controls afterward.
    } else if (this.probe.editTextError === null) {
      try {
        this.probe.editTextAfter = readPluginEditText(dhsPluginObject);
        if (this.probe.label === 'prepare_plugin_edit') {
          baselineText = this.probe.editTextAfter;
          viewWasActive = this.probe.viewWasActive;
        }
      } catch (e) {
        this.probe.editTextError = String(e);
        if (this.probe.label === 'prepare_plugin_edit') {
          try {
            abortPreparedPluginEdit(
              dhsPluginObject, this.probe.viewWasActive, this.probe);
            cleanupComplete = this.probe.viewStateRestored;
          } catch (rollbackError) {
            this.probe.editTextError += '; rollback: ' + String(rollbackError);
          }
          failureMessage = this.probe.editTextError;
        }
      }
    } else if (this.probe.label === 'prepare_plugin_edit') {
      failureMessage = this.probe.editTextError;
      cleanupComplete = this.probe.prepareRollbackComplete;
    }
    if (this.probe.label === 'prepare_plugin_edit') {
      prepareSettled = true;
      if (failureMessage !== null && baselineText !== null &&
          !cleanupComplete) {
        try {
          requestRestore();
        } catch (restoreError) {
          failureMessage += '; restore post: ' + String(restoreError);
        }
      }
    }
    results.push(this.probe);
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

Interceptor.attach(dhsWindowMessage, {
  onEnter(args) {
    this.probe = null;
    if (current === null || !args[1].equals(hwnd) ||
        (args[2].toUInt32() & 0xffff) !== current.message ||
        args[3].toUInt32() !== current.wParam ||
        args[4].toUInt32() !== current.lParam) {
      return;
    }
    this.probe = current;
    this.consumed = args[5];
    dhsPluginObject = args[0];
    current.dhsWindowMessageCalls++;
    current.dhsConsumedBeforeRaw = this.consumed.readS16();
    current.dhsConsumedBefore = current.dhsConsumedBeforeRaw !== 0;
  },
  onLeave(retval) {
    if (this.probe === null) return;
    this.probe.dhsResult = retval.toInt32();
    this.probe.dhsConsumedAfterRaw = this.consumed.readS16();
    this.probe.dhsConsumedAfter = this.probe.dhsConsumedAfterRaw !== 0;
    try {
      if (this.probe.label === 'prepare_plugin_edit') {
        preparePluginEdit(dhsPluginObject, this.probe);
        this.probe.keyHitTotalAfterPrepare = keyHitTotal;
        this.probe.actionTotalAfterPrepare = actionTotal;
      } else if (this.probe.label === 'restore_plugin_edit') {
        if (baselineText === null) {
          throw new Error('DHS edit baseline unavailable during restore');
        }
        this.probe.keyHitTotalBeforeRestore = keyHitTotal;
        this.probe.actionTotalBeforeRestore = actionTotal;
        restorePluginEdit(
          dhsPluginObject, baselineText, viewWasActive, this.probe);
        cleanupComplete = true;
      }
    } catch (e) {
      this.probe.editTextError = String(e);
    }
  }
});

Interceptor.attach(IMAGE_BASE.add(CALL_KEY_HIT_RVA), {
  onEnter() {
    keyHitTotal++;
    if (current !== null) current.keyHitCalls++;
  }
});

Interceptor.attach(IMAGE_BASE.add(FIRE_ACTION_RVA), {
  onEnter() {
    actionTotal++;
    if (current !== null) current.actionCalls++;
  }
});

function post(label, message, wParam, lParam) {
  const event = {
    seq: ++sequence,
    label: label,
    message: message,
    wParam: wParam >>> 0,
    lParam: lParam >>> 0,
    deviceWndProcReached: false,
    dhsWindowMessageCalls: 0,
    dhsConsumedBeforeRaw: null,
    dhsConsumedAfterRaw: null,
    dhsConsumedBefore: null,
    dhsConsumedAfter: null,
    dhsResult: null,
    viewWasActive: null,
    viewValidated: false,
    editCaptureHr: null,
    prepareRollbackComplete: false,
    editTextAfter: null,
    editTextBeforeRestore: null,
    editTextAfterRestore: null,
    viewStateRestored: false,
    keyHitTotalAfterPrepare: null,
    actionTotalAfterPrepare: null,
    keyHitTotalBeforeRestore: null,
    actionTotalBeforeRestore: null,
    editTextError: null,
    keyHitCalls: 0,
    actionCalls: 0
  };
  pending.push(event);
  if (!PostMessageW(hwnd, message, wParam >>> 0, lParam | 0)) {
    pending.pop();
    if (label === 'prepare_plugin_edit') prepareSettled = true;
    throw new Error('PostMessageW failed for ' + label);
  }
}

function key(label, vk, scanCode, down, repeat) {
  post(label, down ? WM_KEYDOWN : WM_KEYUP, vk,
    keyLParam(scanCode, down, repeat));
}

function requestRestore() {
  if (restoreQueued || cleanupComplete || baselineText === null) return;
  post('restore_plugin_edit', 0, 0, 0);
  restoreQueued = true;
}

function failProbe(error) {
  if (failureMessage === null) failureMessage = String(error);
  if (baselineText === null) {
    // A failed post before preparation changed no plugin state. Preparation
    // failures roll back synchronously in the client-thread hook.
    if (prepareSettled && results.length === 0) cleanupComplete = true;
    return;
  }
  try {
    requestRestore();
  } catch (restoreError) {
    failureMessage += '; restore post: ' + String(restoreError);
  }
}

function finish() {
  if (finished) return;
  if (failureMessage !== null) {
    finished = true;
    send({
      type: 'original_view_plugin_text_error',
      error: failureMessage,
      cleanupComplete: cleanupComplete,
      pending: pending.map(event => event.label),
      results: results
    });
    return;
  }
  if (pending.length === 0 && results.length === 12 && cleanupComplete) {
    finished = true;
    const verdict = evaluatePluginTextResult(
      results, dhsImeImports, decalControlsImeImports);
    verdict.type = 'original_view_plugin_text_result';
    send(verdict);
  } else {
    finished = true;
    send({
      type: 'original_view_plugin_text_error',
      error: 'timed out waiting for posted events',
      pending: pending.map(event => event.label),
      results: results
    });
  }
}

function schedule(delayMs, action, allowAfterFailure) {
  setTimeout(() => {
    if (finished || (failureMessage !== null && allowAfterFailure !== true)) {
      return;
    }
    try {
      action();
    } catch (e) {
      failProbe(e);
    }
  }, delayMs);
}

schedule(200, () => post('prepare_plugin_edit', 0, 0, 0));
schedule(800, () => post('plugin_g_char', WM_CHAR, 0x67, 1));
schedule(1100, () => post('plugin_upper_g_char', WM_CHAR, 0x47, 1));
schedule(1400, () => post('plugin_repeat_g_char', WM_CHAR, 0x67, 2));
schedule(1700, () => key('plugin_shift_down', VK_SHIFT, SC_SHIFT, true, false));
schedule(2000, () => key('plugin_shift_up', VK_SHIFT, SC_SHIFT, false, false));
schedule(2300, () => key('plugin_captured_g_down', VK_G, SC_G, true, false));
schedule(2700, () => key('plugin_captured_g_up', VK_G, SC_G, false, false));
schedule(3100, () => post('plugin_ime_start', WM_IME_STARTCOMPOSITION, 0, 0));
schedule(3400, () => post('plugin_ime_composition', WM_IME_COMPOSITION, 0, 0));
schedule(3700, () => post('plugin_ime_end', WM_IME_ENDCOMPOSITION, 0, 0));
schedule(4200, requestRestore, true);
schedule(5500, finish, true);

send({
  type: 'original_view_plugin_text_ready',
  hwnd: hwnd.toString(),
  outerWndProc: outerWndProc.toString(),
  dhsWindowMessage: dhsWindowMessage.toString(),
  dhsModuleSize: dhsModule.size,
  decalControlsModuleSize: decalControlsModule.size,
  injectModuleSize: injectModule.size
});

rpc.exports = {
  cleanup() {
    PostMessageW(hwnd, WM_KEYUP, VK_G, keyLParam(SC_G, false, false));
    PostMessageW(hwnd, WM_KEYUP, VK_SHIFT,
      keyLParam(SC_SHIFT, false, false));
    PostMessageW(hwnd, WM_IME_ENDCOMPOSITION, 0, 0);
    // COM cleanup is client-thread-only and completed by restore_plugin_edit.
    // The RPC worker must never call or release a Decal control directly.
    return cleanupComplete;
  }
};
}

if (typeof Interceptor !== 'undefined' && typeof Process !== 'undefined') {
  runLiveProbe();
} else {
  module.exports = {evaluatePluginTextResult: evaluatePluginTextResult};
}
