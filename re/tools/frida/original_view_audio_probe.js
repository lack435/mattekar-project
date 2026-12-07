// original_view_audio_probe.js -- ADR 0022 P0 hidden-client audio probe.
//
// Selects one already-loaded, idle client sound buffer, plays it through the
// client's normal SoundManager leaf while the hosted window is synchronously
// hidden and unfocused, observes DirectSound playback/cursor progress, then
// stops and rewinds that probe buffer. No preference or persisted gain changes.
'use strict';

const IMAGE_BASE = Process.getModuleByName('acclient.exe').base;
const DEVICE_ACTIVE_APP_RVA = 0x438197;
const SOUND_DISABLED_RVA = 0x420074;
const SOUND_VOLUME_RVA = 0x420078;
const AMBIENT_DISABLED_RVA = 0x42007c;
const AMBIENT_VOLUME_RVA = 0x420080;
const INTERFACE_DISABLED_RVA = 0x420084;
const INTERFACE_VOLUME_RVA = 0x420088;
const ACTIVE_ONLY_RVA = 0x42008c;
const SOUND_REF_TABLE_RVA = 0x4704b0;
const SOUND_REF_BUCKETS_OFFSET = 96;
const SOUND_REF_BUCKET_COUNT_OFFSET = 104;
const SOUND_REF_COUNT_OFFSET = 108;
const ACTIVE_SOUND_RING_RVA = 0x470520;
const ACTIVE_SOUND_RING_COUNT = 16;
const PLAY_BUFFER_RVA = 0x150ad0;
const SET_PLAYER_POSITION_RVA = 0x150fd0;
const WM_SETFOCUS = 0x0007;
const WM_KILLFOCUS = 0x0008;
const WM_ACTIVATEAPP = 0x001c;
const DSBSTATUS_PLAYING = 0x00000001;
const DSBSTATUS_LOOPING = 0x00000004;

function exp(moduleName, exportName) {
  return Process.getModuleByName(moduleName).getExportByName(exportName);
}

const FindWindowW = new NativeFunction(
  exp('user32.dll', 'FindWindowW'), 'pointer', ['pointer', 'pointer'], 'stdcall');
const IsWindowVisible = new NativeFunction(
  exp('user32.dll', 'IsWindowVisible'), 'bool', ['pointer'], 'stdcall');
const GetForegroundWindow = new NativeFunction(
  exp('user32.dll', 'GetForegroundWindow'), 'pointer', [], 'stdcall');
const GetWindowRect = new NativeFunction(
  exp('user32.dll', 'GetWindowRect'), 'bool', ['pointer', 'pointer'], 'stdcall');
const DwmGetWindowAttribute = new NativeFunction(
  exp('dwmapi.dll', 'DwmGetWindowAttribute'), 'int32',
  ['pointer', 'uint', 'pointer', 'uint'], 'stdcall');
const ShowWindow = new NativeFunction(
  exp('user32.dll', 'ShowWindow'), 'bool', ['pointer', 'int'], 'stdcall');
const ShowWindowAsync = new NativeFunction(
  exp('user32.dll', 'ShowWindowAsync'), 'bool', ['pointer', 'int'], 'stdcall');
const SendMessageW = new NativeFunction(
  exp('user32.dll', 'SendMessageW'), 'int32',
  ['pointer', 'uint', 'uint', 'int32'], 'stdcall');
const PostMessageW = new NativeFunction(
  exp('user32.dll', 'PostMessageW'), 'bool',
  ['pointer', 'uint', 'uint', 'int32'], 'stdcall');

const hwnd = FindWindowW(Memory.allocUtf16String('Turbine Device Class'), ptr(0));
if (hwnd.isNull()) throw new Error('client render window not found');

function comMethod(object, slot, returnType, argumentTypes) {
  const address = object.readPointer().add(slot * Process.pointerSize).readPointer();
  return new NativeFunction(address, returnType,
    ['pointer'].concat(argumentTypes), 'stdcall');
}

