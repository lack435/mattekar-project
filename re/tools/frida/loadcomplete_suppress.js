// loadcomplete_suppress.js -- P0 spike part 2 for ADR 0012.
//
// Proves the bridge's intended "intercept-and-replay" capability at the client level:
// when the client fires the load-complete ack leaf (Event_LoginCompleteNotification
// @ 0x2A22A0), we SUPPRESS the outbound 0xA1 (return success to the caller without
// sending), then REPLAY it HOLD_MS later by calling the original leaf ourselves. The
// wire hook (Proto_UI_SendToWeenie) is the ground truth: no 0xA1 at intercept time,
// one 0xA1 at replay time.
//
// This is the mechanism the bridge will use to gate the ack on "acclient loaded AND
// mattekar streamed", with the timed replay standing in for the fail-safe.
//
// The hold is short (default 8s), but note it is measured in PRESENTED FRAMES: the
// timer only advances inside EndScene, so if the client stops presenting, both the
// hold and the replay freeze and the true worst-case backstop is ACE's 5-min
// MaximumTeleportTime watchdog (not 8s). On detach-while-held Frida reverts the patch
// and the withheld 0xA1 is simply lost -- same 5-min backstop, no corruption.
//
// The replay MUST run on the render/main thread (Proto_UI_SendToWeenie touches net/UI
// state), so we call the original leaf from inside the EndScene drain, never a timer.
//
// SAFETY: the leaf is replaceFast-patched (its prologue is relocated), so it is NOT
// installed at load -- the driver must call arm() only after prologues() confirms a
// sane, un-trampolined target (a leading 0xE9 means Decal/another agent already hooked
// it, and relocating on top would corrupt).
'use strict';
const m = Process.getModuleByName('acclient.exe');

const FUNCS = {
  SendToWeenie: 0x1473D0,
  LoginCompleteLeaf: 0x2A22A0,
  TeleToLifestone: 0x2A29B0,
};
const ORDER_MAGIC = 0xF7B1;
const ORDER_HDR_LEN = 8;
const OP_LOGIN_COMPLETE = 0xA1;

let HOLD_MS = 8000;   // how long to withhold the ack before replaying it

const fTeleToLifestone = new NativeFunction(m.base.add(FUNCS.TeleToLifestone), 'bool', [], 'mscdecl');

// ---- EndScene main-thread queue + per-frame tick (drives the replay) ----
const g_pending = [];
function onMainThread(fn) {
  return new Promise((resolve, reject) => {
    // No pump means nothing drains this queue (and nothing ticks the replay), so the
    // caller would hang until its watchdog fired. Reject with the real reason instead.
    if (g_pumpError !== null) {
      reject(new Error('no main-thread pump: ' + g_pumpError));
      return;
    }
    g_pending.push(() => { try { resolve(fn()); } catch (e) { reject(new Error(String(e))); } });
  });
}

// EndScene resolution -- the shared, Decal-safe resolver. NEVER hardcode a d3d9.dll RVA;
// see _endscene.js for the rule, the ADR 0008 B0(a) Decal guard, and the incident that
// taught us both. (FUNCS.LoginCompleteLeaf below is an acclient.exe RVA -- no ASLR, fixed
// base -- and is unaffected by any of this.)
//
// If a loader does not substitute this marker it stays a comment, resolveEndScene is
// undefined, and the try/catch below records the ReferenceError as g_pumpError: no pump,
// no hook, honest error, live client. arm() then refuses too, which is what we want --
// suppressing an ack we could never replay is worse than not suppressing at all.
// #include _endscene.js

// Suppress/replay state. g_heldAtMs uses a frame-sampled clock so the replay decision
// runs on the main thread only.
let g_held = false;
let g_replayed = false;
let g_heldAtMs = 0;
let g_nowMs = 0;

