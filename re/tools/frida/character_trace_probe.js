// character_trace_probe.js -- bounded ADR 0032 P0 Classic motion trace.
//
// Read-only sequence sampling is combined with the client's own OnChatCommand
// path so one Frida resident can issue server-authoritative @animation commands
// without evicting the probe. The commands enqueue normal ACE broadcast motions;
// this probe does not call an animation leaf or write CSequence state directly.
'use strict';

const m = Process.getModuleByName('acclient.exe');
const PLAYER_PP = m.base.add(0x444D68);

const P_OBJECT_ID = 8;
const P_PART_ARRAY = 16;
const P_MOVEMENT_MGR = 196;
const PA_SEQUENCE = 8;
const SEQ_FIRST_CYCLIC = 0x0c;
const SEQ_FRAME_NUMBER = 0x30;
const SEQ_CURR_ANIM = 0x38;
const SEQ_PLACEMENT_ID = 0x40;
const NODE_NEXT = 0x04;
const NODE_PREV = 0x08;
const NODE_ANIM = 0x0c;
const NODE_FRAMERATE = 0x10;
const NODE_LOW_FRAME = 0x14;
const NODE_HIGH_FRAME = 0x18;
const ANIM_DID = 0x28;
const ANIM_NUM_FRAMES = 0x48;

const FUNCS = {
  GetCommunication: 0x16F230,
  OnChatCommand: 0x1821A0,
  PStringCtorW: 0x2730,
  PStringDtorW: 0x11B0,
  SendToWeenie: 0x1473D0,
};

const ORDER_MAGIC = 0xF7B1;
const ORDER_HDR_LEN = 8;
const OP_TALK = 0x15;
const START_MS = Date.now();

const SCENARIOS = globalThis.MATTEKAR_TRACE_SCENARIOS || [
  { at_ms: 1000, id: 'locomotion-walk', command: '@animation WalkForward' },
  { at_ms: 3500, id: 'locomotion-run', command: '@animation RunForward' },
  { at_ms: 6000, id: 'action-wave-first', command: '@animation Wave' },
  { at_ms: 9000, id: 'action-wave-repeat', command: '@animation Wave' },
  { at_ms: 12000, id: 'cast-motion', command: '@animation MagicBlast' },
  { at_ms: 15000, id: 'hit-reaction', command: '@animation StaggerBackward' },
  { at_ms: 18000, id: 'death-motion', command: '@animation Dead' },
  { at_ms: 21500, id: 'activation-motion', command: '@animation EnterPortal' },
  { at_ms: 24500, id: 'default-ready', command: '@animation Ready' },
];

function readPointer(p, off) {
  try { return p.add(off).readPointer(); } catch (e) { return null; }
}

function readU32(p, off) {
  try { return p.add(off).readU32() >>> 0; } catch (e) { return null; }
}

function readS32(p, off) {
  try { return p.add(off).readS32(); } catch (e) { return null; }
}

function readFloat(p, off) {
  try { return p.add(off).readFloat(); } catch (e) { return null; }
}

function readDouble(p, off) {
  try { return p.add(off).readDouble(); } catch (e) { return null; }
}

function hex(v) {
  return v === null ? null : '0x' + (v >>> 0).toString(16).padStart(8, '0');
}

function snapshot() {
  const player = readPointer(PLAYER_PP, 0);
  if (!player || player.isNull()) return { valid: false, reason: 'no-player' };
  const pa = readPointer(player, P_PART_ARRAY);
  if (!pa || pa.isNull()) return { valid: false, reason: 'no-part-array' };

  const seq = pa.add(PA_SEQUENCE);
  const node = readPointer(seq, SEQ_CURR_ANIM);
  const firstCyclic = readPointer(seq, SEQ_FIRST_CYCLIC);
  let style = null;
  let forward = null;
  const mm = readPointer(player, P_MOVEMENT_MGR);
  if (mm && !mm.isNull()) {
    const mi = readPointer(mm, 0);
    if (mi && !mi.isNull()) {
      const phys = readPointer(mi, 8);
      if (phys && phys.equals(player)) {
        style = readU32(mi, 72);
        forward = readU32(mi, 76);
      }
    }
  }

  const out = {
    valid: true,
    elapsed_ms: Date.now() - START_MS,
    object_id: hex(readU32(player, P_OBJECT_ID)),
    node: node && !node.isNull() ? node.toString() : null,
    frame: readDouble(seq, SEQ_FRAME_NUMBER),
    placement_id: hex(readU32(seq, SEQ_PLACEMENT_ID)),
    style: hex(style),
    forward: hex(forward),
  };
  if (!node || node.isNull()) return out;

  const anim = readPointer(node, NODE_ANIM);
  const did = anim && !anim.isNull() ? readU32(anim, ANIM_DID) : null;
  const numFrames = anim && !anim.isNull() ? readU32(anim, ANIM_NUM_FRAMES) : null;
  const rate = readFloat(node, NODE_FRAMERATE);
  const low = readS32(node, NODE_LOW_FRAME);
  const high = readS32(node, NODE_HIGH_FRAME);
  const next = readPointer(node, NODE_NEXT);
  const prev = readPointer(node, NODE_PREV);
  out.next = next && !next.isNull() ? next.toString() : null;
  out.prev = prev && !prev.isNull() ? prev.toString() : null;
  out.animation_did = hex(did);
  out.num_frames = numFrames;
  out.framerate = rate;
  out.low_frame = low;
  out.high_frame = high;
  out.is_cyclic = !!(firstCyclic && !firstCyclic.isNull() && firstCyclic.equals(node));
  out.sane = did !== null && (did >>> 24) === 0x03
    && numFrames !== null && numFrames > 0 && numFrames < 100000
    && out.frame !== null && Number.isFinite(out.frame)
    && rate !== null && Number.isFinite(rate) && Math.abs(rate) < 10000
    && low !== null && high !== null;
  return out;
}

