// original_view_capture_probe.js -- ADR 0022 P0 bounded CPU transport probe.
//
// Captures a bounded run of full D3D9 backbuffer frames at the final system
// EndScene seam, copies each locked staging surface into a three-slot tight-
// pitch CPU ring, and reports producer timing plus byte-exact copy validation.
// It publishes measurements only; no player-facing mode or persistent hook is
// installed. The generic run_frida_probe driver unloads this script afterward.
'use strict';

const PSZ = Process.pointerSize;
const DEV_GETBACKBUFFER = 18;
const DEV_GETRTDATA = 32;
const DEV_CREATEOFFSCREEN = 36;
const DEV_GETCREATIONPARAMETERS = 9;
const DEV_GETSWAPCHAIN = 14;
const S_RELEASE = 2;
const S_GETDESC = 12;
const S_LOCKRECT = 13;
const S_UNLOCKRECT = 14;
const D3DPOOL_SYSTEMMEM = 2;
const D3DLOCK_READONLY = 0x10;
const TARGET_FRAMES = 180;
const WARMUP_FRAMES = 15;
const SLOT_COUNT = 3;
const HEADER_BYTES = 128;
const SLOT_HEADER_BYTES = 16;
const CONSUMER_READY_OFFSET = 76;
const FILE_MAP_ALL_ACCESS = 0x000f001f;
const PAGE_READWRITE = 0x04;
const SECURITY_DESCRIPTOR_REVISION = 1;
const SECURITY_DESCRIPTOR_MIN_LENGTH = 20;
const PROBE_MAGIC = 0x3050564f; // "OVP0" in little-endian memory
const GENERIC_READ_WRITE = 0xc0000000;
const FILE_SHARE_READ_WRITE = 0x00000003;
const OPEN_EXISTING = 3;
const CLIENT_ACTIVE_APP_RVA = 0x438197;
const FRAME_SLEEP_GATE_RVA = 0x392c1;
const INPUT_SINGLETON_RVA = 0x437ff4;
const CALL_KEY_HIT_RVA = 0x030ea0;
const FIRE_ACTION_RVA = 0x0328c0;
const CALL_CHARACTER_HANDLER_RVA = 0x031350;
const WM_KEYDOWN = 0x0100;
const WM_KEYUP = 0x0101;
const WM_CHAR = 0x0102;
const VK_G = 0x47;
const SC_G = 0x22;
const ENTRY_TARGET_MS = 100;
// Replaced by ac_original_view_capture_probe.py before the script is loaded.
// Keep safe defaults so direct/manual loads retain the original P0 behavior.
const PROBE_WINDOW_MODE = 'hidden'; // @probe-window-mode
const PROBE_PRESENT_MODE = 'none'; // @probe-present-mode
const PROBE_WINDOW_SOAK_MS = 0; // @probe-window-soak-ms
const PROBE_ENTRY_TRIGGER = 'consumer-ready'; // @probe-entry-trigger

function exp(moduleName, exportName) {
  return Process.getModuleByName(moduleName).getExportByName(exportName);
}

function vslot(obj, index) {
  return obj.readPointer().add(index * PSZ).readPointer();
}

function vfn(obj, index, ret, args) {
  return new NativeFunction(vslot(obj, index), ret, args, 'stdcall');
}

function release(obj) {
  if (obj !== null && !obj.isNull()) {
    vfn(obj, S_RELEASE, 'uint', ['pointer'])(obj);
  }
}

const QueryPerformanceCounter = new NativeFunction(
  exp('kernel32.dll', 'QueryPerformanceCounter'), 'bool', ['pointer'], 'stdcall');
const QueryPerformanceFrequency = new NativeFunction(
  exp('kernel32.dll', 'QueryPerformanceFrequency'), 'bool', ['pointer'], 'stdcall');
const memcmp = new NativeFunction(
  exp('msvcrt.dll', 'memcmp'), 'int', ['pointer', 'pointer', 'uint']);
const CreateFileMappingW = new SystemFunction(
  exp('kernel32.dll', 'CreateFileMappingW'), 'pointer',
  ['pointer', 'pointer', 'uint', 'uint', 'uint', 'pointer'], 'stdcall');
const OpenFileMappingW = new SystemFunction(
  exp('kernel32.dll', 'OpenFileMappingW'), 'pointer',
  ['uint', 'bool', 'pointer'], 'stdcall');
const MapViewOfFile = new NativeFunction(
  exp('kernel32.dll', 'MapViewOfFile'), 'pointer',
  ['pointer', 'uint', 'uint', 'uint', 'uint'], 'stdcall');
const UnmapViewOfFile = new NativeFunction(
  exp('kernel32.dll', 'UnmapViewOfFile'), 'bool', ['pointer'], 'stdcall');
const CloseHandle = new NativeFunction(
  exp('kernel32.dll', 'CloseHandle'), 'bool', ['pointer'], 'stdcall');
const InterlockedExchange = new NativeFunction(
  exp('kernel32.dll', 'InterlockedExchange'), 'int32',
  ['pointer', 'int32'], 'stdcall');
const GetLastError = new NativeFunction(
  exp('kernel32.dll', 'GetLastError'), 'uint', [], 'stdcall');
const InitializeSecurityDescriptor = new NativeFunction(
  exp('advapi32.dll', 'InitializeSecurityDescriptor'), 'bool',
  ['pointer', 'uint'], 'stdcall');
const SetSecurityDescriptorDacl = new NativeFunction(
  exp('advapi32.dll', 'SetSecurityDescriptorDacl'), 'bool',
  ['pointer', 'bool', 'pointer', 'bool'], 'stdcall');
const GetEnvironmentVariableW = new NativeFunction(
  exp('kernel32.dll', 'GetEnvironmentVariableW'), 'uint',
  ['pointer', 'pointer', 'uint'], 'stdcall');
const CreateFileW = new SystemFunction(
  exp('kernel32.dll', 'CreateFileW'), 'pointer',
  ['pointer', 'uint', 'uint', 'pointer', 'uint', 'uint', 'pointer'], 'stdcall');
const IsWindowVisible = new NativeFunction(
  exp('user32.dll', 'IsWindowVisible'), 'bool', ['pointer'], 'stdcall');
const IsIconic = new NativeFunction(
  exp('user32.dll', 'IsIconic'), 'bool', ['pointer'], 'stdcall');
const ShowWindow = new NativeFunction(
  exp('user32.dll', 'ShowWindow'), 'bool', ['pointer', 'int'], 'stdcall');
