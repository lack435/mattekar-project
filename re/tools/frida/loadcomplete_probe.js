// loadcomplete_probe.js -- P0 spike for ADR 0012 (portal-space load handshake).
//
// Goal: prove, on the live client + server, that the "I finished loading, release
// the load lock" acknowledgement is the game action 0x00A1 (LoginComplete) emitted
// by CM_Character::Event_LoginCompleteNotification @ RVA 0x2A22A0, AND that a
// TELEPORT (not just initial login) routes through that same leaf -- the go/no-go
// blocker the ADR review flagged.
//
// Method (observation-only hooks; no EndScene queue needed to WATCH):
//   * Proto_UI_SendToWeenie (0x1473D0): decode every outbound ordered game action.
//     Wire format from OrderHdr_Pack: magic 0xF7B1 @+0, UI-counter stamp @+4, then
//     the opcode u32 @+8. LoginComplete packs 0xA1 there. This is the WIRE ground
//     truth -- it fires no matter what code path produced the send.
//   * Event_LoginCompleteNotification (0x2A22A0): onEnter we snapshot a backtrace so
//     we can see the CALLER -- login (CPlayerSystem::SendLoginCompleteNotification
//     ~0x163C30) vs teleport (SmartBox::UseTime ~0x0554B0 / gmSmartBoxUI ~0xD7A90).
//
// To DRIVE a teleport we call CM_Character::Event_TeleToLifestone (0x2A29B0) on the
// main thread (recall to bound lifestone -- a real server teleport). Client calls
// must run on the render/main thread, drained inside EndScene, exactly as cast.js
// does (Interceptor does not re-enter hooks for calls issued from inside another hook
// on the same thread, so we replaceFast EndScene rather than attach).
//
// Addresses: acclient.exe base 0x400000, no ASLR; prologue-checked before use.
//   Proto_UI_SendToWeenie                 0x1473D0  bool(blob,len)      __cdecl
//   CM_Character::Event_LoginCompleteNotification
//                                         0x2A22A0  bool(void)          __cdecl
//   CM_Character::Event_TeleToLifestone   0x2A29B0  bool(void)          __cdecl
//   SmartBox::teleport_in_progress        0x051C60  bool(SmartBox*)     __thiscall
//     (returns player && !position_update_complete -- read-only, no side effects)
//   SmartBox global                       0x43DA58  SmartBox**
//   d3d9 EndScene                         d3d9.dll, resolved AT RUN TIME by the shared
//                                         resolver in _endscene.js, which this file
//                                         includes. Never hardcode its RVA.
'use strict';
const m = Process.getModuleByName('acclient.exe');

const FUNCS = {
  SendToWeenie: 0x1473D0,
  LoginCompleteLeaf: 0x2A22A0,
  TeleToLifestone: 0x2A29B0,
  TeleToMarketplace: 0x2A2A40,
  TeleportInProgress: 0x051C60,
};
const GLOBALS = { SmartBox: 0x43DA58 };

// Order wire format (OrderHdr_Pack 0x6B4010): magic@0, stamp@4, opcode@8, returns 8.
const ORDER_MAGIC = 0xF7B1;
const ORDER_HDR_LEN = 8;
const OP_LOGIN_COMPLETE = 0xA1;

const fTeleToLifestone = new NativeFunction(m.base.add(FUNCS.TeleToLifestone), 'bool', [], 'mscdecl');
const fTeleToMarketplace = new NativeFunction(m.base.add(FUNCS.TeleToMarketplace), 'bool', [], 'mscdecl');
const fTeleportInProgress = new NativeFunction(m.base.add(FUNCS.TeleportInProgress), 'bool', ['pointer'], 'thiscall');

// ---- main-thread call queue drained inside EndScene (same pattern as cast.js) ----
const g_pending = [];
function onMainThread(fn) {
  return new Promise((resolve, reject) => {
    // No pump means nothing drains this queue, so the caller would hang until its
    // watchdog fired. Reject immediately with the real reason instead.
    if (g_pumpError !== null) {
      reject(new Error('no main-thread pump: ' + g_pumpError));
      return;
    }
    g_pending.push(() => { try { resolve(fn()); } catch (e) { reject(new Error(e && e.stack ? e.stack : String(e))); } });
  });
}

// EndScene resolution -- the shared, Decal-safe resolver. NEVER hardcode a d3d9.dll RVA;
// see _endscene.js for the rule, the ADR 0008 B0(a) Decal guard, and the incident that
// taught us both. (FUNCS above are acclient.exe RVAs -- no ASLR, fixed base -- and are
// unaffected by any of this.)
//
// If a loader does not substitute this marker it stays a comment, resolveEndScene is
// undefined, and the try/catch below records the ReferenceError as g_pumpError: no hook
// installed, main-thread exports reject with a reason, client alive.
// #include _endscene.js

