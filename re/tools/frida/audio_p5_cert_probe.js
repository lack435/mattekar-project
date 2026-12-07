// audio_p5_cert_probe.js -- ADR 0025 P5 retail burst, topology, and sentinel-cost probe.
//
// Runs exclusively from EndScene. It stops/rewinds the current 16 retail ring voices,
// drives 20 equal-priority interface decisions through the hooked public entry, records
// the exact admit/deny slot sequence, waits for natural voice expiration, and drives two
// more decisions. When direct EMITTING is active, the same calls measure the resident
// egress sentinel's added classification path. No preference values are persisted.
'use strict';

const IMAGE = Process.getModuleByName('acclient.exe');
const BASE = IMAGE.base;
const BRIDGE = Process.getModuleByName('acbridge.dll');
const RING_RVA = 0x470520;
const CURSOR_RVA = 0x4703b8;
const RING_COUNT = 16;
const SOUND_REF_TABLE_RVA = 0x4704b0;
const SOUND_REF_BUCKETS_OFFSET = 96;
const SOUND_REF_BUCKET_COUNT_OFFSET = 104;
const PLAY_DID_RVA = 0x1515f0;
const PLAY_WORLD_EXPLICIT_RVA = 0x1513b0;
const PLAY_AMBIENT_CENTER_RVA = 0x1514c0;
const CREATE_SOUND_RVA = 0x151800;
const DESTROY_SOUND_RVA = 0x151870;
const PLAYER_OBJECT_RVA = 0x444d68;
const CLIENT_UI_SYSTEM_RVA = 0x471354;
const GET_UI_SOUND_TABLE_RVA = 0x164d50;
const DIRSOUND_GLOBAL_RVA = 0x470758;
const CERT_SOUND_DID = 0x0a0003b3; // UI_ButtonPress, 25.3 ms in the frozen manifest.
const CERT_WORLD_SOUND_DID = 0x0a000002; // Attack1, valid Wave DID in the frozen manifest.
const CERT_TYPED_SOUND = 0x72; // UI_ButtonPress in the UI sound table.
const DSBSTATUS_PLAYING = 1;

function bridgeExport(name, ret, args) {
  let address = BRIDGE.findExportByName(name);
  if (address === null && Process.pointerSize === 4) {
    address = BRIDGE.findExportByName('_' + name + '@' + (args.length * 4));
  }
  if (address === null) throw new Error('missing bridge export ' + name);
  return new NativeFunction(address, ret, args, 'stdcall');
}

const setCostProbe = bridgeExport(
  'AcBridge_SetAudioEgressCostProbe', 'uint', ['uint']);
const getCostStat = bridgeExport(
  'AcBridge_GetAudioEgressCostProbeStat', 'uint', ['uint']);
const getEgressStat = bridgeExport(
  'AcBridge_GetAudioEgressStat', 'uint', ['uint']);

function comMethod(object, slot, returnType, argumentTypes) {
  const address = object.readPointer().add(slot * Process.pointerSize).readPointer();
  return new NativeFunction(address, returnType,
    ['pointer'].concat(argumentTypes), 'stdcall');
}

function bufferStatus(buffer) {
  const out = Memory.alloc(4);
  const hr = comMethod(buffer, 9, 'int32', ['pointer'])(buffer, out);
  const status = hr >= 0 ? out.readU32() : 0;
  return {hr: hr, status: status, playing: (status & DSBSTATUS_PLAYING) !== 0};
}

function ringSnapshot() {
  const slots = [];
  for (let index = 0; index < RING_COUNT; index++) {
    const record = BASE.add(RING_RVA + index * 16);
    const soundBuf = record.readPointer();
    let direct = ptr(0);
    let sample = null;
    if (!soundBuf.isNull()) {
      direct = soundBuf.add(4).readPointer();
      if (!direct.isNull()) {
        try { sample = bufferStatus(direct); } catch (_) {}
      }
    }
    slots.push({
      slot: index,
      soundBuf: soundBuf.toString(),
      directSoundBuffer: direct.toString(),
      soundDid: soundBuf.isNull() ? 0 : soundBuf.add(28).readU32(),
      priority: record.add(4).readFloat(),
      playing: sample !== null && sample.playing,
      statusHr: sample === null ? null : sample.hr
    });
  }
  return {cursor: BASE.add(CURSOR_RVA).readU32(), slots: slots};
}

function stopRetailRing() {
  const seen = new Set();
  let stopped = 0;
  for (const slot of ringSnapshot().slots) {
    if (slot.directSoundBuffer === '0x0' || seen.has(slot.directSoundBuffer)) continue;
    seen.add(slot.directSoundBuffer);
    const buffer = ptr(slot.directSoundBuffer);
    try {
      const stopHr = comMethod(buffer, 18, 'int32', [])(buffer);
      const rewindHr = comMethod(buffer, 13, 'int32', ['uint'])(buffer, 0);
      if (stopHr >= 0 && rewindHr >= 0) stopped++;
    } catch (_) {}
  }
  return stopped;
}