const ShowWindowAsync = new NativeFunction(
  exp('user32.dll', 'ShowWindowAsync'), 'bool', ['pointer', 'int'], 'stdcall');
const GetWindowLongW = new NativeFunction(
  exp('user32.dll', 'GetWindowLongW'), 'int32', ['pointer', 'int'], 'stdcall');
const GetWindowThreadProcessId = new NativeFunction(
  exp('user32.dll', 'GetWindowThreadProcessId'), 'uint',
  ['pointer', 'pointer'], 'stdcall');
const PostMessageW = new NativeFunction(
  exp('user32.dll', 'PostMessageW'), 'bool',
  ['pointer', 'uint', 'uint', 'int32'], 'stdcall');
const GetWindowRect = new NativeFunction(
  exp('user32.dll', 'GetWindowRect'), 'bool', ['pointer', 'pointer'], 'stdcall');
const SetWindowPos = new NativeFunction(
  exp('user32.dll', 'SetWindowPos'), 'bool',
  ['pointer', 'pointer', 'int', 'int', 'int', 'int', 'uint'], 'stdcall');
const GetSystemMetrics = new NativeFunction(
  exp('user32.dll', 'GetSystemMetrics'), 'int', ['int'], 'stdcall');
const GetCurrentProcessId = new NativeFunction(
  exp('kernel32.dll', 'GetCurrentProcessId'), 'uint', [], 'stdcall');
const ProcessIdToSessionId = new NativeFunction(
  exp('kernel32.dll', 'ProcessIdToSessionId'), 'bool',
  ['uint', 'pointer'], 'stdcall');
Module.load('wtsapi32.dll');
const WTSQuerySessionInformationW = new NativeFunction(
  exp('wtsapi32.dll', 'WTSQuerySessionInformationW'), 'bool',
  ['pointer', 'uint', 'uint', 'pointer', 'pointer'], 'stdcall');
const WTSFreeMemory = new NativeFunction(
  exp('wtsapi32.dll', 'WTSFreeMemory'), 'void', ['pointer'], 'stdcall');

const qpcValue = Memory.alloc(8);
const qpcFrequencyValue = Memory.alloc(8);
if (!QueryPerformanceFrequency(qpcFrequencyValue)) {
  throw new Error('QueryPerformanceFrequency failed');
}
const qpcFrequency = qpcFrequencyValue.readS64().toNumber();

function qpc() {
  if (!QueryPerformanceCounter(qpcValue)) {
    throw new Error('QueryPerformanceCounter failed');
  }
  return qpcValue.readS64().toNumber();
}

function ticksToUs(ticks) {
  return ticks * 1000000.0 / qpcFrequency;
}

function quantile(values, fraction) {
  if (values.length === 0) return 0;
  const sorted = values.slice().sort((a, b) => a - b);
  const index = Math.min(sorted.length - 1,
    Math.max(0, Math.ceil(sorted.length * fraction) - 1));
  return sorted[index];
}

function summary(values) {
  if (values.length === 0) return {p50: 0, p95: 0, p99: 0, max: 0};
  return {
    p50: quantile(values, 0.50),
    p95: quantile(values, 0.95),
    p99: quantile(values, 0.99),
    max: Math.max.apply(null, values)
  };
}

let staging = ptr(0);
let ring = ptr(0);
let ringBytes = 0;
let slotStride = 0;
let mappingBytes = 0;
let mappingHandle = ptr(0);
let mappingView = ptr(0);
let mappingFile = ptr(0);
let mappingGeneration = 0;
let mappingName = '';
let mappingKind = '';
let mappingPath = '';
let width = 0;
let height = 0;
let format = 0;
let sourcePitch = 0;
let resetCount = 0;
let frameCount = 0;
let warmupCount = 0;
let mismatchCount = 0;
let failedCount = 0;
let lastFrameTick = 0;
let finished = false;
const readbackUs = [];
const readbackSubmitUs = [];
const copyUs = [];
const totalUs = [];
const gapUs = [];
let deviceReadbackCalls = 0;
let externalDeviceReadbackCalls = 0;
let probeReadbackInFlight = false;
let readbackHookInstalled = false;
let consumerReadyObserved = false;
let fullProbeStarted = false;
let leaseBarrierFrames = 0;
let probeArmTick = 0;
let firstCompleteFrameTick = 0;
let probeWindow = ptr(0);
let windowWasVisible = false;
let windowWasIconic = false;
let windowHiddenForProbe = false;
let windowVisibleForProbe = false;
let windowOffscreenForProbe = false;
let windowStateApplied = false;
let windowLeft = 0;
let windowTop = 0;
let windowRight = 0;
let windowBottom = 0;
let swapchain = ptr(0);
let presentTarget = ptr(0);
let presentListener = null;
let presentHookInstalled = false;
let presentCalls = 0;
let firstPresentTick = 0;
let lastPresentTick = 0;
const presentUs = [];
const presentGapUs = [];
let windowConfiguredTick = 0;
let soakLastTick = 0;
let soakFinishedTick = 0;
const soakGapUs = [];
let SetFullBackbufferProbe = null;
let GetFullBackbufferProbeStat = null;
let entryWindow = ptr(0);
let entryTriggerPosted = false;
let entryDownPosted = false;
let entryReleaseObserved = false;
let entryPostTick = 0;
let entryTriggerTick = 0;
let entryAccepted = false;
let reservedGHeld = false;
let currentEntryEvent = null;
const pendingEntryEvents = [];
const entryEvents = [];
let entryWndProc = ptr(0);
let entryCallKeyHit = ptr(0);
let entryFireAction = ptr(0);
let entryCallCharacterHandler = ptr(0);
let entryHooksInstalled = false;
let entryFailure = null;
let entryTextModeAtPost = null;
let entryCharacterWindowOpen = false;
let entryCharacterMessages = 0;
let entryCharacterHandlerCalls = 0;
let entryCharacterHandlerTotal = 0;
let currentEntryCharacterMessage = false;
let inputManager = ptr(0);
let getTextMode = null;
let captureFailure = null;
const clientBase = Process.getModuleByName('acclient.exe').base;

function followRelativeJumps(address) {
  let current = address;
  for (let depth = 0; depth < 8; depth++) {
    if (current.readU8() !== 0xe9) break;
    current = current.add(5 + current.add(1).readS32());
  }
  return current;
}

function keyboardLParam(scanCode, down) {
  let value = 1 | ((scanCode & 0xff) << 16);
  if (!down) value = (value | 0xc0000000) >>> 0;
  return value | 0;
}

