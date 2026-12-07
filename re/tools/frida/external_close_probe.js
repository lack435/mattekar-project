// external_close_probe.js -- #2342: what closes an open chest after the server refuses a merge.
//
// Retail's gmExternalContainerUI::CloseCurrentContainer (RVA 0x0CC8A0) is the generic close: the
// bridge hook labels every call of it. This probe listens, WITH caller backtraces, on that close,
// on its one direct caller on disk (OnVisibilityChanged, 0x0CCB40), on the other close notices
// (StopViewingObject 0x0CC6F0, OnObjectRangeExit 0x0CC900, SetGroundObject 0x0CC7C0), on
// ItemHolder::UseObject (0x1898B0, which the close sends to the server for the container), on the
// server's failure event (ServerSaysAttemptFailed 0x18F910) and on CPlayerSystem's open-container
// id (+0x2C8), so the order of a refused merge and the close shows in one stream.
//
// Ops (edit PLAN before each run; run_frida_probe script_name=external_close_probe.js):
//   listen  attach-only, no client call.
//   open    ItemHolder::UseObject(PLAN.container) once, on the main thread (EndScene entry).
//   store   ACCWeenieObject::UIAttemptPutInContainer(PLAN.iid, PLAN.container, 0) once.
//   attempt_merge  ACCWeenieObject::UIAttemptMerge(PLAN.iid, PLAN.target, PLAN.amount) once: a merge
//           onto a full stack is the server refusal ("Target not valid!") the close follows.
//   close   gmExternalContainerUI::CloseCurrentContainer(PLAN.ui) once, the call the window's close
//           button reaches through OnVisibilityChanged; PLAN.ui is the `ecx` a SetGroundObject event
//           printed. Through the bridge's hook, so it must read as the player's close.
//   merge   the pre-#2322 stale-quantity Take: CPlayerSystem::PlaceInBackpack(PLAN.iid, 0) once
//           with the split globals at 1/1, restored right after the synchronous call.
// Only the listed client functions are called, each once, on the client's main thread. Frida does
// not run listeners for calls made inside a listener, so the probe's own call is not echoed; the
// calls retail makes later (the server's answers) are.
'use strict';

// #include _endscene.js

const PLAN = { op: 'listen', iid: 0, target: 0, amount: 0, container: 0, ui: '0x0' };

const B = Process.getModuleByName('acclient.exe').base;
const END = B.add(Process.getModuleByName('acclient.exe').size);
const RVA = {
  getWeenie: 0x1583F0, useObject: 0x1898B0, attemptPut: 0x18E4B0, attemptMerge: 0x18E5A0, placeInBackpack: 0x15E5E0,
  playerSystem: 0x47119C, splitQuantity: 0x41D7EC, splitCount: 0x41D7F0,
};
const OPEN_CONTAINER_OFFSET = 0x2C8;
const EXTERNAL_UI_GROUND_OBJECT = 0x610;

function hex(v) { return '0x' + (v >>> 0).toString(16); }
function u32(p) { try { return p.readU32(); } catch (_) { return 0; } }
function playerSystem() { try { return B.add(RVA.playerSystem).readPointer(); } catch (_) { return ptr(0); } }
function openContainer() { const s = playerSystem(); return s.isNull() ? 0 : u32(s.add(OPEN_CONTAINER_OFFSET)); }
function rva(p) {
  if (p.compare(B) >= 0 && p.compare(END) < 0) return 'acclient+' + hex(p.sub(B).toUInt32());
  const m = Process.findModuleByAddress(p);
  return m ? m.name + '+' + hex(p.sub(m.base).toUInt32()) : p.toString();
}
// ACCURATE stops early in frame-pointer-less retail code; FUZZY scans the stack for return
// addresses and can include stale ones, so read it as candidates, beside the accurate chain.
function trace(ctx, kind) {
  try {
    return Thread.backtrace(ctx, kind).slice(0, 14).map(rva);
  } catch (e) {
    return ['backtrace failed: ' + e];
  }
}

const t0 = Date.now();
function stamp(event) { event.ms = Date.now() - t0; send(event); }

