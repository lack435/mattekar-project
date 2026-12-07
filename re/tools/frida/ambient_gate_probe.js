// ambient_gate_probe.js -- prototype for the scene harness's ambient opt-in (#7255).
//
// Retail's ambient manager checks the "Ambient Sound Disabled" enable flag (0x82007c, 0 blocks)
// in three places before anything reaches SoundManager_PlayAmbientSound, which the bridge
// hooks: Ambient_AddSound, Ambient_UseTime and Ambient_UpdatePlayQueue. This probe opens the
// flag only for the duration of each of those calls (restoring the observed value on return,
// so a preference Save never sees it changed) and counts what reaches the ambient play entries.
//
// Reports: each hook point's prologue bytes (for the bridge's MinHook port), the gate's value
// at start, call counts per hook point, and the ambient play entries reached while open.
'use strict';

const ac = Process.getModuleByName('acclient.exe');
const GATE = ac.base.add(0x42007c);  // VA 0x82007c
const HOOKS = [
  ['Ambient_AddSound', 0x152230],
  ['Ambient_UseTime', 0x1524A0],
  ['Ambient_UpdatePlayQueue', 0x152670],
];
const PLAYS = [
  ['PlayAmbientSound', 0x151430],
  ['PlayAmbientSoundFromCenter', 0x1514C0],
];

function codeLooksSane(addr) {
  const b = addr.readU8();
  return b !== 0x00 && b !== 0xCC && b !== 0xFF;
}

function hex(addr, n) {
  return Array.from(new Uint8Array(addr.readByteArray(n)))
    .map((b) => b.toString(16).padStart(2, '0')).join(' ');
}

const prologues = {};
for (const [name, rva] of HOOKS.concat(PLAYS)) {
  const addr = ac.base.add(rva);
  if (!codeLooksSane(addr)) {
    // Install nothing on an unexpected build.
    send({ kind: 'refused', name, prologue: hex(addr, 8) });
    throw new Error(name + ' has an invalid prologue at ' + addr);
  }
  prologues[name] = hex(addr, 8);
}

const gateAtStart = GATE.readU8();
const calls = {};
const plays = {};
const soundIds = {};
let depth = 0;
let saved = 0;

for (const [name, rva] of HOOKS) {
  calls[name] = 0;
  Interceptor.attach(ac.base.add(rva), {
    onEnter() {
      calls[name] += 1;
      if (depth === 0) {
        saved = GATE.readU8();
        GATE.writeU8(1);
      }
      depth += 1;
    },
    onLeave() {
      depth -= 1;
      if (depth === 0) {
        GATE.writeU8(saved);
      }
    },
  });
}

for (const [name, rva] of PLAYS) {
  plays[name] = 0;
  Interceptor.attach(ac.base.add(rva), {
    onEnter(args) {
      plays[name] += 1;
      // cdecl (SoundType, CSoundTable*, ...): the sound type is the first argument.
      const type = args[0].toUInt32();
      const key = name + ':' + type.toString(16);
      soundIds[key] = (soundIds[key] || 0) + 1;
    },
  });
}

send({ kind: 'armed', gate_at_start: gateAtStart, prologues });

setInterval(() => {
  send({ kind: 'tick', gate_now: GATE.readU8(), depth, calls, plays, sound_types: soundIds });
}, 5000);