function recordEntryFailure(error) {
  if (entryFailure !== null) return;
  entryFailure = String(error);
  failedCount = Math.max(failedCount, 4);
  send({type: 'original_view_capture_entry_rejected', error: entryFailure});
}

function recordCaptureFailure(error) {
  if (captureFailure !== null) return;
  captureFailure = String(error);
  failedCount = Math.max(failedCount, 4);
  send({type: 'original_view_capture_fault', error: captureFailure});
}

function resetMeasuredInterval(entryTick) {
  if (SetFullBackbufferProbe(120000) !== 1) {
    throw new Error('bridge refused reserved-G probe barrier');
  }
  probeArmTick = entryTick;
  firstCompleteFrameTick = 0;
  lastFrameTick = 0;
  frameCount = 0;
  deviceReadbackCalls = 0;
  externalDeviceReadbackCalls = 0;
  readbackUs.length = 0;
  readbackSubmitUs.length = 0;
  copyUs.length = 0;
  totalUs.length = 0;
  gapUs.length = 0;
  presentCalls = 0;
  firstPresentTick = 0;
  lastPresentTick = 0;
  presentUs.length = 0;
  presentGapUs.length = 0;
}

function installEntryTriggerProbe() {
  if (PROBE_ENTRY_TRIGGER !== 'reserved-g' || entryHooksInstalled) return;
  if (probeWindow.isNull()) throw new Error('device focus window is not ready');
  entryWindow = probeWindow;
  const ownerPid = Memory.alloc(4);
  if (GetWindowThreadProcessId(entryWindow, ownerPid) === 0 ||
      ownerPid.readU32() !== GetCurrentProcessId()) {
    throw new Error('device focus window belongs to another process');
  }
  entryWndProc = ptr(GetWindowLongW(entryWindow, -4) >>> 0);
  if (entryWndProc.isNull()) throw new Error('client window procedure is null');
  inputManager = clientBase.add(INPUT_SINGLETON_RVA).readPointer();
  if (inputManager.isNull()) throw new Error('ICIDM input singleton is null');
  getTextMode = new NativeFunction(
    inputManager.readPointer().add(43 * PSZ).readPointer(),
    'bool', ['pointer'], 'thiscall');
  entryCallKeyHit = followRelativeJumps(clientBase.add(CALL_KEY_HIT_RVA));
  entryFireAction = followRelativeJumps(clientBase.add(FIRE_ACTION_RVA));
  entryCallCharacterHandler = followRelativeJumps(
    clientBase.add(CALL_CHARACTER_HANDLER_RVA));

  Interceptor.attach(entryWndProc, {
    onEnter(args) {
      this.entryEvent = null;
      const message = args[1].toUInt32();
      const wParam = args[2].toUInt32();
      const lParam = args[3].toUInt32();
      this.entryCharacterMessage = false;
      if (message === WM_CHAR && entryCharacterWindowOpen &&
          (wParam === 0x67 || wParam === 0x47)) {
        entryCharacterMessages++;
        this.entryCharacterMessage = true;
        currentEntryCharacterMessage = true;
        return;
      }
      const index = pendingEntryEvents.findIndex(event =>
        event.message === message && event.wParam === wParam &&
        (event.lParam >>> 0) === lParam);
      if (index < 0) return;
      const event = pendingEntryEvents.splice(index, 1)[0];
      event.wndProcEntryTick = qpc();
      event.textModeBefore = !!getTextMode(inputManager);
      this.entryEvent = event;
      currentEntryEvent = event;
    },
    onLeave(retval) {
      if (this.entryCharacterMessage) currentEntryCharacterMessage = false;
      if (this.entryEvent === null) return;
      const event = this.entryEvent;
      event.wndProcResult = retval.toInt32();
      entryEvents.push(event);
      if (currentEntryEvent === event) currentEntryEvent = null;
    }
  });

  Interceptor.attach(entryCallKeyHit, {
    onEnter() {
      this.entryEvent = currentEntryEvent;
    },
    onLeave(retval) {
      const event = this.entryEvent;
      if (event === null || event === undefined) return;
      const originalConsumed = (retval.toUInt32() & 0xff) !== 0;
      event.originalConsumed = originalConsumed;
      if (event.keyDown && !originalConsumed && !event.textModeBefore &&
          !entryAccepted && entryFailure === null) {
        try {
          resetMeasuredInterval(event.wndProcEntryTick);
          retval.replace(ptr(1));
          event.returnedConsumed = true;
          event.entryAccepted = true;
          entryTriggerTick = event.wndProcEntryTick;
          entryAccepted = true;
          reservedGHeld = true;
          send({
            type: 'original_view_capture_entry_accepted',
            trigger: PROBE_ENTRY_TRIGGER,
            prewarmFrames: warmupCount
          });
        } catch (e) {
          event.error = String(e);
          recordEntryFailure(event.error);
        }
      } else if (!event.keyDown && reservedGHeld) {
        retval.replace(ptr(1));
        event.returnedConsumed = true;
        event.releaseSuppressed = true;
        reservedGHeld = false;
      } else {
        event.returnedConsumed = originalConsumed;
        if (event.keyDown && entryFailure === null) {
          recordEntryFailure(event.textModeBefore
            ? 'reserved G reached key arbitration while text mode was active'
            : 'reserved G did not receive an explicit not-consumed result');
        }
      }
      if (!event.keyDown) entryReleaseObserved = true;
    }
  });

  Interceptor.attach(entryFireAction, {
    onEnter() {
      if (currentEntryEvent !== null) currentEntryEvent.actionCount++;
    }
  });

  Interceptor.attach(entryCallCharacterHandler, {
    onEnter(args) {
      entryCharacterHandlerTotal++;
      const character = args[0].toUInt32() & 0xffff;
      if (entryCharacterWindowOpen && (character === 0x67 || character === 0x47)) {
        entryCharacterHandlerCalls++;
        if (currentEntryCharacterMessage) {
          recordEntryFailure('reserved G reached the native character handler');
        }
      }
    }
  });
  entryHooksInstalled = true;
}