function drainPending() {
  while (g_pending.length) {
    const job = g_pending.shift();
    try { job(); } catch (e) { send({ type: 'js_err', err: String(e) }); }
  }
}
let fOrigEndScene = null;
const endSceneCb = new NativeCallback(function (device) {
  drainPending();
  return fOrigEndScene ? fOrigEndScene(device) : 0;
}, 'int', ['pointer'], 'stdcall');

// null once the pump is live; otherwise the reason we refused to install it.
let g_pumpError = 'EndScene not resolved';
let g_endScene = null;
try {
  // Resolves (with the retry CreateDevice needs over RDP) and sanity-checks, or throws.
  const addr = resolveEndScene();
  g_endScene = addr;
  const origEndScene = Interceptor.replaceFast(addr, endSceneCb);
  fOrigEndScene = new NativeFunction(origEndScene, 'int', ['pointer'], 'stdcall');
  g_pumpError = null;
  send({ type: 'pump', ok: true, endScene: addr.toString(), rva: endSceneRva(addr) });
} catch (e) {
  // Deliberately no fallback RVA: patching a guessed address is what killed the client.
  // The observation-only hooks below still work; main-thread exports reject with this.
  g_pumpError = String(e && e.message ? e.message : e);
  send({ type: 'pump', ok: false, error: g_pumpError });
}

// Resolve a raw address to acclient-relative RVA (or the owning module) for backtraces.
function frameLabel(addr) {
  const p = ptr(addr);
  if (p.compare(m.base) >= 0 && p.compare(m.base.add(m.size)) < 0) {
    return 'acclient+0x' + p.sub(m.base).toString(16);
  }
  const mod = Process.findModuleByAddress(p);
  if (mod) return mod.name + '+0x' + p.sub(mod.base).toString(16);
  return p.toString();
}

let g_orderCount = 0;

// WIRE ground truth: decode every outbound order; flag the 0xA1 load-complete.
Interceptor.attach(m.base.add(FUNCS.SendToWeenie), {
  onEnter(args) {
    const blob = args[0];
    const len = args[1].toUInt32();
    if (blob.isNull() || len < ORDER_HDR_LEN + 4 || len > 4096) return;
    if ((blob.readU32() >>> 0) !== ORDER_MAGIC) return;
    const opcode = blob.add(ORDER_HDR_LEN).readU32() >>> 0;
    g_orderCount++;
    if (opcode === OP_LOGIN_COMPLETE) {
      send({ type: 'loadcomplete_sent', opcode, len, stamp: blob.add(4).readU32() >>> 0 });
    } else {
      // Context: the TeleToLifestone request and any other orders around the teleport.
      send({ type: 'weenie_order', opcode, len });
    }
  },
});

// The leaf we intend to hook in the bridge. Snapshot the caller so we can tell login
// from teleport. Read-only attach here -- suppression is a separate, later test.
Interceptor.attach(m.base.add(FUNCS.LoginCompleteLeaf), {
  onEnter(args) {
    let bt = [];
    try {
      bt = Thread.backtrace(this.context, Backtracer.FUZZY).slice(0, 10).map(frameLabel);
    } catch (e) { bt = ['<backtrace failed: ' + e + '>']; }
    send({ type: 'leaf_enter', leaf: 'Event_LoginCompleteNotification', backtrace: bt });
  },
});

function smartbox() {
  const p = m.base.add(GLOBALS.SmartBox).readPointer();
  return p.isNull() ? null : p;
}

rpc.exports = {
  // Where EndScene resolved to, and whether the main-thread pump installed. Lets a
  // caller explain a 'no main-thread pump' rejection without guessing.
  pumpState() {
    return { ok: g_pumpError === null, error: g_pumpError,
             endScene: g_endScene ? g_endScene.toString() : null,
             rva: g_endScene ? endSceneRva(g_endScene) : null };
  },
  prologues() {
    const out = {};
    for (const [name, rva] of Object.entries(FUNCS)) {
      const bytes = m.base.add(rva).readByteArray(8);
      out[name] = Array.from(new Uint8Array(bytes)).map((b) => b.toString(16).padStart(2, '0')).join(' ');
    }
    return out;
  },
  // Read-only: SmartBox::teleport_in_progress (player && !position_update_complete).
  teleportInProgress() {
    return onMainThread(() => {
      const sb = smartbox();
      if (!sb) return null;
      return !!fTeleportInProgress(sb);
    });
  },
  smartboxPtr() { return onMainThread(() => { const sb = smartbox(); return sb ? sb.toString() : null; }); },
  orderCount() { return g_orderCount; },
  // Trigger a real server teleport: recall to the bound lifestone.
  teleToLifestone() { return onMainThread(() => !!fTeleToLifestone()); },
  // Marketplace recall -- a DUNGEON, so this is a cross-landblock indoor load
  // (real portal-space cell streaming, unlike the same-landblock lifestone here).
  teleToMarketplace() { return onMainThread(() => !!fTeleToMarketplace()); },
};