function tick() {
  g_nowMs = Date.now();
  // Replay the withheld ack once the hold elapses (fail-safe stand-in).
  if (g_held && !g_replayed && (g_nowMs - g_heldAtMs) >= HOLD_MS) {
    g_replayed = true;
    send({ type: 'replaying', heldForMs: g_nowMs - g_heldAtMs });
    try { fOrigLeaf(); } catch (e) { send({ type: 'js_err', err: 'replay: ' + e }); }
  }
  while (g_pending.length) {
    const job = g_pending.shift();
    try { job(); } catch (e) { send({ type: 'js_err', err: String(e) }); }
  }
}
let fOrigEndScene = null;
const endSceneCb = new NativeCallback(function (device) {
  tick();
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
  g_pumpError = String(e && e.message ? e.message : e);
  send({ type: 'pump', ok: false, error: g_pumpError });
}

// Snapshot the leaf prologue BEFORE any hook so the driver can gate on it.
const LEAF_PROLOGUE = Array.from(new Uint8Array(m.base.add(FUNCS.LoginCompleteLeaf).readByteArray(8)))
  .map((b) => b.toString(16).padStart(2, '0')).join(' ');

// ---- Replace the ack leaf: suppress on first call, arm the replay. Installed only
// via arm() (see SAFETY note above), never at load. ----
let fOrigLeaf = null;
let g_armed = false;
const leafCb = new NativeCallback(function () {
  if (!g_held && !g_replayed) {
    g_held = true;
    g_heldAtMs = Date.now();
    send({ type: 'leaf_suppressed', at: g_heldAtMs });
    return 1;   // tell the caller the ack "succeeded" -- but send nothing to the server
  }
  // After we have started/done the replay, let any further calls through normally.
  return fOrigLeaf ? fOrigLeaf() : 1;
}, 'bool', [], 'mscdecl');
function armLeaf() {
  if (g_armed) return true;
  // Without the pump, tick() never runs -- so a suppressed ack would never be replayed
  // and the character would sit on ACE's 5-min MaximumTeleportTime backstop. Suppressing
  // with no way to replay is worse than not suppressing at all, so refuse to arm.
  if (g_pumpError !== null) throw new Error('refusing to arm: no main-thread pump: ' + g_pumpError);
  const origLeaf = Interceptor.replaceFast(m.base.add(FUNCS.LoginCompleteLeaf), leafCb);
  fOrigLeaf = new NativeFunction(origLeaf, 'bool', [], 'mscdecl');
  g_armed = true;
  return true;
}

// ---- Wire ground truth: which 0xA1 orders actually reach the server, and when ----
Interceptor.attach(m.base.add(FUNCS.SendToWeenie), {
  onEnter(args) {
    const blob = args[0];
    const len = args[1].toUInt32();
    if (blob.isNull() || len < ORDER_HDR_LEN + 4 || len > 4096) return;
    if ((blob.readU32() >>> 0) !== ORDER_MAGIC) return;
    const opcode = blob.add(ORDER_HDR_LEN).readU32() >>> 0;
    if (opcode === OP_LOGIN_COMPLETE) {
      send({ type: 'ack_on_wire', stamp: blob.add(4).readU32() >>> 0, len });
    }
  },
});

rpc.exports = {
  // Prologues for the driver to gate on before arm(): the leaf (snapshotted pre-hook)
  // and TeleToLifestone (the function we call). A leading 0xE9 on the leaf => already
  // trampolined => do NOT arm.
  prologues() {
    return {
      LoginCompleteLeaf: LEAF_PROLOGUE,
      TeleToLifestone: Array.from(new Uint8Array(m.base.add(FUNCS.TeleToLifestone).readByteArray(8)))
        .map((b) => b.toString(16).padStart(2, '0')).join(' '),
    };
  },
  arm() { return armLeaf(); },
  setHold(ms) { HOLD_MS = ms; return HOLD_MS; },
  teleToLifestone() { return onMainThread(() => !!fTeleToLifestone()); },
  state() { return { armed: g_armed, held: g_held, replayed: g_replayed, holdMs: HOLD_MS }; },
  // Where EndScene resolved to, and whether the main-thread pump installed. arm() is
  // refused unless ok is true.
  pumpState() {
    return { ok: g_pumpError === null, error: g_pumpError,
             endScene: g_endScene ? g_endScene.toString() : null,
             rva: g_endScene ? endSceneRva(g_endScene) : null };
  },
};