function postEntryTrigger() {
  if (PROBE_ENTRY_TRIGGER !== 'reserved-g' || entryTriggerPosted) return;
  entryTextModeAtPost = !!getTextMode(inputManager);
  if (entryTextModeAtPost) {
    recordEntryFailure('transport became warm while native text mode was active');
    return;
  }
  const down = {
    label: 'reserved_g_down',
    message: WM_KEYDOWN,
    wParam: VK_G,
    lParam: keyboardLParam(SC_G, true),
    keyDown: true,
    actionCount: 0
  };
  const up = {
    label: 'reserved_g_up',
    message: WM_KEYUP,
    wParam: VK_G,
    lParam: keyboardLParam(SC_G, false),
    keyDown: false,
    actionCount: 0
  };
  pendingEntryEvents.push(down, up);
  if (!PostMessageW(entryWindow, down.message, down.wParam, down.lParam)) {
    pendingEntryEvents.splice(0, pendingEntryEvents.length);
    recordEntryFailure('PostMessageW failed for reserved G down');
    return;
  }
  entryDownPosted = true;
  if (!PostMessageW(entryWindow, up.message, up.wParam, up.lParam)) {
    recordEntryFailure('PostMessageW failed for reserved G up');
    return;
  }
  entryTriggerPosted = true;
  entryPostTick = qpc();
  entryCharacterWindowOpen = true;
  send({
    type: 'original_view_capture_entry_posted',
    trigger: PROBE_ENTRY_TRIGGER,
    prewarmFrames: warmupCount
  });
}

function readSessionState() {
  const sessionIdValue = Memory.alloc(4);
  const sessionIdOk = ProcessIdToSessionId(GetCurrentProcessId(), sessionIdValue);
  const sessionId = sessionIdOk ? sessionIdValue.readU32() : 0xffffffff;
  const bufferValue = Memory.alloc(PSZ);
  const bytesValue = Memory.alloc(4);
  let connectState = -1;
  if (WTSQuerySessionInformationW(ptr(0), sessionId, 8,
      bufferValue, bytesValue)) {
    const buffer = bufferValue.readPointer();
    if (!buffer.isNull() && bytesValue.readU32() >= 4) connectState = buffer.readS32();
    if (!buffer.isNull()) WTSFreeMemory(buffer);
  }
  return {
    sessionId: sessionId,
    remoteSession: GetSystemMetrics(0x1000) !== 0,
    remoteControlled: GetSystemMetrics(0x2001) !== 0,
    wtsConnectState: connectState
  };
}

function restoreProbeWindow(asyncOnly) {
  if (!windowStateApplied || probeWindow.isNull()) return true;
  let restored = true;
  if (windowOffscreenForProbe) {
    const flags = 0x0004 | 0x0010 | 0x0200 | (asyncOnly ? 0x4000 : 0);
    restored = !!SetWindowPos(probeWindow, ptr(0), windowLeft, windowTop,
      windowRight - windowLeft, windowBottom - windowTop, flags) && restored;
  }
  if (!windowWasVisible) {
    restored = (asyncOnly ? !!ShowWindowAsync(probeWindow, 0) :
      (ShowWindow(probeWindow, 0), true)) && restored;
  } else if (windowWasIconic) {
    restored = (asyncOnly ? !!ShowWindowAsync(probeWindow, 6) :
      (ShowWindow(probeWindow, 6), true)) && restored;
  } else {
    restored = (asyncOnly ? !!ShowWindowAsync(probeWindow, 8) :
      (ShowWindow(probeWindow, 8), true)) && restored;
  }
  windowHiddenForProbe = false;
  windowVisibleForProbe = false;
  windowOffscreenForProbe = false;
  windowStateApplied = false;
  return restored;
}

function configureProbeWindow(dev) {
  if (!probeWindow.isNull()) return;
  const creation = Memory.alloc(16);
  const creationHr = vfn(dev, DEV_GETCREATIONPARAMETERS, 'int',
    ['pointer', 'pointer'])(dev, creation);
  if (creationHr !== 0) {
    throw new Error('GetCreationParameters failed: ' + creationHr);
  }
  probeWindow = creation.add(8).readPointer();
  if (probeWindow.isNull()) throw new Error('device focus window is null');
  windowWasVisible = IsWindowVisible(probeWindow);
  windowWasIconic = IsIconic(probeWindow);
  const rect = Memory.alloc(16);
  if (!GetWindowRect(probeWindow, rect)) throw new Error('GetWindowRect failed');
  windowLeft = rect.readS32();
  windowTop = rect.add(4).readS32();
  windowRight = rect.add(8).readS32();
  windowBottom = rect.add(12).readS32();
  windowStateApplied = true;
  windowConfiguredTick = qpc();

  if (windowWasIconic) ShowWindow(probeWindow, 9);
  if (PROBE_WINDOW_MODE === 'hidden') {
    ShowWindow(probeWindow, 0);
    windowHiddenForProbe = !IsWindowVisible(probeWindow);
    if (!windowHiddenForProbe) throw new Error('client window did not hide');
  } else if (PROBE_WINDOW_MODE === 'visible') {
    ShowWindow(probeWindow, 8);
    windowVisibleForProbe = IsWindowVisible(probeWindow);
    if (!windowVisibleForProbe) throw new Error('client window did not become visible');
  } else if (PROBE_WINDOW_MODE === 'offscreen') {
    const flags = 0x0001 | 0x0004 | 0x0010 | 0x0200;
    if (!SetWindowPos(probeWindow, ptr(0), -32000, -32000, 0, 0, flags)) {
      throw new Error('failed to position client window offscreen');
    }
    // Arm restoration as soon as the position changes. A later visibility
    // failure must still return the client to its saved rectangle.
    windowOffscreenForProbe = true;
    ShowWindow(probeWindow, 8);
    windowVisibleForProbe = IsWindowVisible(probeWindow);
    if (!windowVisibleForProbe) {
      throw new Error('client window did not remain visible offscreen');
    }
  } else {
    throw new Error('unsupported probe window mode ' + PROBE_WINDOW_MODE);
  }
}

function windowSoakPending() {
  if (PROBE_WINDOW_SOAK_MS <= 0 || soakFinishedTick !== 0) return false;
  const now = qpc();
  if (soakLastTick !== 0) soakGapUs.push(ticksToUs(now - soakLastTick));
  soakLastTick = now;
  if (ticksToUs(now - windowConfiguredTick) < PROBE_WINDOW_SOAK_MS * 1000.0) {
    return true;
  }
  soakFinishedTick = now;
  send({
    type: 'original_view_capture_window_soak_complete',
    requestedMs: PROBE_WINDOW_SOAK_MS,
    elapsedMs: ticksToUs(soakFinishedTick - windowConfiguredTick) / 1000.0,
    endSceneSamples: soakGapUs.length + 1,
    endSceneGapUs: summary(soakGapUs),
    endSceneRate: soakGapUs.length > 0
      ? 1000000.0 / (soakGapUs.reduce((a, b) => a + b, 0) / soakGapUs.length)
      : 0
  });
  return false;
}