function sampleBuffer(directSoundBuffer) {
  const statusOut = Memory.alloc(4);
  const playOut = Memory.alloc(4);
  const writeOut = Memory.alloc(4);
  const getStatus = comMethod(directSoundBuffer, 9, 'int32', ['pointer']);
  const getCurrentPosition = comMethod(directSoundBuffer, 4, 'int32',
    ['pointer', 'pointer']);
  const statusHr = getStatus(directSoundBuffer, statusOut);
  const positionHr = getCurrentPosition(directSoundBuffer, playOut, writeOut);
  const status = statusHr < 0 ? 0 : statusOut.readU32();
  return {
    statusHr: statusHr,
    positionHr: positionHr,
    status: status,
    playing: (status & DSBSTATUS_PLAYING) !== 0,
    looping: (status & DSBSTATUS_LOOPING) !== 0,
    playCursor: positionHr < 0 ? null : playOut.readU32(),
    writeCursor: positionHr < 0 ? null : writeOut.readU32()
  };
}

function sampleActiveRing() {
  const samples = [];
  for (let slot = 0; slot < ACTIVE_SOUND_RING_COUNT; slot++) {
    const record = IMAGE_BASE.add(ACTIVE_SOUND_RING_RVA + slot * 16);
    const soundBuf = record.readPointer();
    if (soundBuf.isNull()) continue;
    const directSoundBuffer = soundBuf.add(4).readPointer();
    if (directSoundBuffer.isNull()) continue;
    try {
      samples.push({
        slot: slot,
        soundBuf: soundBuf.toString(),
        directSoundBuffer: directSoundBuffer.toString(),
        soundDid: soundBuf.add(28).readU32(),
        priority: record.add(4).readFloat(),
        startTime: record.add(8).readDouble(),
        sample: sampleBuffer(directSoundBuffer)
      });
    } catch (e) {
      samples.push({slot: slot, soundBuf: soundBuf.toString(), error: String(e)});
    }
  }
  return samples;
}

function findIdleLoadedSound() {
  const table = IMAGE_BASE.add(SOUND_REF_TABLE_RVA);
  const buckets = table.add(SOUND_REF_BUCKETS_OFFSET).readPointer();
  const bucketCount = table.add(SOUND_REF_BUCKET_COUNT_OFFSET).readU32();
  if (buckets.isNull() || bucketCount === 0 || bucketCount > 100000) {
    throw new Error('invalid sound reference table');
  }
  let unloadedFallback = null;
  for (let i = 0; i < bucketCount; i++) {
    let soundRef = buckets.add(i * Process.pointerSize).readPointer();
    let depth = 0;
    while (!soundRef.isNull() && depth++ < 1000) {
      const soundBuf = soundRef.add(28).readPointer();
      if (!soundBuf.isNull()) {
        const directSoundBuffer = soundBuf.add(4).readPointer();
        if (directSoundBuffer.isNull() && unloadedFallback === null) {
          unloadedFallback = {
            soundRef: soundRef,
            soundBuf: soundBuf,
            directSoundBuffer: ptr(0),
            soundDid: soundRef.readU32(),
            before: null
          };
        }
        if (!directSoundBuffer.isNull()) {
          try {
            const sample = sampleBuffer(directSoundBuffer);
            if (!sample.playing) {
              return {
                soundRef: soundRef,
                soundBuf: soundBuf,
                directSoundBuffer: directSoundBuffer,
                soundDid: soundRef.readU32(),
                before: sample
              };
            }
          } catch (_) {}
        }
      }
      soundRef = soundRef.add(4).readPointer();
    }
  }
  if (unloadedFallback !== null) return unloadedFallback;
  throw new Error('no client sound buffer reference');
}

