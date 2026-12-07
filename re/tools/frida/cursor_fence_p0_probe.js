// cursor_fence_p0_probe.js -- ADR 0023 P0 legacy-input fence proof.
//
// Publishes one synthetic three-move batch through the versioned legacy-input ring,
// then observes the real bridge dispatch and ClientUISystem::UpdateCursorState leave.
// The batch uses the same records and queue rules as UE, but never clicks or invokes a
// gameplay action.
'use strict';

const CLIENT_MODULE_SIZE = 0x56d000;
// Version-namespaced shmem section (see ac_bridge_protocol.h). Keep in lockstep with
// AC_BRIDGE_PROTOCOL_VERSION -- v64 raised MAX_PALETTES 64->256, shifting every channel
// after the frame buffers (incl. the legacy offsets below) by +3,148,800.
const PROTOCOL_VERSION = 72;
const LEGACY_VIEW_OFFSET = 18093720;
const LEGACY_INPUT_OFFSET = 18094088;
const LEGACY_INPUT_CAPACITY = 64;
const LEGACY_EVENT_SIZE = 128;
const LEGACY_EVENTS_OFFSET = 32;
const LEGACY_RESULTS_OFFSET = LEGACY_EVENTS_OFFSET +
  LEGACY_INPUT_CAPACITY * LEGACY_EVENT_SIZE;
const LEGACY_RESULT_SIZE = 32;
const SWITCH_MOUSE_OVER_RVA = 0x05b640;
const UPDATE_CURSOR_RVA = 0x1653d0;
const SET_CURSOR_RVA = 0x05a910;
const INPUT_MANAGER_GLOBAL_RVA = 0x437ff4;
const UI_MANAGER_GLOBAL_RVA = 0x43e03c;
const UI_LAST_CURSOR_DID_OFFSET = 0x234;
const WM_MOUSEMOVE = 0x0200;
const AC_LEGACY_INPUT_WINDOW = 1;
const AC_LEGACY_INPUT_EVENT_SYNTHETIC = 1 << 3;

function bytesMatch(address, expected) {
  return expected.every((value, index) => address.add(index).readU8() === value);
}

function pointLParam(x, y) {
  return ((x & 0xffff) | ((y & 0xffff) << 16)) >>> 0;
}

function sequenceAfterOrEqual(value, reference) {
  return ((value - reference) >>> 0) < 0x80000000;
}

function evaluate(result) {
  let monotonic = true;
  for (let i = 1; i < result.commits.length; ++i) {
    monotonic = monotonic && sequenceAfterOrEqual(
      result.commits[i].fence, result.commits[i - 1].fence);
  }
  const finalFenceReached = result.commits.some(commit =>
    sequenceAfterOrEqual(commit.fence, result.batchWriteSeq));
  const originalBoundaryReachedFence = result.updates.length > 0 &&
    result.updates.some(update =>
      sequenceAfterOrEqual(update.fence, result.batchWriteSeq));
  const directFinalApplicationObserved = result.commits.some(commit =>
    commit.insideUpdate === false);
  const causalCommits = result.commits.filter(commit =>
    commit.cause === 'mouse_hit_test' && commit.insideHitTest === true);
  const causalFenceReached = causalCommits.some(commit =>
    sequenceAfterOrEqual(commit.fence, result.batchWriteSeq));
  const causalPointMatched = causalCommits.some(commit =>
    commit.fence === result.batchWriteSeq && commit.point !== null &&
    commit.point.sequence === result.batchWriteSeq &&
    commit.point.x === result.points[result.points.length - 1].x &&
    commit.point.y === result.points[result.points.length - 1].y);
  const noGoCounterexample = directFinalApplicationObserved;
  return {
    ok: result.batchDepth === 3 && result.dispatched.length === 3 &&
      result.readSeq === result.batchWriteSeq && result.commits.length > 0 &&
      monotonic && finalFenceReached && causalFenceReached &&
      causalPointMatched && result.stationaryStable &&
      result.resultDrain !== undefined && result.resultDrain.ok === true,
    monotonic: monotonic,
    finalFenceReached: finalFenceReached,
    originalBoundaryReachedFence: originalBoundaryReachedFence,
    directFinalApplicationObserved: directFinalApplicationObserved,
    causalFinalApplicationObserved: causalCommits.length > 0,
    causalFenceReached: causalFenceReached,
    causalPointMatched: causalPointMatched,
    revisedBoundaryGoCandidate: causalFenceReached && causalPointMatched,
    resultRingDrained: result.resultDrain !== undefined &&
      result.resultDrain.ok === true,
    noGoCounterexample: noGoCounterexample
  };
}