function teardownPresentProbe() {
  if (presentListener !== null) {
    presentListener.detach();
    presentListener = null;
  }
  release(swapchain);
  swapchain = ptr(0);
  presentHookInstalled = false;
}

function recordPresentStart() {
  const now = qpc();
  if (firstPresentTick === 0) firstPresentTick = now;
  if (lastPresentTick !== 0) presentGapUs.push(ticksToUs(now - lastPresentTick));
  lastPresentTick = now;
  presentCalls++;
  return now;
}

function installPresentProbe(dev) {
  if (presentHookInstalled) return;
  const ppSwapchain = Memory.alloc(PSZ);
  const hr = vfn(dev, DEV_GETSWAPCHAIN, 'int',
    ['pointer', 'uint', 'pointer'])(dev, 0, ppSwapchain);
  if (hr !== 0) throw new Error('GetSwapChain failed: ' + hr);
  swapchain = ppSwapchain.readPointer();
  if (swapchain.isNull()) throw new Error('GetSwapChain returned null');
  presentTarget = vslot(swapchain, 3);
  if (PROBE_PRESENT_MODE === 'normal') {
    presentListener = Interceptor.attach(presentTarget, {
      onEnter(args) {
        this.tracked = fullProbeStarted && !finished && args[0].equals(swapchain);
        if (this.tracked) this.started = recordPresentStart();
      },
      onLeave() {
        if (this.tracked) presentUs.push(ticksToUs(qpc() - this.started));
      }
    });
  } else {
    throw new Error('unsupported probe present mode ' + PROBE_PRESENT_MODE);
  }
  presentHookInstalled = true;
}

function closeMapping() {
  if (!mappingView.isNull()) {
    UnmapViewOfFile(mappingView);
    mappingView = ptr(0);
  }
  if (!mappingHandle.isNull()) {
    CloseHandle(mappingHandle);
    mappingHandle = ptr(0);
  }
  if (!mappingFile.isNull()) {
    CloseHandle(mappingFile);
    mappingFile = ptr(0);
  }
  ring = ptr(0);
}

function createMapping(w, h, fmt) {
  closeMapping();
  mappingGeneration++;
  slotStride = SLOT_HEADER_BYTES + ringBytes;
  mappingBytes = HEADER_BYTES + SLOT_COUNT * slotStride;
  const securityDescriptor = Memory.alloc(SECURITY_DESCRIPTOR_MIN_LENGTH);
  if (!InitializeSecurityDescriptor(
      securityDescriptor, SECURITY_DESCRIPTOR_REVISION)) {
    throw new Error('InitializeSecurityDescriptor failed: ' + GetLastError());
  }
  if (!SetSecurityDescriptorDacl(securityDescriptor, 1, ptr(0), 0)) {
    throw new Error('SetSecurityDescriptorDacl failed: ' + GetLastError());
  }
  const securityAttributes = Memory.alloc(12);
  securityAttributes.writeU32(12);
  securityAttributes.add(4).writePointer(securityDescriptor);
  securityAttributes.add(8).writeU32(0);
  mappingName = 'Global\\Mattekar.OriginalViewProbe.' + Process.id + '.' +
    mappingGeneration;
  const nameValue = Memory.allocUtf16String(mappingName);
  const openResult = OpenFileMappingW(FILE_MAP_ALL_ACCESS, 0, nameValue);
  mappingHandle = openResult.value;
  mappingKind = 'global_consumer_owned';
  if (mappingHandle.isNull()) {
    const profileBuffer = Memory.alloc(2048);
    const profileLength = GetEnvironmentVariableW(
      Memory.allocUtf16String('USERPROFILE'), profileBuffer, 1024);
    if (profileLength > 0 && profileLength < 1024) {
      mappingPath = profileBuffer.readUtf16String(profileLength) +
        '\\AppData\\LocalLow\\Mattekar\\OriginalViewProbe.' + Process.id +
        '.' + mappingGeneration + '.bin';
      const fileResult = CreateFileW(Memory.allocUtf16String(mappingPath),
        GENERIC_READ_WRITE, FILE_SHARE_READ_WRITE, ptr(0), OPEN_EXISTING,
        0, ptr(0));
      mappingFile = fileResult.value;
      if (!mappingFile.equals(ptr(-1))) {
        const fileMappingResult = CreateFileMappingW(mappingFile, securityAttributes,
          PAGE_READWRITE, 0, mappingBytes, ptr(0));
        mappingHandle = fileMappingResult.value;
        mappingKind = 'consumer_owned_file';
      } else {
        mappingFile = ptr(0);
      }
    }
    if (mappingHandle.isNull()) {
      const createResult = CreateFileMappingW(ptr(-1), securityAttributes,
        PAGE_READWRITE, 0, mappingBytes, ptr(0));
      mappingHandle = createResult.value;
      mappingKind = 'private_producer_only';
      if (mappingHandle.isNull()) {
        throw new Error('CreateFileMappingW failed: ' + createResult.lastError);
      }
    }
  }
  mappingView = MapViewOfFile(mappingHandle, FILE_MAP_ALL_ACCESS, 0, 0, mappingBytes);
  if (mappingView.isNull()) {
    closeMapping();
    throw new Error('MapViewOfFile failed');
  }
  mappingView.writeByteArray(new Uint8Array(HEADER_BYTES));
  mappingView.add(8).writeU32(HEADER_BYTES);
  mappingView.add(12).writeU32(SLOT_COUNT);
  mappingView.add(16).writeU32(w);
  mappingView.add(20).writeU32(h);
  mappingView.add(24).writeU32(w * 4);
  mappingView.add(28).writeU32(fmt);
  mappingView.add(32).writeU32(ringBytes);
  mappingView.add(36).writeU32(mappingBytes);
  mappingView.add(40).writeDouble(qpcFrequency);
  mappingView.add(48).writeU32(Process.id);
  mappingView.add(52).writeU32(mappingGeneration);
  // Publish the validity fields last. The independent consumer uses magic as
  // its acquire gate, so exposing it before the rest of the header is complete
  // lets another process latch zero dimensions or slot count.
  mappingView.add(4).writeU32(1);
  mappingView.writeU32(PROBE_MAGIC);
  ring = mappingView.add(HEADER_BYTES);
  send({
    type: 'original_view_mapping_ready',
    kind: mappingKind,
    name: mappingName,
    path: mappingPath,
    bytes: mappingBytes,
    headerBytes: HEADER_BYTES,
    slotHeaderBytes: SLOT_HEADER_BYTES,
    slotStride: slotStride,
    slotCount: SLOT_COUNT,
    slotBytes: ringBytes,
    width: w,
    height: h,
    tightPitch: w * 4,
    format: fmt,
    qpcFrequency: qpcFrequency,
    generation: mappingGeneration
  });
}