function windowState() {
  const foreground = GetForegroundWindow();
  const rect = Memory.alloc(16);
  const hasRect = GetWindowRect(hwnd, rect);
  const cloakedOut = Memory.alloc(4);
  cloakedOut.writeU32(0);
  const cloakHr = DwmGetWindowAttribute(hwnd, 14, cloakedOut, 4);
  return {
    hwnd: hwnd.toString(),
    visible: !!IsWindowVisible(hwnd),
    cloaked: cloakHr >= 0 && cloakedOut.readU32() !== 0,
    cloakHr: cloakHr,
    rect: hasRect ? {
      left: rect.readS32(), top: rect.add(4).readS32(),
      right: rect.add(8).readS32(), bottom: rect.add(12).readS32()
    } : null,
    foregroundWindow: foreground.toString(),
    isForeground: foreground.equals(hwnd),
    clientActiveAppFlag: IMAGE_BASE.add(DEVICE_ACTIVE_APP_RVA).readU8() !== 0
  };
}

function preferences() {
  return {
    soundDisabled: IMAGE_BASE.add(SOUND_DISABLED_RVA).readU8() !== 0,
    soundVolume: IMAGE_BASE.add(SOUND_VOLUME_RVA).readFloat(),
    ambientSoundDisabled: IMAGE_BASE.add(AMBIENT_DISABLED_RVA).readU8() !== 0,
    ambientVolume: IMAGE_BASE.add(AMBIENT_VOLUME_RVA).readFloat(),
    interfaceSoundDisabled: IMAGE_BASE.add(INTERFACE_DISABLED_RVA).readU8() !== 0,
    interfaceVolume: IMAGE_BASE.add(INTERFACE_VOLUME_RVA).readFloat(),
    playOnlyWhenActive: IMAGE_BASE.add(ACTIVE_ONLY_RVA).readU8() !== 0
  };
}

let target = null;
let beforeWindow = null;
let beforePreferences = null;
let hiddenWindow = null;
let hiddenAtEnd = null;
let positionTicks = 0;
let stimulusSent = false;
let ringBefore = [];
let ringAfterCall = [];
const ringSamples = [];
let sampleIndex = 0;
const sampleDelays = [100, 250, 500, 1000];
let phase = 0;
let startedAtMs = 0;
let restoredAtMs = 0;
let finished = false;
let evaluation = null;
let ownedProbeBuffer = ptr(0);

Interceptor.attach(IMAGE_BASE.add(SET_PLAYER_POSITION_RVA), {
  onEnter() { positionTicks++; }
});

const playBuffer = new NativeFunction(IMAGE_BASE.add(PLAY_BUFFER_RVA),
  'void', ['pointer', 'int', 'int']);

function restoreWindow(asyncOnly) {
  if (beforeWindow === null) return true;
  let queued = true;
  if (asyncOnly) {
    queued = !!ShowWindowAsync(hwnd, beforeWindow.visible ? 8 : 0);
  } else {
    ShowWindow(hwnd, beforeWindow.visible ? 8 : 0);
  }
  if (beforeWindow.clientActiveAppFlag) {
    if (asyncOnly) {
      queued = !!PostMessageW(hwnd, WM_ACTIVATEAPP, 1, 0) && queued;
      queued = !!PostMessageW(hwnd, WM_SETFOCUS, 0, 0) && queued;
    } else {
      SendMessageW(hwnd, WM_ACTIVATEAPP, 1, 0);
      SendMessageW(hwnd, WM_SETFOCUS, 0, 0);
    }
  } else {
    if (asyncOnly) {
      queued = !!PostMessageW(hwnd, WM_KILLFOCUS, 0, 0) && queued;
      queued = !!PostMessageW(hwnd, WM_ACTIVATEAPP, 0, 0) && queued;
    } else {
      SendMessageW(hwnd, WM_KILLFOCUS, 0, 0);
      SendMessageW(hwnd, WM_ACTIVATEAPP, 0, 0);
    }
  }
  return queued;
}

function validSample(entry) {
  return entry !== undefined && entry.sample !== undefined && entry.sample !== null &&
    entry.sample.statusHr >= 0 && entry.sample.positionHr >= 0;
}

function adoptProbeBuffer(buffer) {
  if (buffer.isNull() || buffer.equals(ownedProbeBuffer)) return;
  comMethod(buffer, 1, 'uint', [])(buffer);
  if (!ownedProbeBuffer.isNull()) {
    comMethod(ownedProbeBuffer, 2, 'uint', [])(ownedProbeBuffer);
  }
  ownedProbeBuffer = buffer;
}