function findCertificationDid() {
  const table = BASE.add(SOUND_REF_TABLE_RVA);
  const buckets = table.add(SOUND_REF_BUCKETS_OFFSET).readPointer();
  const bucketCount = table.add(SOUND_REF_BUCKET_COUNT_OFFSET).readU32();
  if (buckets.isNull() || bucketCount === 0 || bucketCount > 100000) {
    throw new Error('invalid sound reference table');
  }
  for (let bucket = 0; bucket < bucketCount; bucket++) {
    let ref = buckets.add(bucket * Process.pointerSize).readPointer();
    let depth = 0;
    while (!ref.isNull() && depth++ < 1000) {
      const soundBuf = ref.add(28).readPointer();
      if (ref.readU32() === CERT_SOUND_DID && !soundBuf.isNull() &&
          !soundBuf.add(4).readPointer().isNull()) {
        return CERT_SOUND_DID;
      }
      ref = ref.add(4).readPointer();
    }
  }
  throw new Error('certification UI_ButtonPress DID is not loaded');
}

function pointerTopology(buffer, kind) {
  if (buffer.isNull()) return null;
  const vtable = buffer.readPointer();
  const play = vtable.add(12 * Process.pointerSize).readPointer();
  const module = Process.findModuleByAddress(play);
  return {
    kind: kind,
    object: buffer.toString(),
    vtable: vtable.toString(),
    play: play.toString(),
    provider: module === null ? null : module.name
  };
}

function writeGuid(address, bytes) {
  address.writeByteArray(bytes);
}

function queryBuffer8(buffer) {
  // IID_IDirectSoundBuffer8 = 6825a449-7524-4d82-920f-50e36ab3ab1e.
  const iid = Memory.alloc(16);
  writeGuid(iid, [
    0x49, 0xa4, 0x25, 0x68, 0x24, 0x75, 0x82, 0x4d,
    0x92, 0x0f, 0x50, 0xe3, 0x6a, 0xb3, 0xab, 0x1e
  ]);
  const out = Memory.alloc(Process.pointerSize);
  out.writePointer(ptr(0));
  const hr = comMethod(buffer, 0, 'int32', ['pointer', 'pointer'])(buffer, iid, out);
  const value = out.readPointer();
  let topology = null;
  if (hr >= 0 && !value.isNull()) {
    try { topology = pointerTopology(value, 'IDirectSoundBuffer8'); }
    finally { comMethod(value, 2, 'uint', [])(value); }
  }
  return {hr: hr, topology: topology};
}

function enumerateTopology() {
  const unique = new Map();
  for (const slot of ringSnapshot().slots) {
    if (slot.directSoundBuffer === '0x0' || unique.has(slot.directSoundBuffer)) continue;
    unique.set(slot.directSoundBuffer, ptr(slot.directSoundBuffer));
  }
  const secondaries = [];
  const buffer8 = [];
  for (const buffer of unique.values()) {
    secondaries.push(pointerTopology(buffer, 'secondary'));
    try { buffer8.push(queryBuffer8(buffer)); } catch (e) {
      buffer8.push({hr: null, error: String(e)});
    }
  }
  let primary = null;
  try {
    const dirSound = BASE.add(DIRSOUND_GLOBAL_RVA).readPointer();
    if (!dirSound.isNull()) primary = pointerTopology(
      dirSound.add(32).readPointer(), 'primary');
  } catch (_) {}
  const imports = IMAGE.enumerateImports().filter(entry =>
    /directsound|dsound/i.test(entry.name || '')).map(entry => ({
      name: entry.name, module: entry.module, address: entry.address.toString()
    }));
  return {secondaries: secondaries, buffer8: buffer8, primary: primary, imports: imports};
}

function egressStats() {
  const originalPlay = ptr(getEgressStat(9));
  const originalModule = originalPlay.isNull()
    ? null : Process.findModuleByAddress(originalPlay);
  return {
    targetSet: getEgressStat(0), hooked: getEgressStat(1), total: getEgressStat(2),
    authorized: getEgressStat(3), foreign: getEgressStat(4),
    modeViolation: getEgressStat(5), latched: getEgressStat(6),
    inFlight: getEgressStat(7), multiVtable: getEgressStat(8),
    originalPlay: originalPlay.toString(),
    originalProvider: originalModule === null ? null : originalModule.name
  };
}

const playDid = new NativeFunction(BASE.add(PLAY_DID_RVA), 'void', ['uint', 'float'], 'mscdecl');
const playWorldExplicit = new NativeFunction(
  BASE.add(PLAY_WORLD_EXPLICIT_RVA), 'void',
  ['uint', 'pointer', 'float', 'float', 'float'], 'mscdecl');
const playAmbientCenter = new NativeFunction(
  BASE.add(PLAY_AMBIENT_CENTER_RVA), 'void', ['uint', 'pointer', 'float'], 'mscdecl');
const createSound = new NativeFunction(
  BASE.add(CREATE_SOUND_RVA), 'void', ['uint'], 'mscdecl');