function runLiveProbe() {
  const module = Process.getModuleByName('acclient.exe');
  const updateCursor = module.base.add(UPDATE_CURSOR_RVA);
  const signature = [0x83, 0xec, 0x08, 0x53, 0x55, 0x56, 0x57, 0x89,
    0x4c, 0x24, 0x10, 0xe8, 0x40, 0xc9, 0xee, 0xff];
  if (module.size !== CLIENT_MODULE_SIZE || !bytesMatch(updateCursor, signature)) {
    throw new Error('unsupported acclient cursor update boundary');
  }
  const setCursor = module.base.add(SET_CURSOR_RVA);
  const setCursorSignature = [0x8a, 0x44, 0x24, 0x10, 0x83, 0xec, 0x08,
    0x53, 0x8b, 0x5c, 0x24, 0x14, 0x57, 0x8b, 0x7c, 0x24, 0x1c];
  if (!bytesMatch(setCursor, setCursorSignature)) {
    throw new Error('unsupported acclient final cursor boundary');
  }
  const switchMouseOver = module.base.add(SWITCH_MOUSE_OVER_RVA);
  const switchMouseOverSignature = [0x53, 0x8b, 0x5c, 0x24, 0x08, 0x56,
    0x8b, 0xf1, 0x8b, 0x86, 0x44, 0x02, 0x00, 0x00, 0x57, 0x33];
  if (!bytesMatch(switchMouseOver, switchMouseOverSignature)) {
    throw new Error('unsupported acclient mouse-over boundary');
  }

  const kernel32 = Process.getModuleByName('kernel32.dll');
  const user32 = Process.getModuleByName('user32.dll');
  const openFileMapping = new NativeFunction(
    kernel32.getExportByName('OpenFileMappingW'), 'pointer',
    ['uint32', 'int', 'pointer'], 'stdcall');
  const mapViewOfFile = new NativeFunction(
    kernel32.getExportByName('MapViewOfFile'), 'pointer',
      ['pointer', 'uint32', 'uint32', 'uint32', 'size_t'], 'stdcall');
  const createMutex = new NativeFunction(
    kernel32.getExportByName('CreateMutexW'), 'pointer',
    ['pointer', 'int', 'pointer'], 'stdcall');
  const waitForSingleObject = new NativeFunction(
    kernel32.getExportByName('WaitForSingleObject'), 'uint32',
    ['pointer', 'uint32'], 'stdcall');
  const releaseMutex = new NativeFunction(
    kernel32.getExportByName('ReleaseMutex'), 'int', ['pointer'], 'stdcall');
  const closeHandle = new NativeFunction(
    kernel32.getExportByName('CloseHandle'), 'int', ['pointer'], 'stdcall');
  const interlockedExchange = new NativeFunction(
    kernel32.getExportByName('InterlockedExchange'), 'int32',
    ['pointer', 'int32'], 'stdcall');
  const findWindow = new NativeFunction(user32.getExportByName('FindWindowW'),
    'pointer', ['pointer', 'pointer'], 'stdcall');
  const getWindowLong = new NativeFunction(user32.getExportByName('GetWindowLongW'),
    'int32', ['pointer', 'int'], 'stdcall');

  let mappingScope = 'Global';
  let mapping = openFileMapping(0x0004 | 0x0002, 0, Memory.allocUtf16String(
    mappingScope + '\\AC1Bridge.State.v' + PROTOCOL_VERSION));
  if (mapping.isNull()) {
    mappingScope = 'Local';
    mapping = openFileMapping(0x0004 | 0x0002, 0, Memory.allocUtf16String(
      mappingScope + '\\AC1Bridge.State.v' + PROTOCOL_VERSION));
  }
  if (mapping.isNull()) throw new Error('bridge mapping could not be opened');
  const view = mapViewOfFile(mapping, 0x0004 | 0x0002, 0, 0, 0);
  if (view.isNull()) throw new Error('bridge mapping could not be mapped');
  const legacyView = view.add(LEGACY_VIEW_OFFSET);
  const channel = view.add(LEGACY_INPUT_OFFSET);
  const hwnd = findWindow(Memory.allocUtf16String('Turbine Device Class'), ptr(0));
  if (hwnd.isNull()) throw new Error('client render window not found');
  const outerWndProc = ptr(getWindowLong(hwnd, -4) >>> 0);
  if (outerWndProc.isNull()) throw new Error('client outer WndProc is null');
  const uiManager = module.base.add(UI_MANAGER_GLOBAL_RVA).readPointer();
  if (uiManager.isNull()) throw new Error('UIElementManager is null');
  const inputManager = module.base.add(INPUT_MANAGER_GLOBAL_RVA).readPointer();
  if (inputManager.isNull()) throw new Error('CInputManager is null');
  const inputVtable = inputManager.readPointer();
  const getMouseX = new NativeFunction(inputVtable.add(0x18).readPointer(),
    'int32', ['pointer'], 'thiscall');
  const getMouseY = new NativeFunction(inputVtable.add(0x1c).readPointer(),
    'int32', ['pointer'], 'thiscall');
  const pointerBefore = {x: getMouseX(inputManager), y: getMouseY(inputManager)};
  const edgeCandidates = [
    {x: 3, y: 384},
    {x: 1020, y: 384},
    {x: 512, y: 3},
    {x: 512, y: 765}
  ];
  edgeCandidates.sort(function (left, right) {
    const leftDistance = Math.pow(left.x - pointerBefore.x, 2) +
      Math.pow(left.y - pointerBefore.y, 2);
    const rightDistance = Math.pow(right.x - pointerBefore.x, 2) +
      Math.pow(right.y - pointerBefore.y, 2);
    return rightDistance - leftDistance;
  });
  const finalPoint = edgeCandidates[0];
  const points = [{x: 800, y: 400}, {x: 648, y: 200}, finalPoint];

  function readDid() {
    return uiManager.add(UI_LAST_CURSOR_DID_OFFSET).readU32();
  }

  let pendingFence = channel.add(4).readU32();
  const dispatched = [];
  const commits = [];
  const updates = [];
  const hitTests = [];
  const hitTestByThread = new Map();
  let updateDepth = 0;

  Interceptor.attach(switchMouseOver, {
    onEnter() {
      const threadId = Process.getCurrentThreadId();
      const x = getMouseX(inputManager);
      const y = getMouseY(inputManager);
      let point = null;
      for (let index = points.length - 1; index >= 0; --index) {
        if (points[index].sequence !== undefined &&
            points[index].x === x && points[index].y === y) {
          point = points[index];
          break;
        }
      }
      const generation = {
        threadId: threadId,
        x: x,
        y: y,
        point: point,
        didBefore: readDid(),
        commitCountBefore: commits.length
      };
      this.probeThreadId = threadId;
      this.probeGeneration = generation;
      hitTestByThread.set(threadId, generation);
    },
    onLeave() {
      const generation = this.probeGeneration;
      generation.didAfter = readDid();
      generation.commitCountAfter = commits.length;
      generation.producedCommit = generation.commitCountAfter >
        generation.commitCountBefore;
      hitTests.push(generation);
      if (hitTestByThread.get(this.probeThreadId) === generation) {
        hitTestByThread.delete(this.probeThreadId);
      }
    }
  });

  Interceptor.attach(updateCursor, {
    onEnter() {
      updateDepth++;
      this.fence = pendingFence;
      this.didBefore = readDid();
    },
    onLeave() {
      updates.push({
        fence: this.fence,
        didBefore: this.didBefore,
        did: readDid(),
        threadId: Process.getCurrentThreadId()
      });
      updateDepth--;
    }
  });

  Interceptor.attach(setCursor, {
    onEnter(args) {
      const threadId = Process.getCurrentThreadId();
      const hitTest = hitTestByThread.get(threadId) || null;
      this.point = hitTest === null ? null : hitTest.point;
      this.cause = this.point === null ?
        (updateDepth > 0 ? 'global_update' : 'unattributed') :
        'mouse_hit_test';
      this.fence = this.point === null ? pendingFence : this.point.sequence;
      this.requestedDid = args[0].toUInt32();
      this.hotX = args[1].toInt32();
      this.hotY = args[2].toInt32();
      this.defaultCursor = args[3].toUInt32() !== 0;
      this.insideUpdate = updateDepth > 0;
      this.insideHitTest = hitTest !== null;
      this.didBefore = readDid();
    },
    onLeave() {
      commits.push({
        fence: this.fence,
        requestedDid: this.requestedDid,
        didBefore: this.didBefore,
        did: readDid(),
        hotX: this.hotX,
        hotY: this.hotY,
        defaultCursor: this.defaultCursor,
        insideUpdate: this.insideUpdate,
        insideHitTest: this.insideHitTest,
        cause: this.cause,
        point: this.point,
        threadId: Process.getCurrentThreadId()
      });
    }
  });

  const initialRead = channel.add(4).readU32();
  const initialWrite = channel.readU32();
  const initialResultWrite = channel.add(8).readU32();
  const initialResultRead = channel.add(12).readU32();
  if (initialRead !== initialWrite) throw new Error('legacy input queue is not empty');
  if (((initialResultWrite - initialResultRead) >>> 0) > 60) {
    throw new Error('legacy result ring lacks P0 headroom');
  }
  if (initialResultWrite === 0) {
    throw new Error('legacy result ring has no identity baseline');
  }
  let identityResult = null;
  for (let age = 0; age < LEGACY_INPUT_CAPACITY; ++age) {
    const publication = (initialResultWrite - age) >>> 0;
    if (publication === 0) break;
    const slot = ((publication - 1) >>> 0) % LEGACY_INPUT_CAPACITY;
    const candidate = channel.add(
      LEGACY_RESULTS_OFFSET + slot * LEGACY_RESULT_SIZE);
    // Skip failed synthetic attempts: their copied mode generation was never
    // accepted by the bridge and is not an authority baseline.
    if (candidate.readU32() !== 0 && candidate.add(12).readU32() !== 5 &&
        candidate.add(8).readU32() !== 0) {
      identityResult = candidate;
      break;
    }
  }
  if (identityResult === null) {
    throw new Error('legacy result identity baseline is unavailable');
  }
  const bridgeEpoch = identityResult.add(4).readU32();
  const modeGeneration = identityResult.add(8).readU32();

  function inactiveControlSnapshot() {
    const firstSeq = legacyView.readU32();
    if ((firstSeq & 1) !== 0) return null;
    const snapshot = {
      seq: firstSeq,
      flags: legacyView.add(4).readU32(),
      requestSeq: legacyView.add(8).readU32(),
      heartbeatMs: legacyView.add(12).readU32()
    };
    const secondSeq = legacyView.readU32();
    if (firstSeq !== secondSeq || (secondSeq & 1) !== 0 ||
        snapshot.flags !== 0 || snapshot.requestSeq !== 0) return null;
    return snapshot;
  }

  const mutexName = Memory.allocUtf16String(
    mappingScope + '\\AC1Bridge.InputMutex');
  const inputMutex = createMutex(ptr(0), 0, mutexName);
  if (inputMutex.isNull()) throw new Error('bridge input mutex is unavailable');
  const waitResult = waitForSingleObject(inputMutex, 2);
  if (waitResult !== 0 && waitResult !== 0x80) {
    closeHandle(inputMutex);
    throw new Error('bridge input mutex is busy');
  }
  let mutexHeld = true;
  let controlSnapshot = null;

  let write = initialWrite;
  try {
    controlSnapshot = inactiveControlSnapshot();
    if (controlSnapshot === null) {
      throw new Error('Original View input ownership is active or unstable');
    }
    if (channel.readU32() !== initialWrite || channel.add(4).readU32() !== initialRead ||
        (channel.add(16).readU32() & 1) === 0 || channel.add(20).readU32() !== 0) {
      throw new Error('legacy input state changed before P0 publication');
    }
    points.forEach(function (point) {
      const sequence = (write + 1) >>> 0;
      const slot = ((sequence - 1) >>> 0) % LEGACY_INPUT_CAPACITY;
      const event = channel.add(LEGACY_EVENTS_OFFSET + slot * LEGACY_EVENT_SIZE);
      event.writeByteArray(new Uint8Array(LEGACY_EVENT_SIZE));
      event.writeU32(sequence);
      event.add(4).writeU32(bridgeEpoch);
      event.add(8).writeU32(modeGeneration);
      event.add(12).writeU32(AC_LEGACY_INPUT_WINDOW);
      event.add(16).writeU32(WM_MOUSEMOVE);
      event.add(20).writeU32(0);
      event.add(24).writeU32(pointLParam(point.x, point.y));
      event.add(28).writeU32(AC_LEGACY_INPUT_EVENT_SYNTHETIC);
      event.add(32).writeS32(point.x);
      event.add(36).writeS32(point.y);
      event.add(48).writeU32(Date.now() >>> 0);
      point.sequence = sequence;
      point.packed = event.add(24).readU32();
      write = sequence;
    });
    if (inactiveControlSnapshot() === null || channel.readU32() !== initialWrite) {
      throw new Error('input ownership changed while preparing the P0 batch');
    }
    interlockedExchange(channel, write | 0);
  } finally {
    if (mutexHeld) {
      releaseMutex(inputMutex);
      mutexHeld = false;
    }
    closeHandle(inputMutex);
  }

  const batchWriteSeq = write;
  const initialDid = readDid();

  function drainResultRing() {
    const drainMutex = createMutex(ptr(0), 0, mutexName);
    if (drainMutex.isNull()) return {ok: false, error: 'mutex unavailable'};
    const drainWait = waitForSingleObject(drainMutex, 10);
    if (drainWait !== 0 && drainWait !== 0x80) {
      closeHandle(drainMutex);
      return {ok: false, error: 'mutex busy'};
    }
    let drainResult;
    try {
      if (inactiveControlSnapshot() === null) {
        drainResult = {ok: false, error: 'input ownership changed'};
      } else {
        const resultWrite = channel.add(8).readU32();
        const resultRead = channel.add(12).readU32();
        const depth = (resultWrite - resultRead) >>> 0;
        if (depth > LEGACY_INPUT_CAPACITY) {
          drainResult = {ok: false, error: 'result depth invalid', depth: depth};
        } else {
          interlockedExchange(channel.add(12), resultWrite | 0);
          drainResult = {
            ok: channel.add(12).readU32() === resultWrite,
            beforeReadSeq: resultRead,
            writeSeq: resultWrite,
            afterReadSeq: channel.add(12).readU32(),
            drained: depth
          };
        }
      }
    } finally {
      releaseMutex(drainMutex);
      closeHandle(drainMutex);
    }
    return drainResult;
  }

  setTimeout(function () {
    const didAtSettle = readDid();
    setTimeout(function () {
      const result = {
        initialReadSeq: initialRead,
        initialWriteSeq: initialWrite,
        batchWriteSeq: batchWriteSeq,
        batchDepth: (batchWriteSeq - initialRead) >>> 0,
        readSeq: channel.add(4).readU32(),
        resultWriteSeq: channel.add(8).readU32(),
        resultReadSeq: channel.add(12).readU32(),
        initialDid: initialDid,
        settledDid: didAtSettle,
        finalDid: readDid(),
        stationaryStable: didAtSettle === readDid(),
        points: points,
        dispatched: dispatched,
        commits: commits,
        updates: updates,
        hitTests: hitTests
      };
      result.results = [];
      for (let sequence = (initialResultWrite + 1) >>> 0;
           sequenceAfterOrEqual(batchWriteSeq, sequence);
           sequence = (sequence + 1) >>> 0) {
        const slot = ((sequence - 1) >>> 0) % LEGACY_INPUT_CAPACITY;
        const record = channel.add(LEGACY_RESULTS_OFFSET + slot * LEGACY_RESULT_SIZE);
        const resultRecord = {
          publication: sequence,
          eventSequence: record.readU32(),
          bridgeEpoch: record.add(4).readU32(),
          modeGeneration: record.add(8).readU32(),
          status: record.add(12).readU32(),
          flags: record.add(16).readU32(),
          cursorDid: record.add(24).readU32()
        };
        result.results.push(resultRecord);
        const point = points.find(candidate =>
          candidate.sequence === resultRecord.eventSequence);
        if (point !== undefined && (resultRecord.flags & 1) !== 0) {
          dispatched.push({
            sequence: resultRecord.eventSequence,
            x: point.x,
            y: point.y,
            packed: point.packed,
            did: resultRecord.cursorDid
          });
        }
      }
      pendingFence = channel.add(4).readU32();
      result.resultDrain = drainResultRing();
      send(Object.assign({type: 'cursor_fence_p0_result'}, result, evaluate(result)));
    }, 2500);
  }, 750);

  send({
    type: 'cursor_fence_p0_ready',
    mapping: mappingScope + ':v' + PROTOCOL_VERSION,
    initialReadSeq: initialRead,
    initialWriteSeq: initialWrite,
    batchWriteSeq: batchWriteSeq,
    bridgeEpoch: bridgeEpoch,
    modeGeneration: modeGeneration,
    controlSnapshot: controlSnapshot,
    pointerBefore: pointerBefore,
    finalPoint: finalPoint,
    initialResultDepth: (initialResultWrite - initialResultRead) >>> 0
  });
}

if (typeof Interceptor !== 'undefined' && typeof Process !== 'undefined') {
  runLiveProbe();
} else {
  module.exports = {
    evaluate: evaluate,
    sequenceAfterOrEqual: sequenceAfterOrEqual
  };
}