function adoptProbeBufferFromRing(ring) {
  if (target === null) return;
  const entry = ring.find(candidate => validSample(candidate) &&
    candidate.soundBuf === target.soundBuf.toString());
  if (entry !== undefined) adoptProbeBuffer(ptr(entry.directSoundBuffer));
}

function stopAndReleaseProbeBuffer() {
  // Cleanup is deliberately valid from the RPC path as well as EndScene. The
  // retained AddRef makes this DirectSound interface independent of the
  // client-owned sound table/ring, which the RPC path never reads. Frida
  // serializes JavaScript callbacks, so ownership cannot change while these
  // interface-only Stop/rewind/Release calls execute. This bounded exception is
  // required because DirectSound playback can continue while EndScene is stalled.
  if (ownedProbeBuffer.isNull()) return {stopHr: -1, rewindHr: -1};
  const buffer = ownedProbeBuffer;
  let stopHr = -1;
  let rewindHr = -1;
  try {
    stopHr = comMethod(buffer, 18, 'int32', [])(buffer);
    rewindHr = comMethod(buffer, 13, 'int32', ['uint'])(buffer, 0);
    return {stopHr: stopHr, rewindHr: rewindHr};
  } finally {
    try {
      comMethod(buffer, 2, 'uint', [])(buffer);
    } finally {
      ownedProbeBuffer = ptr(0);
    }
  }
}

// #include _endscene.js

