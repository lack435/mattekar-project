// audio_p0_identity.js -- close ADR 0025's remaining thread-identity and
// PlaySoundA__2 m_gid identity probes against the live retail client.
//
// It dynamically resolves d3d9 EndScene, records the thread that actually enters
// it, and tracks a synchronous PlaySoundA__2 call through GetSound to
// SoundBuf::Play. The probe also issues one real server `@playsound` command from
// the EndScene thread so the exact server-event leg is exercised while every hook
// is live. A correlation is independent of the SoundBuf copy: `selected_did` is
// GetSound's returned SoundBufRef hash key, while `m_gid` is read from the
// duplicated SoundBuf receiver at the final dispatch.
'use strict';
// #include _endscene.js

const ac = Process.getModuleByName('acclient.exe');
const RVA = {
  // SmartBox::HandleSoundEvent(this, NetBlob*, object, soundType, volume), thiscall.
  HandleSoundEvent: 0x052000,
  // CPhysicsObj::play_sound(this, soundType, volume), thiscall.
  PhysicsPlaySound: 0x10FF30,
  GetSound: 0x151290,
  PlaySoundA2: 0x151700,
  SoundBufPlay: 0x153970,
  GetCommunication: 0x16F230,
  OnChatCommand: 0x1821A0,
  PStringCtorW: 0x002730,
  PStringDtorW: 0x0011B0,
};
const ENTRY_RVAS = [
  ['PlaySoundA', 0x151340],
  ['PlaySoundA__1', 0x1513B0],
  ['PlaySoundA__2', 0x151700],
  ['PlaySoundA__3', 0x151780],
  ['PlayAmbientSound', 0x151430],
  ['PlayAmbientSoundFromCenter', 0x1514C0],
  ['PlaySoundFromCenter', 0x151560],
  ['PlaySoundFromCenter__1', 0x1515F0],
];
const SOUNDBUF_M_GID = 0x1C;

function codeLooksSane(addr) {
  const b = addr.readU8();
  return b !== 0x00 && b !== 0xCC && b !== 0xFF;
}

for (const [name, rva] of Object.entries(RVA)) {
  const addr = ac.base.add(rva);
  if (!codeLooksSane(addr)) throw new Error(name + ' has an invalid prologue at ' + addr);
}

const threadStacks = new Map();
const entryThreads = new Map();
const endSceneThreads = new Set();
let a2Calls = 0;
let a2Selections = 0;
let a2Dispatches = 0;
let a2Matches = 0;
let serverEvents = 0;
let physicsPlayCalls = 0;

const fGetComm = new NativeFunction(ac.base.add(RVA.GetCommunication),
  'pointer', [], 'mscdecl');
const fOnChatCommand = new NativeFunction(ac.base.add(RVA.OnChatCommand),
  'int', ['pointer', 'pointer', 'int'], 'thiscall');
const fPStringCtorW = new NativeFunction(ac.base.add(RVA.PStringCtorW),
  'void', ['pointer', 'pointer'], 'thiscall');
const fPStringDtorW = new NativeFunction(ac.base.add(RVA.PStringDtorW),
  'void', ['pointer'], 'thiscall');

function tid() { return Process.getCurrentThreadId() >>> 0; }
function stackFor(threadId) {
  let stack = threadStacks.get(threadId);
  if (stack === undefined) {
    stack = [];
    threadStacks.set(threadId, stack);
  }
  return stack;
}
function activeA2(threadId) {
  const stack = threadStacks.get(threadId);
  if (stack === undefined || stack.length === 0) return null;
  const top = stack[stack.length - 1];
  return top.kind === 'PlaySoundA__2' ? top : null;
}

let endScene;
try {
  endScene = resolveEndScene();
} catch (e) {
  throw new Error('EndScene resolve failed: ' + String(e));
}

function sendCommand(text) {
  const ccs = fGetComm();
  if (ccs.isNull()) throw new Error('communication system is null');
  const wide = Memory.allocUtf16String(text);
  const pstr = Memory.alloc(Process.pointerSize);
  pstr.writePointer(NULL);
  fPStringCtorW(pstr, wide);
  try {
    return fOnChatCommand(ccs, pstr, 0) | 0;
  } finally {
    fPStringDtorW(pstr);
  }
}

// Calls made from an Interceptor.attach callback suppress nested interceptions on
// that thread, which would hide the very sound path this probe needs to observe.
// Use the same established replaceFast pump pattern as chat.js and cast.js.
let endSceneFrames = 0;
let commandIssued = false;
let fOrigEndScene = null;
const endSceneCallback = new NativeCallback(function (device) {
  const threadId = tid();
  if (!endSceneThreads.has(threadId)) {
    endSceneThreads.add(threadId);
    send({ type: 'end_scene_thread', tid: threadId,
           address: endScene.toString(), rva: endSceneRva(endScene) });
  }
  endSceneFrames++;
  if (!commandIssued && endSceneFrames >= 90) {
    commandIssued = true;
    try {
      const command = '@playsound Attack1 1';
      const result = sendCommand(command);
      send({ type: 'command_issued', command, result, tid: threadId });
    } catch (e) {
      send({ type: 'probe_error', error: 'command failed: ' + String(e), tid: threadId });
    }
  }
  const result = fOrigEndScene ? fOrigEndScene(device) : 0;
  // An A2 call is synchronous within this frame. If a non-local client exit skipped
  // its onLeave, never let that stale context attribute a later frame's dispatch.
  const pending = threadStacks.get(threadId);
  if (pending !== undefined && pending.length !== 0) {
    send({ type: 'probe_error', error: 'cleared unterminated A2 context at frame end',
           tid: threadId, count: pending.length });
    pending.length = 0;
  }
  return result;
}, 'int', ['pointer'], 'stdcall');
const originalEndScene = Interceptor.replaceFast(endScene, endSceneCallback);
fOrigEndScene = new NativeFunction(originalEndScene, 'int', ['pointer'], 'stdcall');