const fGetComm = new NativeFunction(
  m.base.add(FUNCS.GetCommunication), 'pointer', [], 'mscdecl');
const fOnChatCommand = new NativeFunction(
  m.base.add(FUNCS.OnChatCommand), 'int', ['pointer', 'pointer', 'int'], 'thiscall');
const fPStringCtorW = new NativeFunction(
  m.base.add(FUNCS.PStringCtorW), 'void', ['pointer', 'pointer'], 'thiscall');
const fPStringDtorW = new NativeFunction(
  m.base.add(FUNCS.PStringDtorW), 'void', ['pointer'], 'thiscall');

const pending = [];
function onMainThread(fn) {
  pending.push(fn);
}

// NEVER hardcode a d3d9.dll RVA here. The MCP script loader expands this
// shared Decal-safe runtime resolver before the probe is loaded.
// #include _endscene.js

function drainPending() {
  while (pending.length) {
    const job = pending.shift();
    try { job(); } catch (e) { send({ type: 'command-error', error: String(e) }); }
  }
}

let fOrigEndScene = null;
const endSceneCb = new NativeCallback(function (device) {
  drainPending();
  return fOrigEndScene ? fOrigEndScene(device) : 0;
}, 'int', ['pointer'], 'stdcall');

let pumpError = 'EndScene not resolved';
try {
  const addr = resolveEndScene();
  const original = Interceptor.replaceFast(addr, endSceneCb);
  fOrigEndScene = new NativeFunction(original, 'int', ['pointer'], 'stdcall');
  pumpError = null;
  send({ type: 'pump', ok: true, rva: endSceneRva(addr) });
} catch (e) {
  pumpError = String(e && e.message ? e.message : e);
  send({ type: 'pump', ok: false, error: pumpError });
}

Interceptor.attach(m.base.add(FUNCS.SendToWeenie), {
  onEnter(args) {
    const blob = args[0];
    const len = args[1].toUInt32();
    if (blob.isNull() || len < ORDER_HDR_LEN + 4 || len > 65536) return;
    if ((blob.readU32() >>> 0) !== ORDER_MAGIC) return;
    const opcode = blob.add(ORDER_HDR_LEN).readU32() >>> 0;
    if (opcode !== OP_TALK) return;
    let text = null;
    try {
      const p = blob.add(ORDER_HDR_LEN + 4);
      const slen = p.readU16();
      if (slen > 0 && slen <= len) text = p.add(2).readUtf8String(slen);
    } catch (e) { /* best-effort proof only */ }
    send({ type: 'talk-sent', elapsed_ms: Date.now() - START_MS, opcode, text });
  },
});

function sendCommand(scenario) {
  if (pumpError !== null) {
    send({
      type: 'command-error',
      elapsed_ms: Date.now() - START_MS,
      id: scenario.id,
      error: 'no main-thread pump: ' + pumpError,
    });
    return;
  }
  onMainThread(() => {
    const ccs = fGetComm();
    if (ccs.isNull()) throw new Error('communication system is null');
    const wide = Memory.allocUtf16String(scenario.command);
    const pstr = Memory.alloc(Process.pointerSize);
    pstr.writePointer(NULL);
    fPStringCtorW(pstr, wide);
    let ret = 0;
    try {
      ret = fOnChatCommand(ccs, pstr, 0) | 0;
    } finally {
      fPStringDtorW(pstr);
    }
    send({
      type: 'scenario-command',
      elapsed_ms: Date.now() - START_MS,
      id: scenario.id,
      command: scenario.command,
      client_result: ret,
    });
  });
}

let lastSignature = '';
let lastCursorAt = 0;
let sample = 0;
const sampleTimer = setInterval(() => {
  const current = snapshot();
  const signature = JSON.stringify({
    valid: current.valid,
    node: current.node,
    animation_did: current.animation_did,
    framerate: current.framerate,
    low_frame: current.low_frame,
    high_frame: current.high_frame,
    is_cyclic: current.is_cyclic,
    style: current.style,
    forward: current.forward,
  });
  const now = Date.now();
  if (signature !== lastSignature || now - lastCursorAt >= 125) {
    current.sample = sample++;
    current.sample_reason = signature !== lastSignature ? 'node-change' : 'cursor';
    send({ type: 'sequence', data: current });
    lastSignature = signature;
    lastCursorAt = now;
  }
}, 16);

for (const scenario of SCENARIOS) {
  setTimeout(() => sendCommand(scenario), scenario.at_ms);
}

send({
  type: 'ready',
  scenarios: SCENARIOS,
  sample_interval_ms: 16,
  cursor_emit_interval_ms: 125,
});

rpc.exports = {
  snapshot: snapshot,
  stop: () => {
    clearInterval(sampleTimer);
    return snapshot();
  },
};