const endScene = resolveEndScene();
Interceptor.attach(endScene, {
  onEnter() {
    if (finished) return;
    try {
      if (phase === 0) {
        // Every mutable client pointer and COM call is discovered and consumed
        // on the client's render thread, where the sound tables are updated.
        target = findIdleLoadedSound();
        beforeWindow = windowState();
        beforePreferences = preferences();
        ringBefore = sampleActiveRing();
        if (target.directSoundBuffer.isNull() || !validSample({sample: target.before})) {
          finished = true;
          send({
            type: 'original_view_audio_result',
            ok: false,
            blocker: 'audio_device_unavailable',
            audioDeviceObserved: false,
            windowBefore: beforeWindow,
            preferencesBefore: beforePreferences,
            soundDid: target.soundDid,
            targetBefore: target.before
          });
          return;
        }
        adoptProbeBuffer(target.directSoundBuffer);
        SendMessageW(hwnd, WM_KILLFOCUS, 0, 0);
        SendMessageW(hwnd, WM_ACTIVATEAPP, 0, 0);
        ShowWindow(hwnd, 0);
        hiddenWindow = windowState();
        stimulusSent = true;
        playBuffer(target.soundRef, 0, 0);
        ringAfterCall = sampleActiveRing();
        adoptProbeBufferFromRing(ringAfterCall);
        startedAtMs = Date.now();
        phase = 1;
        return;
      }

      if (phase === 1) {
        const elapsed = Date.now() - startedAtMs;
        while (sampleIndex < sampleDelays.length &&
            elapsed >= sampleDelays[sampleIndex]) {
          const ring = sampleActiveRing();
          adoptProbeBufferFromRing(ring);
          ringSamples.push({atMs: sampleDelays[sampleIndex], ring: ring});
          sampleIndex++;
        }
        if (elapsed < 1500) return;

        hiddenAtEnd = windowState();
        const ringNow = sampleActiveRing();
        const beforeBuffers = new Set(ringBefore.map(entry => entry.directSoundBuffer));
        const targetBuffer = target.directSoundBuffer.toString();
        let probeEntry = ringNow.find(entry => validSample(entry) &&
          entry.sample.playing && entry.directSoundBuffer === targetBuffer);
        if (probeEntry === undefined) {
          probeEntry = ringNow.find(entry => validSample(entry) && entry.sample.playing &&
            !beforeBuffers.has(entry.directSoundBuffer));
        }
        if (probeEntry !== undefined) {
          adoptProbeBuffer(ptr(probeEntry.directSoundBuffer));
        }
        const restoreResult = stopAndReleaseProbeBuffer();
        const stopHr = restoreResult.stopHr;
        const rewindHr = restoreResult.rewindHr;
        const firstEntry = [ringAfterCall].concat(ringSamples.map(s => s.ring))
          .map(ring => ring.find(entry => probeEntry !== undefined && validSample(entry) &&
            entry.directSoundBuffer === probeEntry.directSoundBuffer))
          .find(entry => entry !== undefined);
        const progressed = probeEntry !== undefined && firstEntry !== undefined &&
          firstEntry.sample.playCursor !== probeEntry.sample.playCursor;
        evaluation = {probeEntry, progressed, stopHr, rewindHr};
        restoreWindow();
        restoredAtMs = Date.now();
        phase = 2;
        return;
      }

      if (Date.now() - restoredAtMs < 300) return;
      const restoredWindow = windowState();
      const afterPreferences = preferences();
      const probeEntry = evaluation.probeEntry;
      const audioDeviceObserved = target.before.statusHr >= 0 &&
        target.before.positionHr >= 0;
      let blocker = null;
      if (!audioDeviceObserved) blocker = 'audio_device_unavailable';
      else if (probeEntry === undefined) blocker = 'playback_did_not_start';
      else if (!evaluation.progressed) blocker = 'play_cursor_did_not_progress';
      else if (positionTicks === 0) blocker = 'client_audio_tick_did_not_run';
      else if (evaluation.stopHr < 0 || evaluation.rewindHr < 0) {
        blocker = 'probe_buffer_restore_failed';
      }
      finished = true;
      send({
        type: 'original_view_audio_result',
        ok: stimulusSent && probeEntry !== undefined &&
          !hiddenWindow.visible && !hiddenWindow.clientActiveAppFlag &&
          probeEntry.sample.playing && evaluation.progressed && positionTicks > 0 &&
          JSON.stringify(beforePreferences) === JSON.stringify(afterPreferences) &&
          restoredWindow.visible === beforeWindow.visible &&
          restoredWindow.clientActiveAppFlag === beforeWindow.clientActiveAppFlag &&
          evaluation.stopHr >= 0 && evaluation.rewindHr >= 0,
        intervalMs: 1500,
        blocker: blocker,
        audioDeviceObserved: audioDeviceObserved,
        windowBefore: beforeWindow,
        windowHidden: hiddenWindow,
        windowHiddenAtEnd: hiddenAtEnd,
        windowRestored: restoredWindow,
        preferencesBefore: beforePreferences,
        preferencesAfter: afterPreferences,
        soundRefCount: IMAGE_BASE.add(SOUND_REF_TABLE_RVA +
          SOUND_REF_COUNT_OFFSET).readU32(),
        soundDid: target.soundDid,
        soundRef: target.soundRef.toString(),
        soundBuf: target.soundBuf.toString(),
        probeActiveBuffer: probeEntry || null,
        positionTicks: positionTicks,
        ringBefore: ringBefore,
        ringAfterCall: ringAfterCall,
        ringSamples: ringSamples,
        playCursorProgressed: evaluation.progressed,
        stopHr: evaluation.stopHr,
        rewindHr: evaluation.rewindHr
      });
    } catch (e) {
      try { stopAndReleaseProbeBuffer(); } catch (_) {}
      restoreWindow();
      finished = true;
      send({type: 'original_view_audio_error', error: String(e)});
    }
  }
});

send({
  type: 'original_view_audio_ready',
  endScene: endScene.toString(),
  note: 'mutable sound inspection starts on the render thread'
});

rpc.exports = {
  cleanup() {
    // Do not traverse target-owned audio structures here. Only the retained
    // DirectSound interface may be touched off the client render thread.
    try {
      stopAndReleaseProbeBuffer();
      // The RPC thread must not synchronously enter the client WndProc. Queue
      // visibility/focus restoration so cleanup remains bounded if EndScene or
      // the window thread is stalled; queued Win32 messages outlive this script.
      return restoreWindow(true);
    } finally {
      finished = true;
    }
  }
};