const destroySound = new NativeFunction(
  BASE.add(DESTROY_SOUND_RVA), 'void', ['uint'], 'mscdecl');
const getUiSoundTable = new NativeFunction(
  BASE.add(GET_UI_SOUND_TABLE_RVA), 'pointer', ['pointer'], 'thiscall');

function driveDeterministicClasses() {
  const player = BASE.add(PLAYER_OBJECT_RVA).readPointer();
  if (player.isNull()) throw new Error('live player pointer is null');
  const clientUi = BASE.add(CLIENT_UI_SYSTEM_RVA).readPointer();
  if (clientUi.isNull()) throw new Error('client UI system pointer is null');
  const soundTable = getUiSoundTable(clientUi);
  if (soundTable.isNull()) throw new Error('UI sound table is null');
  // Hidden-client boots do not deterministically preload a positional Wave. Balance
  // the client's public CreateSound/DestroySound refcount around one known retail DID
  // so the world entry always has a valid cache record to dispatch.
  createSound(CERT_WORLD_SOUND_DID);
  try {
    playWorldExplicit(CERT_WORLD_SOUND_DID, player, 1.0, 1.0, 1.0);
  } finally {
    destroySound(CERT_WORLD_SOUND_DID);
  }
  // The ambient public entry includes a probability gate. A bounded four-call
  // stimulus makes the inverse-stream class check independent of location and
  // weather while still exercising the production ambient entry and table.
  for (let index = 0; index < 4; index++) {
    playAmbientCenter(CERT_TYPED_SOUND, soundTable, 1.0);
  }
  return {
    player: player.toString(), uiSoundTable: soundTable.toString(),
    worldDid: CERT_WORLD_SOUND_DID, ambientAttempts: 4
  };
}

function driveOne(did, arrival) {
  const cursorBefore = BASE.add(CURSOR_RVA).readU32();
  playDid(did, 1.0);
  const cursorAfter = BASE.add(CURSOR_RVA).readU32();
  const admitted = cursorAfter !== cursorBefore;
  return {
    arrival: arrival,
    admitted: admitted,
    slot: admitted ? ((cursorAfter - 1) & 15) : null,
    cursorBefore: cursorBefore,
    cursorAfter: cursorAfter
  };
}

// #include _endscene.js

let phase = 0;
let completed = false;
let startedAt = 0;
let did = 0;
let stoppedBefore = 0;
let topology = null;
let beforeEgress = null;
let afterBurstEgress = null;
let burst = [];
let expiration = null;
let deterministicStimuli = null;

Interceptor.attach(resolveEndScene(), {
  onEnter() {
    if (completed) return;
    try {
      if (phase === 0) {
        did = findCertificationDid();
        deterministicStimuli = driveDeterministicClasses();
        stoppedBefore = stopRetailRing();
        topology = enumerateTopology();
        beforeEgress = egressStats();
        setCostProbe(20);
        burst = [];
        for (let arrival = 0; arrival < 20; arrival++) {
          burst.push(driveOne(did, arrival));
        }
        afterBurstEgress = egressStats();
        startedAt = Date.now();
        phase = 1;
        return;
      }
      if (phase === 1 && Date.now() - startedAt < 6000) return;

      const beforeResume = ringSnapshot();
      const expiredSlots = beforeResume.slots.filter(slot => !slot.playing).map(slot => slot.slot);
      const resumed = [driveOne(did, 20), driveOne(did, 21)];
      // Sixteen admitted burst voices plus the two certified resume arrivals exercise
      // only 18 direct COM calls. Fill the predeclared 20-sample sentinel lease with two
      // separately labeled, post-expiration admissions instead of depending on natural
      // client sounds to arrive during the wait.
      const costFill = [driveOne(did, 22), driveOne(did, 23)];
      const cost = {
        samples: getCostStat(0), requested: getCostStat(1),
        meanNs: getCostStat(2), maxNs: getCostStat(3)
      };
      setCostProbe(0);
      expiration = {
        waitedMs: Date.now() - startedAt,
        expiredSlots: expiredSlots,
        arrivals: resumed,
        costFill: costFill
      };
      completed = true;
      send({
        type: 'audio_p5_cert_result',
        ok: burst.length === 20,
        soundDid: did,
        deterministicStimuli: deterministicStimuli,
        stoppedBefore: stoppedBefore,
        burst: burst,
        admitted: burst.filter(entry => entry.admitted).length,
        denied: burst.filter(entry => !entry.admitted).length,
        expiration: expiration,
        ringAfter: ringSnapshot(),
        topology: topology,
        egressBefore: beforeEgress,
        egressAfterBurst: afterBurstEgress,
        egressAfter: egressStats(),
        sentinelCost: cost
      });
    } catch (e) {
      setCostProbe(0);
      completed = true;
      send({type: 'audio_p5_cert_error', error: String(e)});
    }
  }
});

send({type: 'audio_p5_cert_ready'});

rpc.exports = {
  cleanup() {
    setCostProbe(0);
    completed = true;
    return true;
  }
};
