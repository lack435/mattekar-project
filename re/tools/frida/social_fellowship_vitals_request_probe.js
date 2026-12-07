// social_fellowship_vitals_request_probe.js -- #2401 fellow-vitals staleness proof.
//
// ACE (like retail) sends FellowshipUpdateFellow vitals only to a fellow whose
// server-side FellowshipPanelOpen flag is set, and only the retail fellowship
// pane sets it (gmFellowshipUI::OnVisibilityChanged ->
// CM_Fellowship::Event_UpdateRequest(visible)). Mattekar never shows that pane,
// so the record is never refreshed. This probe, on one client:
//   1. creates a single-member fellowship (if none is active);
//   2. changes the player's own health with the flag off (expect no change);
//   3. calls Event_UpdateRequest(1);
//   4. changes the health again and heals (expect the record to follow).
// It reports every change of the local member's record. Run it through
// ac-bridge run_frida_probe (collect_seconds >= 20) on the disposable test
// character.
'use strict';

// #include _endscene.js

const MOD = Process.getModuleByName('acclient.exe');
const BASE = MOD.base;
const RVA = {
  getFellowshipSystem: 0x169e30,
  pstringCtor: 0x08c3e0,
  pstringDtor: 0x1abb30,
  eventCreate: 0x2a7700,
  eventUpdateRequest: 0x2a72e0,
  getCommunication: 0x16f230,
  onChatCommand: 0x1821a0,
  pstringCtorW: 0x2730,
  pstringDtorW: 0x11b0,
};

const fGetFellowshipSystem = new NativeFunction(
  BASE.add(RVA.getFellowshipSystem), 'pointer', [], 'mscdecl');
const fPStringCtor = new NativeFunction(
  BASE.add(RVA.pstringCtor), 'pointer', ['pointer', 'pointer'], 'thiscall');
const fPStringDtor = new NativeFunction(
  BASE.add(RVA.pstringDtor), 'void', ['pointer'], 'thiscall');
const fEventCreate = new NativeFunction(
  BASE.add(RVA.eventCreate), 'int', ['pointer', 'uint32'], 'mscdecl');
const fEventUpdateRequest = new NativeFunction(
  BASE.add(RVA.eventUpdateRequest), 'int', ['int'], 'mscdecl');
const fGetCommunication = new NativeFunction(
  BASE.add(RVA.getCommunication), 'pointer', [], 'mscdecl');
const fOnChatCommand = new NativeFunction(
  BASE.add(RVA.onChatCommand), 'int', ['pointer', 'pointer', 'int'], 'thiscall');
const fPStringCtorW = new NativeFunction(
  BASE.add(RVA.pstringCtorW), 'void', ['pointer', 'pointer'], 'thiscall');
const fPStringDtorW = new NativeFunction(
  BASE.add(RVA.pstringDtorW), 'void', ['pointer'], 'thiscall');

function chat(text) {
  const communication = fGetCommunication();
  if (communication.isNull()) throw new Error('communication system is null');
  const pstring = Memory.alloc(Process.pointerSize);
  pstring.writePointer(NULL);
  fPStringCtorW(pstring, Memory.allocUtf16String(text));
  try {
    return fOnChatCommand(communication, pstring, 0) | 0;
  } finally {
    fPStringDtorW(pstring);
  }
}

function activeFellowship() {
  const system = fGetFellowshipSystem();
  if (system.isNull()) return NULL;
  return system.add(0x10).readPointer();
}

function readMembers() {
  const fellowship = activeFellowship();
  if (fellowship.isNull()) return null;
  const buckets = fellowship.add(0x0c).readPointer();
  const bucketCount = fellowship.add(0x10).readU32();
  const out = [];
  for (let bucket = 0; bucket < bucketCount && bucket < 64; bucket++) {
    let node = buckets.add(bucket * 4).readPointer();
    while (!node.isNull() && out.length < 9) {
      const fellow = node.add(4);
      out.push({
        id: '0x' + node.readU32().toString(16),
        health: fellow.add(0x24).readU32() + '/' + fellow.add(0x18).readU32(),
        stamina: fellow.add(0x28).readU32() + '/' + fellow.add(0x1c).readU32(),
        mana: fellow.add(0x2c).readU32() + '/' + fellow.add(0x20).readU32(),
      });
      node = node.add(0x34).readPointer();
    }
  }
  return out;
}

function createFellowship() {
  const value = Memory.alloc(Process.pointerSize);
  value.writePointer(NULL);
  try {
    fPStringCtor(value, Memory.allocUtf8String('VitalsProbe'));
    return fEventCreate(value, 0) & 0xff;
  } finally {
    if (!value.readPointer().isNull()) fPStringDtor(value);
  }
}

const STEPS = [
  { at_ms: 0, name: 'create', run: () => (activeFellowship().isNull() ? createFellowship() : 'already') },
  { at_ms: 3000, name: 'sethealth_panel_closed', run: () => chat('@sethealth 30') },
  { at_ms: 7000, name: 'update_request_open', run: () => fEventUpdateRequest(1) & 0xff },
  { at_ms: 10000, name: 'sethealth_panel_open', run: () => chat('@sethealth 60') },
  { at_ms: 14000, name: 'heal_panel_open', run: () => chat('@heal') },
];

let startMs = 0;
let nextStep = 0;
let lastSample = 0;
let lastJson = '';

try {
  const endScene = resolveEndScene();
  Interceptor.attach(endScene, {
    onEnter() {
      const now = Date.now();
      if (startMs === 0) startMs = now;
      const elapsed = now - startMs;
      if (nextStep < STEPS.length && elapsed >= STEPS[nextStep].at_ms) {
        const step = STEPS[nextStep++];
        try {
          send({ type: 'step', name: step.name, elapsed_ms: elapsed, result: step.run() });
        } catch (error) {
          send({ type: 'step_error', name: step.name, error: String(error) });
        }
      }
      if (now - lastSample < 250) return;
      lastSample = now;
      try {
        const json = JSON.stringify(readMembers());
        if (json !== lastJson) {
          lastJson = json;
          send({ type: 'record', elapsed_ms: elapsed, members: JSON.parse(json) });
        }
      } catch (error) {
        send({ type: 'read_error', error: String(error) });
      }
    },
  });
  send({ type: 'ready', end_scene: endScene.toString() });
} catch (error) {
  send({ type: 'error', error: String(error && error.stack ? error.stack : error) });
}