Interceptor.attach(ac.base.add(RVA.HandleSoundEvent), {
  onEnter(args) {
    serverEvents++;
    send({ type: 'server_sound_event', tid: tid(),
           object: args[1].toUInt32() >>> 0,
           sound_type: args[2].toUInt32() >>> 0 });
  },
});

Interceptor.attach(ac.base.add(RVA.PhysicsPlaySound), {
  onEnter(args) {
    physicsPlayCalls++;
    send({ type: 'physics_play_sound', tid: tid(),
           object_ptr: this.context.ecx.toString(),
           sound_type: args[0].toUInt32() >>> 0 });
  },
});

for (const [name, rva] of ENTRY_RVAS) {
  if (name === 'PlaySoundA__2') continue;
  Interceptor.attach(ac.base.add(rva), {
    onEnter() {
      const threadId = tid();
      let threads = entryThreads.get(name);
      if (threads === undefined) {
        threads = new Set();
        entryThreads.set(name, threads);
      }
      if (!threads.has(threadId)) {
        threads.add(threadId);
        send({ type: 'sound_entry_thread', entry: name, tid: threadId });
      }
    },
  });
}

Interceptor.attach(ac.base.add(RVA.PlaySoundA2), {
  onEnter(args) {
    const threadId = tid();
    const ctx = {
      kind: 'PlaySoundA__2',
      tid: threadId,
      sound_type: args[0].toUInt32() >>> 0,
      object: args[1].toUInt32() >>> 0,
      selected_did: 0,
      dispatches: 0,
    };
    this.ctx = ctx;
    stackFor(threadId).push(ctx);
    a2Calls++;
    let threads = entryThreads.get(ctx.kind);
    if (threads === undefined) {
      threads = new Set();
      entryThreads.set(ctx.kind, threads);
    }
    if (!threads.has(threadId)) {
      threads.add(threadId);
      send({ type: 'sound_entry_thread', entry: ctx.kind, tid: threadId });
    }
  },
  onLeave() {
    const ctx = this.ctx;
    const stack = stackFor(ctx.tid);
    const popped = stack.pop();
    if (popped !== ctx) {
      send({ type: 'probe_error', error: 'PlaySoundA__2 context stack mismatch', tid: ctx.tid });
      stack.length = 0;
    }
    if (ctx.selected_did !== 0 && ctx.dispatches === 0) {
      send({ type: 'a2_selected_no_dispatch', tid: ctx.tid,
             sound_type: ctx.sound_type, object: ctx.object,
             selected_did: ctx.selected_did });
    }
  },
});

Interceptor.attach(ac.base.add(RVA.GetSound), {
  onEnter() { this.probeTid = tid(); },
  onLeave(retval) {
    const ctx = activeA2(this.probeTid);
    if (ctx === null || retval.isNull()) return;
    // SoundBufRef.__base.m_hashKey.id is the independent selected Wave DID.
    ctx.selected_did = retval.readU32() >>> 0;
    a2Selections++;
  },
});

Interceptor.attach(ac.base.add(RVA.SoundBufPlay), {
  onEnter() {
    const threadId = tid();
    const ctx = activeA2(threadId);
    if (ctx === null) return;
    const receiver = this.context.ecx;
    if (receiver.isNull()) {
      send({ type: 'probe_error', error: 'SoundBuf::Play null receiver', tid: threadId });
      return;
    }
    const mGid = receiver.add(SOUNDBUF_M_GID).readU32() >>> 0;
    const matched = ctx.selected_did !== 0 && ctx.selected_did === mGid;
    ctx.dispatches++;
    a2Dispatches++;
    if (matched) a2Matches++;
    send({ type: 'a2_did_correlation', tid: threadId,
           sound_type: ctx.sound_type, object: ctx.object,
           selected_did: ctx.selected_did, m_gid: mGid, match: matched });
  },
});

send({ type: 'audio_p0_identity_ready', end_scene: endScene.toString(),
       end_scene_rva: endSceneRva(endScene) });

setInterval(function () {
  send({ type: 'audio_p0_identity_summary',
         end_scene_tids: Array.from(endSceneThreads),
         entry_tids: Object.fromEntries(Array.from(entryThreads.entries()).map(
           function (kv) { return [kv[0], Array.from(kv[1])]; })),
         a2_calls: a2Calls, a2_selections: a2Selections,
         a2_dispatches: a2Dispatches, a2_matches: a2Matches,
         server_events: serverEvents, physics_play_calls: physicsPlayCalls });
}, 5000);