[
  [0x0CC8A0, 'CloseCurrentContainer', 'self'],
  [0x0CCB40, 'OnVisibilityChanged', 'bool'],
  [0x0CC6F0, 'RecvNotice_StopViewingObject', 'iid'],
  [0x0CC900, 'OnObjectRangeExit', 'iid'],
  [0x0CC7C0, 'SetGroundObject', 'iid'],
  [0x0CC720, 'RecvNotice_ServerSaysMoveItem', 'iid'],
  [0x1898B0, 'ItemHolder::UseObject', 'cdecl_iid'],
  [0x1652B0, 'ClientUISystem::SetGroundObject', 'iid'],
  [0x18F910, 'ServerSaysAttemptFailed', 'code'],
].forEach(function (entry) {
  Interceptor.attach(B.add(entry[0]), {
    onEnter(args) {
      const self = this.context.ecx;
      const event = { type: 'call', name: entry[1], ecx: self.toString(), caller: trace(this.context, Backtracer.ACCURATE),
        fuzzy: trace(this.context, Backtracer.FUZZY) };
      if (entry[2] === 'bool') event.visible = args[0].toUInt32() & 0xFF;
      else if (entry[2] === 'iid' || entry[2] === 'cdecl_iid') event.iid = hex(args[0].toUInt32());
      else if (entry[2] === 'code') { event.code = hex(args[0].toUInt32()); event.flag = hex(args[1].toUInt32()); }
      if (entry[1] === 'CloseCurrentContainer' || entry[1] === 'OnVisibilityChanged') {
        event.groundObject = hex(u32(self.add(EXTERNAL_UI_GROUND_OBJECT)));
      }
      event.openContainer = hex(openContainer());
      stamp(event);
    },
  });
});

const fUseObject = new NativeFunction(B.add(RVA.useObject), 'void', ['uint32', 'uint32', 'uint32'], 'mscdecl');
const fGetWeenie = new NativeFunction(B.add(RVA.getWeenie), 'pointer', ['uint32'], 'mscdecl');
const fAttemptPut = new NativeFunction(B.add(RVA.attemptPut), 'void', ['pointer', 'uint32', 'int32'], 'thiscall');
const fAttemptMerge = new NativeFunction(B.add(RVA.attemptMerge), 'void', ['pointer', 'uint32', 'int32'], 'thiscall');
const fCloseCurrentContainer = new NativeFunction(B.add(0x0CC8A0), 'void', ['pointer'], 'thiscall');
const fPlaceInBackpack = new NativeFunction(B.add(RVA.placeInBackpack), 'uint32', ['pointer', 'uint32', 'uint32'], 'thiscall');

function act() {
  if (PLAN.op === 'open') {
    fUseObject(PLAN.container >>> 0, 0, 0);
    return { op: 'open', container: hex(PLAN.container) };
  }
  if (PLAN.op === 'store') {
    const w = fGetWeenie(PLAN.iid >>> 0);
    if (w.isNull()) return { op: 'store', error: 'no weenie' };
    fAttemptPut(w, PLAN.container >>> 0, 0);
    return { op: 'store', iid: hex(PLAN.iid), container: hex(PLAN.container) };
  }
  if (PLAN.op === 'attempt_merge') {
    const w = fGetWeenie(PLAN.iid >>> 0);
    if (w.isNull()) return { op: 'attempt_merge', error: 'no weenie' };
    fAttemptMerge(w, PLAN.target >>> 0, PLAN.amount | 0);
    return { op: 'attempt_merge', iid: hex(PLAN.iid), target: hex(PLAN.target), amount: PLAN.amount };
  }
  if (PLAN.op === 'close') {
    const ui = ptr(PLAN.ui);
    const ground = u32(ui.add(EXTERNAL_UI_GROUND_OBJECT));
    if (ground !== (PLAN.container >>> 0)) return { op: 'close', error: 'ui holds ' + hex(ground) };
    fCloseCurrentContainer(ui);
    return { op: 'close', ui: ui.toString(), container: hex(ground) };
  }
  if (PLAN.op === 'merge') {
    const s = playerSystem();
    if (s.isNull()) return { op: 'merge', error: 'no player system' };
    const q = B.add(RVA.splitQuantity);
    const c = B.add(RVA.splitCount);
    const saved = [q.readU32(), c.readU32()];
    q.writeU32(1);
    c.writeU32(1);
    let placed = 0;
    try {
      placed = fPlaceInBackpack(s, PLAN.iid >>> 0, 0) & 0xFF;
    } finally {
      q.writeU32(saved[0]);
      c.writeU32(saved[1]);
    }
    return { op: 'merge', iid: hex(PLAN.iid), placed: placed, restored: saved.map(hex) };
  }
  return null;
}

let frames = 0;
let done = PLAN.op === 'listen';
let lastOpen = openContainer();
Interceptor.attach(resolveEndScene(), {
  onEnter() {
    ++frames;
    if (!done && frames >= 2) {
      done = true;
      try {
        stamp({ type: 'act', result: act() });
      } catch (e) {
        stamp({ type: 'act_failed', error: String(e) });
      }
    }
    const now = openContainer();
    if (now !== lastOpen) {
      stamp({ type: 'open_container_changed', from: hex(lastOpen), to: hex(now) });
      lastOpen = now;
    }
  },
});

stamp({ type: 'ready', plan: PLAN, openContainer: hex(lastOpen) });
