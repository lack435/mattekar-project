// original_view_reset_probe.js -- ADR 0022 P0 device-Reset recovery probe.
//
// Repeats the retail deferred-logoff and character-entry lifecycle. Those are
// client-owned transitions which Reset the D3D9 device without calling Reset
// from inside an active scene. Every Reset must return successfully, and the
// first following EndScene must support a complete backbuffer readback. The
// final transition returns the selected character to the world.
'use strict';

const IMAGE_BASE = Process.getModuleByName('acclient.exe').base;
const PSZ = Process.pointerSize;
const PLAYER_SYSTEM_RVA = 0x47119c;
const PLAYER_OBJECT_RVA = 0x444d68;
const LOGOFF_CHARACTER_RVA = 0x1642c0;
const PS_LOGGING_OFF_OFFSET = 0x220;
const DEV_RESET = 16;
const DEV_GET_BACKBUFFER = 18;
const DEV_GET_RENDER_TARGET_DATA = 32;
const DEV_CREATE_OFFSCREEN = 36;
const SURFACE_RELEASE = 2;
const SURFACE_GET_DESC = 12;
const D3DPOOL_SYSTEMMEM = 2;
const TARGET_CYCLES = 3;
const IN_WORLD_SETTLE_MS = 500;
const PRE_WORLD_SETTLE_MS = 500;
// Deferred logout duration is server-authored and can exceed 15 seconds even in
// noncombat. Keep every phase bounded, but allow the retail transition to reach
// the character list before declaring the Reset lifecycle unhealthy.
const STATE_TIMEOUT_MS = 25000;
const OVERALL_TIMEOUT_MS = 80000;
const WM_MOUSEMOVE = 0x0200;
const WM_LBUTTONDOWN = 0x0201;
const WM_LBUTTONUP = 0x0202;
const WM_LBUTTONDBLCLK = 0x0203;
const MK_LBUTTON = 1;

function exp(moduleName, exportName) {
  return Process.getModuleByName(moduleName).getExportByName(exportName);
}

function vslot(object, index) {
  return object.readPointer().add(index * PSZ).readPointer();
}

function vfn(object, index, returnType, argumentTypes) {
  return new NativeFunction(vslot(object, index), returnType,
    ['pointer'].concat(argumentTypes), 'stdcall');
}

function release(object) {
  if (object !== null && !object.isNull()) {
    vfn(object, SURFACE_RELEASE, 'uint', [])(object);
  }
}

function quantile(values, fraction) {
  if (values.length === 0) return 0;
  const sorted = values.slice().sort((a, b) => a - b);
  return sorted[Math.min(sorted.length - 1,
    Math.max(0, Math.ceil(sorted.length * fraction) - 1))];
}

function summary(values) {
  return {
    count: values.length,
    p50: quantile(values, 0.50),
    p95: quantile(values, 0.95),
    p99: quantile(values, 0.99),
    max: values.length === 0 ? 0 : Math.max.apply(null, values)
  };
}

const FindWindowW = new NativeFunction(
  exp('user32.dll', 'FindWindowW'), 'pointer', ['pointer', 'pointer'], 'stdcall');
const PostMessageW = new NativeFunction(
  exp('user32.dll', 'PostMessageW'), 'bool',
  ['pointer', 'uint', 'uint', 'int32'], 'stdcall');
const QueryPerformanceCounter = new NativeFunction(
  exp('kernel32.dll', 'QueryPerformanceCounter'), 'bool', ['pointer'], 'stdcall');
const QueryPerformanceFrequency = new NativeFunction(
  exp('kernel32.dll', 'QueryPerformanceFrequency'), 'bool', ['pointer'], 'stdcall');
const logOffCharacter = new NativeFunction(
  IMAGE_BASE.add(LOGOFF_CHARACTER_RVA), 'void', ['pointer', 'int'], 'thiscall');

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

function ticksToMs(ticks) {
  return ticks * 1000.0 / qpcFrequency;
}

function pointLParam(x, y) {
  return ((x & 0xffff) | ((y & 0xffff) << 16)) | 0;
}

const hwnd = FindWindowW(Memory.allocUtf16String('Turbine Device Class'), ptr(0));
if (hwnd.isNull()) throw new Error('client render window not found');

function postCharacterDoubleClick() {
  const packed = pointLParam(341, 385);
  const posted = [
    PostMessageW(hwnd, WM_MOUSEMOVE, 0, packed),
    PostMessageW(hwnd, WM_LBUTTONDOWN, MK_LBUTTON, packed),
    PostMessageW(hwnd, WM_LBUTTONUP, 0, packed),
    PostMessageW(hwnd, WM_LBUTTONDBLCLK, MK_LBUTTON, packed),
    PostMessageW(hwnd, WM_LBUTTONUP, 0, packed)
  ];
  if (!posted.every(Boolean)) throw new Error('character double-click post failed');
}

