// Apply one AC-authored outdoor lighting phase for deterministic visual capture.
//
// This changes the client clock phase and then asks the client's own region and
// landscape code for the corresponding lighting. It does not invent sun or
// ambient values. restore() invalidates the temporary day origin and forces the
// normal GameTime/LScape path to rebuild the current real state.
'use strict';

// #include _endscene.js

const BASE = Process.getModuleByName('acclient.exe').base;
const GAMETIME_RVA = 0x4ee9c8;
const CUR_TIME_RVA = 0x4379a8;
const REGION_RVA = 0x44247c;
const SMARTBOX_RVA = 0x43da58;
const NEXT_UPDATE_RVA = 0x442798;
const NEXT_LIGHT_RVA = 0x4427a0;
const DAYLIGHT_MODE_RVA = 0x4427a8;
const SB_LSCAPE = 176;

const getLighting = new NativeFunction(BASE.add(0xff440), 'int',
  ['pointer', 'float', 'pointer', 'pointer', 'pointer', 'pointer'], 'thiscall');
const setDayLight = new NativeFunction(BASE.add(0x105f30), 'void',
  ['pointer', 'float', 'uint32', 'pointer', 'uint32'], 'thiscall');

let pending = null;
let pumpError = 'EndScene not resolved';
let endSceneAddress = null;

function getWorld() {
  const gameTime = BASE.add(GAMETIME_RVA).readPointer();
  const region = BASE.add(REGION_RVA).readPointer();
  const smartBox = BASE.add(SMARTBOX_RVA).readPointer();
  if (gameTime.isNull() || region.isNull() || smartBox.isNull()) {
    throw new Error('client world is not initialized');
  }
  const lscape = smartBox.add(SB_LSCAPE).readPointer();
  if (lscape.isNull()) throw new Error('LScape is not initialized');
  return {gameTime, region, lscape};
}

function forceRecompute() {
  BASE.add(NEXT_UPDATE_RVA).writeDouble(0);
  BASE.add(NEXT_LIGHT_RVA).writeDouble(0);
}

function applyPhase(phase) {
  const world = getWorld();
  const dayLength = world.gameTime.add(0x0c).readFloat();
  const effectiveNow = (BASE.add(CUR_TIME_RVA).readDouble() +
    world.gameTime.add(0x78).readDouble() +
    world.gameTime.add(0x80).readDouble());
  world.gameTime.add(0x50).writeDouble(effectiveNow - phase * dayLength);
  world.gameTime.add(0x58).writeDouble(0);
  forceRecompute();

  const level = Memory.alloc(4);
  const ambient = Memory.alloc(4);
  const direction = Memory.alloc(12);
  const sun = Memory.alloc(4);
  const ok = getLighting(world.region, phase, level, ambient, direction, sun);
  if (ok !== 1) throw new Error('CRegionDesc::GetLighting returned ' + ok);

  // SetDayLight ignores its direction in interpolation mode. Immediate mode is
  // required so it rebuilds composed object lights and terrain vertex lighting.
  BASE.add(DAYLIGHT_MODE_RVA).writeU8(0);
  setDayLight(world.lscape, level.readFloat(), ambient.readU32(), direction,
    sun.readU32());
  send({
    type: 'phase_applied',
    phase,
    dayLength,
    effectiveNow,
    timeOfDayBegin: world.gameTime.add(0x50).readDouble(),
    level: level.readFloat(),
    ambient: '0x' + ambient.readU32().toString(16),
    sunDirection: [
      direction.readFloat(),
      direction.add(4).readFloat(),
      direction.add(8).readFloat()
    ],
    sun: '0x' + sun.readU32().toString(16)
  });
}

function restorePhase() {
  const world = getWorld();
  world.gameTime.add(0x50).writeDouble(-1);
  world.gameTime.add(0x58).writeDouble(0);
  forceRecompute();
  BASE.add(DAYLIGHT_MODE_RVA).writeU8(1);
}

try {
  endSceneAddress = resolveEndScene();
  Interceptor.attach(endSceneAddress, {
    onEnter() {
      if (pending === null) return;
      const job = pending;
      pending = null;
      try {
        if (job.kind === 'restore') {
          restorePhase();
          // LScape::UseTime runs on the following frame. Confirm only after
          // giving that normal client path a full tick to consume the reset.
          pending = {kind: 'restore_confirm'};
        } else if (job.kind === 'restore_confirm') {
          send({type: 'phase_restored'});
        } else {
          applyPhase(job.phase);
        }
      } catch (e) {
        send({type: 'phase_error', error: String(e)});
      }
    }
  });
  pumpError = null;
  send({type: 'pump', ok: true, endScene: endSceneAddress.toString(),
    rva: endSceneRva(endSceneAddress)});
} catch (e) {
  pumpError = String(e && e.message ? e.message : e);
  send({type: 'pump', ok: false, error: pumpError});
}

rpc.exports = {
  applyphase(phase) {
    if (pumpError !== null) return {ok: false, error: pumpError};
    if (pending !== null) return {ok: false, error: 'a phase job is already pending'};
    if (typeof phase !== 'number' || !Number.isFinite(phase) ||
        phase < 0 || phase >= 1) {
      return {ok: false, error: 'phase must be finite and within [0,1)'};
    }
    pending = {kind: 'apply', phase};
    return {ok: true, endScene: endSceneAddress.toString(),
      rva: endSceneRva(endSceneAddress)};
  },
  restore() {
    if (pumpError !== null) return {ok: false, error: pumpError};
    if (pending !== null) return {ok: false, error: 'a phase job is already pending'};
    pending = {kind: 'restore'};
    return {ok: true, endScene: endSceneAddress.toString(),
      rva: endSceneRva(endSceneAddress)};
  }
};