function recreate(dev, w, h, fmt) {
  release(staging);
  staging = ptr(0);
  ring = ptr(0);
  ringBytes = w * h * 4;
  if (ringBytes <= 0 || ringBytes > 256 * 1024 * 1024) {
    throw new Error('refusing invalid frame byte count ' + ringBytes);
  }
  const pp = Memory.alloc(PSZ);
  const hr = vfn(dev, DEV_CREATEOFFSCREEN, 'int',
    ['pointer', 'uint', 'uint', 'uint', 'uint', 'pointer', 'pointer'])(
      dev, w, h, fmt, D3DPOOL_SYSTEMMEM, pp, ptr(0));
  if (hr !== 0) throw new Error('CreateOffscreenPlainSurface failed: ' + hr);
  staging = pp.readPointer();
  width = w;
  height = h;
  format = fmt;
  createMapping(w, h, fmt);
  resetCount++;
}

function finish() {
  if (finished) return;
  finished = true;
  entryCharacterWindowOpen = false;
  release(staging);
  staging = ptr(0);
  const elapsedUs = totalUs.reduce((a, b) => a + b, 0);
  const copiedBytes = frameCount * ringBytes;
  const bridgeProbe = GetFullBackbufferProbeStat === null ? null : {
    suspendedPasses: GetFullBackbufferProbeStat(0),
    overlayRedirects: GetFullBackbufferProbeStat(1),
    overlayReadbacks: GetFullBackbufferProbeStat(2),
    overlayBlitBacks: GetFullBackbufferProbeStat(3)
  };
  const wasHiddenDuringProbe = windowHiddenForProbe;
  const wasVisibleDuringProbe = windowVisibleForProbe;
  const wasOffscreenDuringProbe = windowOffscreenForProbe;
  if (SetFullBackbufferProbe !== null) SetFullBackbufferProbe(0);
  fullProbeStarted = false;
  teardownPresentProbe();
  restoreProbeWindow();
  const reservedEntry = PROBE_ENTRY_TRIGGER === 'reserved-g';
  const expectedReadbacks = reservedEntry ? TARGET_FRAMES :
    WARMUP_FRAMES + TARGET_FRAMES;
  const entryDown = entryEvents.find(event => event.label === 'reserved_g_down');
  const entryUp = entryEvents.find(event => event.label === 'reserved_g_up');
  const entryOk = !reservedEntry || (entryTriggerPosted && entryAccepted &&
    entryDown !== undefined && entryDown.originalConsumed === false &&
    entryDown.returnedConsumed === true && entryDown.actionCount === 0 &&
    entryDown.textModeBefore === false && entryTextModeAtPost === false &&
    entryUp !== undefined && entryUp.releaseSuppressed === true &&
    entryUp.returnedConsumed === true && entryUp.actionCount === 0 &&
    entryReleaseObserved && pendingEntryEvents.length === 0 &&
    !reservedGHeld && entryFailure === null &&
    entryCharacterMessages <= 1 && entryCharacterHandlerCalls === 0);
  send({
    type: 'original_view_capture_result',
    ok: failedCount === 0 && mismatchCount === 0 &&
      frameCount === TARGET_FRAMES && deviceReadbackCalls === expectedReadbacks &&
      externalDeviceReadbackCalls === 0 &&
      bridgeProbe !== null && bridgeProbe.suspendedPasses === expectedReadbacks &&
      bridgeProbe.overlayRedirects === 0 &&
      bridgeProbe.overlayReadbacks === 0 && bridgeProbe.overlayBlitBacks === 0 &&
      entryOk,
    frames: frameCount,
    targetFrames: TARGET_FRAMES,
    warmupFrames: warmupCount,
    failures: failedCount,
    byteMismatches: mismatchCount,
    width: width,
    height: height,
    format: format,
    sourcePitch: sourcePitch,
    tightPitch: width * 4,
    slotCount: SLOT_COUNT,
    ringBytes: ringBytes * SLOT_COUNT,
    mappingKind: mappingKind,
    mappingName: mappingName,
    mappingPath: mappingPath,
    mappingBytes: mappingBytes,
    surfaceRecreates: resetCount,
    expectedDeviceReadbacks: expectedReadbacks,
    deviceReadbackCalls: deviceReadbackCalls,
    externalDeviceReadbackCalls: externalDeviceReadbackCalls,
    bridgeOverlayProbe: bridgeProbe,
    clientWindowWasVisible: windowWasVisible,
    clientWindowWasIconic: windowWasIconic,
    clientWindowHiddenDuringProbe: wasHiddenDuringProbe,
    clientWindowVisibleDuringProbe: wasVisibleDuringProbe,
    clientWindowOffscreenDuringProbe: wasOffscreenDuringProbe,
    windowMode: PROBE_WINDOW_MODE,
    presentMode: PROBE_PRESENT_MODE,
    windowSoakMs: PROBE_WINDOW_SOAK_MS,
    clientActiveAppDuringProbe: clientBase.add(CLIENT_ACTIVE_APP_RVA).readU8(),
    frameSleepGateByte: clientBase.add(FRAME_SLEEP_GATE_RVA).readU8(),
    swapchainPresentTarget: presentTarget.toString(),
    swapchainPresentCalls: presentCalls,
    swapchainPresentUs: summary(presentUs),
    swapchainPresentGapUs: summary(presentGapUs),
    swapchainPresentRate: firstPresentTick !== 0 && lastPresentTick > firstPresentTick
      ? (presentCalls - 1) * qpcFrequency / (lastPresentTick - firstPresentTick)
      : 0,
    consumerReadyObserved: consumerReadyObserved,
    entry: {
      trigger: PROBE_ENTRY_TRIGGER,
      posted: entryTriggerPosted,
      accepted: entryAccepted,
      failure: entryFailure,
      prewarmFrames: warmupCount,
      pendingEvents: pendingEntryEvents.length,
      textModeAtPost: entryTextModeAtPost,
      textModeBefore: entryDown === undefined ? null : entryDown.textModeBefore,
      originalConsumed: entryDown === undefined ? null : entryDown.originalConsumed,
      returnedConsumed: entryDown === undefined ? null : entryDown.returnedConsumed,
      actionCount: entryDown === undefined ? null : entryDown.actionCount,
      releaseSuppressed: entryUp === undefined ? null : !!entryUp.releaseSuppressed,
      releaseObserved: entryReleaseObserved,
      releaseActionCount: entryUp === undefined ? null : entryUp.actionCount,
      characterMessages: entryCharacterMessages,
      characterHandlerCalls: entryCharacterHandlerCalls,
      characterHandlerTotal: entryCharacterHandlerTotal,
      gToFirstCompleteFrameUs:
        entryTriggerTick !== 0 && firstCompleteFrameTick !== 0
          ? ticksToUs(firstCompleteFrameTick - entryTriggerTick)
          : 0
    },
    session: readSessionState(),
    captureFailure: captureFailure,
    windowSoak: {
      requestedMs: PROBE_WINDOW_SOAK_MS,
      elapsedMs: soakFinishedTick !== 0
        ? ticksToUs(soakFinishedTick - windowConfiguredTick) / 1000.0
        : 0,
      endSceneSamples: soakGapUs.length + (windowConfiguredTick !== 0 ? 1 : 0),
      endSceneGapUs: summary(soakGapUs),
      endSceneRate: soakGapUs.length > 0
        ? 1000000.0 / (soakGapUs.reduce((a, b) => a + b, 0) / soakGapUs.length)
        : 0
    },
    armToFirstCompleteFrameUs: probeArmTick !== 0 && firstCompleteFrameTick !== 0
      ? ticksToUs(firstCompleteFrameTick - probeArmTick)
      : 0,
    readbackSubmitUs: summary(readbackSubmitUs),
    readbackUs: summary(readbackUs),
    copyUs: summary(copyUs),
    totalUs: summary(totalUs),
    producerGapUs: summary(gapUs),
    effectiveCopyMiBPerSecond: elapsedUs > 0
      ? (copiedBytes / (1024.0 * 1024.0)) / (elapsedUs / 1000000.0)
      : 0,
    note: 'P0 producer-side probe; cross-process frame age is measured separately.'
  });
}