function playerObject() {
  return IMAGE_BASE.add(PLAYER_OBJECT_RVA).readPointer();
}

function recoveredResetFor(currentState) {
  if (resets.length <= resetsAtStateStart) return null;
  const entry = resets[resets.length - 1];
  return entry.state === currentState && entry.recovery !== null ? entry : null;
}

function requestDeferredLogoff() {
  const playerSystem = IMAGE_BASE.add(PLAYER_SYSTEM_RVA).readPointer();
  if (playerSystem.isNull()) throw new Error('CPlayerSystem is null');
  if (playerSystem.add(PS_LOGGING_OFF_OFFSET).readU8() !== 0) {
    throw new Error('client already has a deferred logoff pending');
  }
  logOffCharacter(playerSystem, 0);
}

function readback(device) {
  let source = null;
  let staging = null;
  const sourceOut = Memory.alloc(PSZ);
  const stagingOut = Memory.alloc(PSZ);
  const desc = Memory.alloc(32);
  const started = qpc();
  let getBackbufferHr = -1;
  let createHr = -1;
  let readbackHr = -1;
  let width = 0;
  let height = 0;
  let format = 0;
  try {
    getBackbufferHr = vfn(device, DEV_GET_BACKBUFFER, 'int32',
      ['uint', 'uint', 'uint', 'pointer'])(device, 0, 0, 0, sourceOut);
    if (getBackbufferHr < 0) return {getBackbufferHr: getBackbufferHr};
    source = sourceOut.readPointer();
    const descHr = vfn(source, SURFACE_GET_DESC, 'int32', ['pointer'])(source, desc);
    if (descHr < 0) return {getBackbufferHr: getBackbufferHr, descHr: descHr};
    format = desc.readU32();
    width = desc.add(24).readU32();
    height = desc.add(28).readU32();
    createHr = vfn(device, DEV_CREATE_OFFSCREEN, 'int32',
      ['uint', 'uint', 'uint', 'uint', 'pointer', 'pointer'])(
        device, width, height, format, D3DPOOL_SYSTEMMEM, stagingOut, ptr(0));
    if (createHr < 0) {
      return {getBackbufferHr: getBackbufferHr, createHr: createHr,
        width: width, height: height, format: format};
    }
    staging = stagingOut.readPointer();
    readbackHr = vfn(device, DEV_GET_RENDER_TARGET_DATA, 'int32',
      ['pointer', 'pointer'])(device, source, staging);
    return {
      getBackbufferHr: getBackbufferHr,
      createHr: createHr,
      readbackHr: readbackHr,
      width: width,
      height: height,
      format: format,
      durationMs: ticksToMs(qpc() - started)
    };
  } finally {
    release(staging);
    release(source);
  }
}

// #include _endscene.js

const endScene = resolveEndScene();
let resetAddress = null;
let installed = false;
let state = 'in_world_settle';
let stateStarted = Date.now();
let cycle = 0;
let finished = false;
let pendingRecovery = null;
let resetsAtStateStart = 0;
let lastFrameQpc = 0;
let cleanupRequested = false;
let cleanupEntryPosted = false;
let cleanupStarted = 0;
let cleanupResolve = null;
let cleanupReject = null;
const frameGapsMs = [];
const resets = [];
const CLEANUP_RECOVERY_TIMEOUT_MS = 30000;

function transition(next) {
  state = next;
  stateStarted = Date.now();
  resetsAtStateStart = resets.length;
}

function finish(ok, error) {
  if (finished) return;
  finished = true;
  const resetDurations = resets.map(entry => entry.durationMs);
  const recoveries = resets.filter(entry => entry.recovery !== null)
    .map(entry => entry.recovery.elapsedMs);
  const readbacks = resets.map(entry => entry.recovery);
  send({
    type: 'original_view_reset_result',
    ok: ok,
    error: error || null,
    targetCycles: TARGET_CYCLES,
    completedCycles: cycle,
    finalState: state,
    finalPlayerObjectDiagnostic: playerObject().toString(),
    resetAddress: resetAddress === null ? null : resetAddress.toString(),
    endScene: endScene.toString(),
    resetCount: resets.length,
    resetDurationMs: summary(resetDurations),
    recoveryMs: summary(recoveries),
    frameGapMs: summary(frameGapsMs),
    allResetCallsSucceeded: resets.every(entry => entry.hr >= 0),
    allReadbacksRecovered: readbacks.length === resets.length &&
      readbacks.every(entry => entry !== null && entry.readbackHr >= 0),
    resets: resets
  });
}

