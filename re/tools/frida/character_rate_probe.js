// character_rate_probe.js -- ADR 0032 P0 timing and effective-rate trace.
//
// Requests raw RunForward as an unexecuted experimental path and retains the
// observed RunForward cyclic node under ordinary attributes, a temporary
// base-Quickness increase, Sprint VI, and Leaden Feet VI. Raw RunForward skips
// the WalkForward plus run-hold promotion used by the historical capture, so
// it cannot reproduce the committed rates without a new validated run. Commands
// go through the client's SetMotion and OnChatCommand paths. The probe
// requests Quickness restoration, enchantment removal, and Ready before exit;
// the surrounding controller must verify cleanup and unload the Frida script.
'use strict';

globalThis.MATTEKAR_TRACE_SCENARIOS = [];

// #include character_trace_probe.js

const RATE_TARGET_INTERVAL_MS = 16;
const RUN_FORWARD = 0x44000007;
const READY = 0x41000003;
const SET_MOTION_RVA = 0x18C140;
const CMDINTERP_VTABLE = m.base.add(0x3E4BD0);
const FRAME_SIZE = 1915600;
const SHARED_FRAME_BASE = 32;
const FILE_MAP_READ = 0x0004;
const EXPECTED_MAGIC = 0x42434131;
const EXPECTED_VERSION = 63;

function findCmdInterp() {
  const want = CMDINTERP_VTABLE;
  const a = want.toUInt32();
  const pattern = [a & 0xff, (a >> 8) & 0xff, (a >> 16) & 0xff, (a >> 24) & 0xff]
    .map((b) => b.toString(16).padStart(2, '0')).join(' ');
  const player = readPointer(PLAYER_PP, 0);
  if (!player || player.isNull()) return null;
  for (const range of Process.enumerateRanges('rw-')) {
    let hits = [];
    try { hits = Memory.scanSync(range.base, range.size, pattern); } catch (e) { continue; }
    for (const hit of hits) {
      try {
        if (hit.address.readPointer().equals(want) &&
            hit.address.add(8).readPointer().equals(player)) return hit.address;
      } catch (e) { /* torn heap range */ }
    }
  }
  return null;
}

const fSetMotion = new NativeFunction(
  m.base.add(SET_MOTION_RVA), 'void', ['pointer', 'uint32', 'int'], 'thiscall');
const cmdInterp = findCmdInterp();

function setMotion(id, motion) {
  onMainThread(() => {
    if (!cmdInterp || cmdInterp.isNull()) throw new Error('ACCmdInterp not found');
    fSetMotion(cmdInterp, motion >>> 0, 1);
    send({ type: 'rate-motion', id, motion: hex(motion), elapsed_ms: Date.now() - START_MS });
  });
}

const kernel = Process.getModuleByName('kernel32.dll');
const fOpenFileMappingW = new NativeFunction(
  kernel.getExportByName('OpenFileMappingW'), 'pointer', ['uint32', 'int', 'pointer'], 'stdcall');
const fMapViewOfFile = new NativeFunction(
  kernel.getExportByName('MapViewOfFile'), 'pointer', ['pointer', 'uint32', 'uint32', 'uint32', 'uint32'], 'stdcall');
const fUnmapViewOfFile = new NativeFunction(
  kernel.getExportByName('UnmapViewOfFile'), 'bool', ['pointer'], 'stdcall');
const fCloseHandle = new NativeFunction(
  kernel.getExportByName('CloseHandle'), 'bool', ['pointer'], 'stdcall');

let sharedHandle = NULL;
let shared = NULL;
let sharedError = null;
let sharedScope = null;
let sharedLayoutValid = false;
try {
  for (const scope of ['Global', 'Local']) {
    sharedHandle = fOpenFileMappingW(
      FILE_MAP_READ, 0, Memory.allocUtf16String(scope + '\\AC1Bridge.State.v63'));
    if (!sharedHandle.isNull()) {
      sharedScope = scope;
      break;
    }
  }
  if (sharedHandle.isNull()) throw new Error('OpenFileMappingW failed for Global and Local');
  shared = fMapViewOfFile(sharedHandle, FILE_MAP_READ, 0, 0, 0);
  if (shared.isNull()) throw new Error('MapViewOfFile failed');
  const magic = shared.readU32();
  const version = shared.add(4).readU32();
  const writerPid = shared.add(12).readU32();
  if (magic !== EXPECTED_MAGIC || version !== EXPECTED_VERSION || writerPid === 0) {
    throw new Error(
      'shared layout mismatch: magic=' + hex(magic) +
      ' version=' + version + ' writer_pid=' + writerPid);
  }
  sharedLayoutValid = true;
} catch (e) {
  sharedError = String(e && e.message ? e.message : e);
}

function sourceFrame() {
  if (!sharedLayoutValid || !shared || shared.isNull()) return null;
  try {
    const active = shared.add(8).readU32();
    if (active > 1) return null;
    const frame = shared.add(SHARED_FRAME_BASE + active * FRAME_SIZE);
    const first = frame.readU32();
    if ((first & 1) !== 0) return null;
    const index = frame.add(16).readU64().toNumber();
    const second = frame.readU32();
    return first === second && (second & 1) === 0 ? index : null;
  } catch (e) {
    return null;
  }
}