function capture(dev) {
  configureProbeWindow(dev);
  installEntryTriggerProbe();
  if (PROBE_PRESENT_MODE !== 'none') installPresentProbe(dev);
  if (windowSoakPending()) return;
  if (failedCount > 3) {
    finish();
    return;
  }
  if (PROBE_ENTRY_TRIGGER === 'reserved-g' && entryTriggerPosted &&
      !entryAccepted && entryPostTick !== 0 &&
      ticksToUs(qpc() - entryPostTick) > ENTRY_TARGET_MS * 1000.0) {
    recordEntryFailure('reserved G did not reach native arbitration in time');
    finish();
    return;
  }
  if (!readbackHookInstalled) {
    Interceptor.attach(vslot(dev, DEV_GETRTDATA), {
      onEnter() {
        if (fullProbeStarted && !finished && !probeReadbackInFlight) {
          externalDeviceReadbackCalls++;
        }
      }
    });
    readbackHookInstalled = true;
  }
  const frameStart = qpc();
  if (lastFrameTick !== 0 && warmupCount >= WARMUP_FRAMES) {
    gapUs.push(ticksToUs(frameStart - lastFrameTick));
  }
  lastFrameTick = frameStart;

  const ppBackbuffer = Memory.alloc(PSZ);
  let backbuffer = ptr(0);
  let locked = false;
  try {
    let hr = vfn(dev, DEV_GETBACKBUFFER, 'int',
      ['pointer', 'uint', 'uint', 'uint', 'pointer'])(dev, 0, 0, 0, ppBackbuffer);
    if (hr !== 0) throw new Error('GetBackBuffer failed: ' + hr);
    backbuffer = ppBackbuffer.readPointer();

    const desc = Memory.alloc(32);
    hr = vfn(backbuffer, S_GETDESC, 'int', ['pointer', 'pointer'])(backbuffer, desc);
    if (hr !== 0) throw new Error('GetDesc failed: ' + hr);
    const fmt = desc.readU32();
    const w = desc.add(24).readU32();
    const h = desc.add(28).readU32();
    if (staging.isNull() || w !== width || h !== height || fmt !== format) {
      recreate(dev, w, h, fmt);
    }
    if (mappingView.add(CONSUMER_READY_OFFSET).readU32() !== 1) return;
    if (!consumerReadyObserved) {
      // Probe setup may need several render frames for the independent process
      // to map and validate the resource. Reset the bounded bridge counters and
      // entry clock once that one-time setup barrier clears; production keeps
      // its mapping and consumer warm before a mode toggle.
      if (SetFullBackbufferProbe(120000) !== 1) {
        throw new Error('bridge refused consumer-ready probe barrier');
      }
      consumerReadyObserved = true;
      probeArmTick = qpc();
      lastFrameTick = 0;
      presentCalls = 0;
      firstPresentTick = 0;
      lastPresentTick = 0;
      presentUs.length = 0;
      presentGapUs.length = 0;
      send({type: 'original_view_capture_consumer_ready'});
      return;
    }

    const readStart = qpc();
    deviceReadbackCalls++;
    probeReadbackInFlight = true;
    try {
      hr = vfn(dev, DEV_GETRTDATA, 'int', ['pointer', 'pointer', 'pointer'])(
        dev, backbuffer, staging);
    } finally {
      probeReadbackInFlight = false;
    }
    if (hr !== 0) throw new Error('GetRenderTargetData failed: ' + hr);
    const readSubmitEnd = qpc();

    const lockedRect = Memory.alloc(8);
    hr = vfn(staging, S_LOCKRECT, 'int',
      ['pointer', 'pointer', 'pointer', 'uint'])(
        staging, lockedRect, ptr(0), D3DLOCK_READONLY);
    if (hr !== 0) throw new Error('LockRect failed: ' + hr);
    locked = true;
    const readEnd = qpc();
    const pitch = lockedRect.readInt();
    const bits = lockedRect.add(4).readPointer();
    const tightPitch = width * 4;
    if (pitch < tightPitch) throw new Error('source pitch smaller than tight pitch');
    sourcePitch = pitch;
    const publishing = warmupCount >= WARMUP_FRAMES &&
      (PROBE_ENTRY_TRIGGER !== 'reserved-g' || entryAccepted);
    const frameSequence = publishing ? frameCount + 1 : 0;
    const slot = publishing ? (frameSequence - 1) % SLOT_COUNT : 0;
    const slotBase = ring.add(slot * slotStride);
    const destination = slotBase.add(SLOT_HEADER_BYTES);
    if (publishing) {
      InterlockedExchange(slotBase, frameSequence * 2 - 1);
    }
    const copyStart = qpc();
    let exact = true;
    for (let y = 0; y < height; y++) {
      const sourceRow = bits.add(y * pitch);
      const destinationRow = destination.add(y * tightPitch);
      Memory.copy(destinationRow, sourceRow, tightPitch);
      if (memcmp(destinationRow, sourceRow, tightPitch) !== 0) exact = false;
    }
    const copyEnd = qpc();
    if (firstCompleteFrameTick === 0 &&
        (PROBE_ENTRY_TRIGGER !== 'reserved-g' || publishing)) {
      firstCompleteFrameTick = copyEnd;
      send({
        type: 'original_view_capture_first_frame',
        armToFirstCompleteFrameMs:
          ticksToUs(firstCompleteFrameTick - probeArmTick) / 1000.0,
        firstReadbackMs: ticksToUs(readEnd - readStart) / 1000.0,
        firstCopyMs: ticksToUs(copyEnd - copyStart) / 1000.0,
        firstTotalMs: ticksToUs(copyEnd - frameStart) / 1000.0,
        clientWindowWasIconic: windowWasIconic,
        clientActiveApp: clientBase.add(CLIENT_ACTIVE_APP_RVA).readU8(),
        frameSleepGateByte: clientBase.add(FRAME_SLEEP_GATE_RVA).readU8()
      });
    }
    if (!exact) mismatchCount++;

    if (publishing) {
      slotBase.add(4).writeU32(frameSequence);
      slotBase.add(8).writeDouble(copyEnd);
      InterlockedExchange(slotBase, frameSequence * 2);
      mappingView.add(60).writeU32(slot);
      mappingView.add(64).writeDouble(copyEnd);
      mappingView.add(72).writeU32(frameSequence);
      InterlockedExchange(mappingView.add(56), frameSequence);
    }

    if (warmupCount < WARMUP_FRAMES) {
      warmupCount++;
      if (warmupCount === WARMUP_FRAMES) {
        if (PROBE_ENTRY_TRIGGER === 'reserved-g' &&
            (failedCount !== 0 || mismatchCount !== 0)) {
          failedCount = Math.max(failedCount, 4);
          send({
            type: 'original_view_capture_error',
            error: 'transport prewarm did not complete cleanly'
          });
        } else {
          postEntryTrigger();
        }
      }
    } else if (!publishing) {
      // The transport is warm. Reserved-G mode waits for the posted message to
      // reach the native explicit-consumption boundary before publishing or
      // adding any readback to the measured interval.
    } else {
      readbackSubmitUs.push(ticksToUs(readSubmitEnd - readStart));
      readbackUs.push(ticksToUs(readEnd - readStart));
      copyUs.push(ticksToUs(copyEnd - copyStart));
      totalUs.push(ticksToUs(copyEnd - frameStart));
      frameCount++;
      if (frameCount % 30 === 0) {
        send({
          type: 'original_view_capture_progress',
          frames: frameCount,
          elapsedFromArmMs: ticksToUs(copyEnd - probeArmTick) / 1000.0
        });
      }
    }
  } catch (e) {
    failedCount++;
    send({type: 'original_view_capture_error', error: String(e)});
  } finally {
    if (locked && !staging.isNull()) {
      vfn(staging, S_UNLOCKRECT, 'int', ['pointer'])(staging);
    }
    release(backbuffer);
  }
  if (frameCount >= TARGET_FRAMES || failedCount > 3) finish();
}