function driveCleanup() {
  const inWorld = !playerObject().isNull();
  if (inWorld && state !== 'logging_off') {
    cleanupRequested = false;
    const resolve = cleanupResolve;
    cleanupResolve = null;
    cleanupReject = null;
    if (resolve !== null) resolve(true);
    return;
  }
  if (Date.now() - cleanupStarted >= CLEANUP_RECOVERY_TIMEOUT_MS) {
    cleanupRequested = false;
    const reject = cleanupReject;
    cleanupResolve = null;
    cleanupReject = null;
    send({
      type: 'original_view_reset_cleanup_blocker',
      blocker: 'cleanup_recovery_timed_out',
      state: state,
      playerObject: playerObject().toString()
    });
    if (reject !== null) {
      reject(new Error('cleanup recovery timed out from state ' + state));
    }
    return;
  }
  if (!inWorld && !cleanupEntryPosted && Date.now() - cleanupStarted >= 500) {
    postCharacterDoubleClick();
    cleanupEntryPosted = true;
    state = 'cleanup_entering_world';
  }
}

Interceptor.attach(endScene, {
  onEnter(args) {
    this.device = args[0];
    const now = qpc();
    if (lastFrameQpc !== 0) frameGapsMs.push(ticksToMs(now - lastFrameQpc));
    lastFrameQpc = now;

    if (!installed) {
      resetAddress = vslot(this.device, DEV_RESET);
      installed = true;
      Interceptor.attach(resetAddress, {
        onEnter(resetArgs) {
          this.started = qpc();
          this.width = resetArgs[1].readU32();
          this.height = resetArgs[1].add(4).readU32();
        },
        onLeave(retval) {
          const entry = {
            cycle: cycle,
            state: state,
            hr: retval.toInt32(),
            width: this.width,
            height: this.height,
            durationMs: ticksToMs(qpc() - this.started),
            recovery: null
          };
          resets.push(entry);
          pendingRecovery = {entry: entry, resetLeftQpc: qpc()};
        }
      });
    }

    if (pendingRecovery !== null) {
      const recovery = readback(this.device);
      recovery.elapsedMs = ticksToMs(qpc() - pendingRecovery.resetLeftQpc);
      pendingRecovery.entry.recovery = recovery;
      pendingRecovery = null;
    }
  },

  onLeave() {
    if (cleanupRequested) {
      try {
        driveCleanup();
      } catch (e) {
        cleanupRequested = false;
        const reject = cleanupReject;
        cleanupResolve = null;
        cleanupReject = null;
        if (reject !== null) reject(e);
      }
      return;
    }
    if (finished) return;
    const elapsed = Date.now() - stateStarted;
    try {
      if (state === 'in_world_settle' && elapsed >= IN_WORLD_SETTLE_MS) {
        requestDeferredLogoff();
        transition('logging_off');
      } else if (state === 'logging_off' &&
                 recoveredResetFor('logging_off') !== null) {
        transition('pre_world_settle');
      } else if (state === 'pre_world_settle' && elapsed >= PRE_WORLD_SETTLE_MS) {
        postCharacterDoubleClick();
        transition('entering_world');
      } else if (state === 'entering_world' &&
                 recoveredResetFor('entering_world') !== null) {
        cycle++;
        if (cycle >= TARGET_CYCLES) {
          const complete = pendingRecovery === null && resets.length === TARGET_CYCLES * 2;
          finish(complete && resets.every(entry => entry.hr >= 0 &&
            entry.recovery !== null && entry.recovery.readbackHr >= 0),
            complete ? null : 'incomplete Reset/recovery accounting');
        } else {
          transition('in_world_settle');
        }
      }

      if (!finished && elapsed > STATE_TIMEOUT_MS) {
        finish(false, 'state timeout in ' + state);
      }
    } catch (e) {
      finish(false, String(e));
    }
  }
});

setTimeout(function () {
  finish(false, 'overall timeout');
}, OVERALL_TIMEOUT_MS);

send({
  type: 'original_view_reset_ready',
  hwnd: hwnd.toString(),
  targetCycles: TARGET_CYCLES,
  playerObject: playerObject().toString(),
  endScene: endScene.toString()
});

rpc.exports = {
  cleanup() {
    PostMessageW(hwnd, WM_LBUTTONUP, 0, pointLParam(341, 385));
    if (!playerObject().isNull() && state !== 'logging_off') return true;
    // A deferred logout cannot be cancelled safely. Wait for character select,
    // re-enter the same preselected character, and fail explicitly if that
    // recovery does not finish before the runner's outer 20 second bound.
    finished = true;
    cleanupRequested = true;
    cleanupEntryPosted = false;
    cleanupStarted = Date.now();
    return new Promise((resolve, reject) => {
      cleanupResolve = resolve;
      cleanupReject = reject;
    });
  }
};