const stages = new Map([
  ['ordinary', { condition: 'base Quickness 200, no movement enchantment', rates: [], seqs: new Set(), anims: new Set() }],
  ['movement-speed', { condition: 'base Quickness temporarily increased by 500', rates: [], seqs: new Set(), anims: new Set() }],
  ['haste', { condition: 'Sprint Self VI spell 0x03DB', rates: [], seqs: new Set(), anims: new Set() }],
  ['slow', { condition: 'Leaden Feet Self VI spell 0x03E7', rates: [], seqs: new Set(), anims: new Set() }],
]);
let currentStage = null;

function beginStage(id) {
  currentStage = id;
  send({ type: 'rate-stage', id, state: 'begin', elapsed_ms: Date.now() - START_MS });
  setMotion(id, RUN_FORWARD);
}

function endStage(id) {
  setMotion(id, READY);
  send({ type: 'rate-stage', id, state: 'end', elapsed_ms: Date.now() - START_MS });
  currentStage = null;
}

function chat(id, command) {
  sendCommand({ id, command });
}

let sampleCount = 0;
let lastSampleAt = null;
let minDelta = Number.POSITIVE_INFINITY;
let maxDelta = 0;
let sumDelta = 0;
let deltaCount = 0;
let maxJitter = 0;
let lastSourceFrame = null;
let lastSourceChangeAt = null;
let maxSourceSerialGap = 0;
let maxObservationAge = 0;

const rateTimer = setInterval(() => {
  const now = Date.now();
  sampleCount++;
  if (lastSampleAt !== null) {
    const delta = now - lastSampleAt;
    minDelta = Math.min(minDelta, delta);
    maxDelta = Math.max(maxDelta, delta);
    sumDelta += delta;
    deltaCount++;
    maxJitter = Math.max(maxJitter, Math.abs(delta - RATE_TARGET_INTERVAL_MS));
  }
  lastSampleAt = now;

  const frame = sourceFrame();
  if (frame !== null) {
    if (lastSourceFrame === null || frame !== lastSourceFrame) {
      if (lastSourceFrame !== null) maxSourceSerialGap = Math.max(maxSourceSerialGap, frame - lastSourceFrame);
      lastSourceFrame = frame;
      lastSourceChangeAt = now;
    }
    if (lastSourceChangeAt !== null) maxObservationAge = Math.max(maxObservationAge, now - lastSourceChangeAt);
  }

  if (currentStage !== null) {
    const snap = snapshot();
    if (snap.valid && snap.animation_did === '0x03000002' && snap.sane) {
      const stage = stages.get(currentStage);
      stage.rates.push(snap.framerate);
      stage.seqs.add(snap.node);
      stage.anims.add(snap.animation_did);
    }
  }
}, RATE_TARGET_INTERVAL_MS);

setTimeout(() => beginStage('ordinary'), 1000);
setTimeout(() => endStage('ordinary'), 4000);
setTimeout(() => chat('quickness-plus-500', '@modifyattr Quickness 500'), 4800);
setTimeout(() => beginStage('movement-speed'), 6500);
setTimeout(() => endStage('movement-speed'), 9500);
setTimeout(() => chat('quickness-minus-500', '@modifyattr Quickness -500'), 10000);
setTimeout(() => chat('clear-before-haste', '@dispel'), 11000);
setTimeout(() => chat('apply-haste', '@castspell 987'), 12000);
setTimeout(() => beginStage('haste'), 16000);
setTimeout(() => endStage('haste'), 19000);
setTimeout(() => chat('clear-before-slow', '@dispel'), 20000);
setTimeout(() => chat('apply-slow', '@castspell 999'), 21000);
setTimeout(() => beginStage('slow'), 25000);
setTimeout(() => endStage('slow'), 28000);
setTimeout(() => chat('clear-after-slow', '@dispel'), 29000);

setTimeout(() => {
  clearInterval(rateTimer);
  clearInterval(sampleTimer);
  const rows = [];
  for (const [id, stage] of stages.entries()) {
    rows.push({
      id,
      condition: stage.condition,
      sample_count: stage.rates.length,
      animation_dids: Array.from(stage.anims).sort(),
      node_instances: Array.from(stage.seqs).sort(),
      minimum_rate_fps: stage.rates.length ? Math.min(...stage.rates) : null,
      maximum_rate_fps: stage.rates.length ? Math.max(...stage.rates) : null,
    });
  }
  send({
    type: 'rate-summary',
    shared_layout_valid: sharedLayoutValid,
    shared_mapping_error: sharedError,
    shared_mapping_scope: sharedScope,
    target_interval_ms: RATE_TARGET_INTERVAL_MS,
    sample_count: sampleCount,
    local_interval_minimum_ms: deltaCount ? minDelta : null,
    local_interval_mean_ms: deltaCount ? sumDelta / deltaCount : null,
    local_interval_maximum_ms: deltaCount ? maxDelta : null,
    local_interval_maximum_jitter_ms: maxJitter,
    source_frame_serial_gap_maximum: maxSourceSerialGap,
    source_observation_age_maximum_ms: maxObservationAge,
    stages: rows,
  });
  if (shared && !shared.isNull()) fUnmapViewOfFile(shared);
  if (sharedHandle && !sharedHandle.isNull()) fCloseHandle(sharedHandle);
}, 31500);

send({
  type: 'rate-ready',
  cmd_interp: cmdInterp ? cmdInterp.toString() : null,
  shared_mapping_error: sharedError,
  shared_mapping_scope: sharedScope,
  shared_layout_valid: sharedLayoutValid,
  target_interval_ms: RATE_TARGET_INTERVAL_MS,
});