// EndScene resolution is shared with every live probe. Never hardcode a d3d9
// address; system updates move it.
// #include _endscene.js

// Publish cleanup before any lease-arming setup. If a later top-level operation
// fails, the driver can still release a bridge lease that was already acquired.
rpc.exports = {
  closemapping() {
    if (SetFullBackbufferProbe !== null) SetFullBackbufferProbe(0);
    fullProbeStarted = false;
    teardownPresentProbe();
    if (entryDownPosted && !entryReleaseObserved && !entryWindow.isNull()) {
      PostMessageW(entryWindow, WM_KEYUP, VK_G, keyboardLParam(SC_G, false));
    }
    if (!restoreProbeWindow(true)) {
      throw new Error('failed to queue probe window restoration');
    }
    closeMapping();
    return true;
  }
};

try {
  const bridgeModule = Process.getModuleByName('acbridge.dll');
  SetFullBackbufferProbe = new NativeFunction(
    bridgeModule.getExportByName('AcBridge_SetFullBackbufferProbe'),
    'uint', ['uint'], 'stdcall');
  GetFullBackbufferProbeStat = new NativeFunction(
    bridgeModule.getExportByName('AcBridge_GetFullBackbufferProbeStat'),
    'uint', ['uint'], 'stdcall');
  if (SetFullBackbufferProbe(120000) !== 1) {
    throw new Error('bridge refused full-backbuffer probe lease');
  }
  fullProbeStarted = true;
  const endScene = resolveEndScene();
  Interceptor.attach(endScene, {
    onEnter(args) {
      if (finished) return;
      // The initial lease can begin while Decal already has one overlay pass in
      // flight. The first callback may be nested inside that old pass; its tail
      // can still read back after this callback returns. The second callback is
      // nested inside a pass that observed the lease before it began, so renew
      // and reset counters there, then capture from the following frame.
      if (leaseBarrierFrames < 2) {
        leaseBarrierFrames++;
        if (leaseBarrierFrames < 2) return;
        if (SetFullBackbufferProbe(120000) !== 1) {
          failedCount++;
          send({type: 'original_view_capture_error',
            error: 'bridge refused render-thread probe barrier'});
          finish();
          return;
        }
        probeArmTick = qpc();
        send({type: 'original_view_capture_armed'});
        return;
      }
      try {
        capture(args[0]);
      } catch (e) {
        recordCaptureFailure(e);
        finish();
      }
    }
  });
  send({
    type: 'original_view_capture_ready',
    endScene: endScene.toString(),
    rva: endSceneRva(endScene),
    targetFrames: TARGET_FRAMES,
    warmupFrames: WARMUP_FRAMES,
    windowMode: PROBE_WINDOW_MODE,
    presentMode: PROBE_PRESENT_MODE,
    windowSoakMs: PROBE_WINDOW_SOAK_MS,
    entryTrigger: PROBE_ENTRY_TRIGGER,
    session: readSessionState(),
    clientActiveApp: clientBase.add(CLIENT_ACTIVE_APP_RVA).readU8(),
    frameSleepGateByte: clientBase.add(FRAME_SLEEP_GATE_RVA).readU8()
  });
} catch (e) {
  failedCount++;
  send({type: 'original_view_capture_error', error: String(e)});
  finish();
}
