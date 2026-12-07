// later_actions_probe.js -- Frida agent for grounding "later action" semantics
// (sit, animation emotes, text emote) against the live retail client.
//
// Design rules honored here:
//   * Prologue-gate every address before it is hooked OR called: disasm() returns
//     the real instruction stream so the wrapper can confirm a sane prologue and
//     record it as evidence. Nothing is called on an unverified address.
//   * Main-thread scheduling for active calls: drain the call queue from a per-frame
//     main-thread hook. EndScene (d3d9) is the primary drain (~1000 hits/s here);
//     Client::UseTime is a fallback for a build where the d3d9 offset does not
//     resolve (it fires <1/s while the client is backgrounded). Both hook addresses
//     are sanity-checked before attaching. Frida's Interceptor coexists with the
//     bridge's existing inline EndScene hook (verified live).
//   * Passive-first for the text path: DoEmote / the send leaf are only observed,
//     never invoked, until their ABI + string ownership are proven.
//   * All timestamps are stamped in-agent (Date.now(), ms since epoch) so the
//     wrapper's log lines are reproducible against the raw capture stream.
'use strict';

const MOD = 'acclient.exe';
const m = Process.getModuleByName(MOD);
const BASE = m.base;

// Module-relative addresses (image base 0x400000, no ASLR). VA = BASE + RVA.
const RVA = {
  SetMotion:        0x18C140, // ACCmdInterp::SetMotion(this, uint motion, int fOn)  __thiscall
  UseTime:          0x011FA0, // Client::UseTime (per-frame, main thread) -- our call pump
  DoInterpMotion:   0x10F540, // CPhysicsObj::DoInterpretedMotion(this, uint motion, MP*)
  GetCombatSystem:  0x16B210, // ClientCombatSystem::GetCombatSystem() __cdecl -> singleton
  DoEmote_cand:     0x1798A0, // TEXT-EMOTE CANDIDATE (unverified) -- prologue-checked before any use
  EmoteEvent_cand:  0x2A4F40, // TEXT-EMOTE send-leaf CANDIDATE (unverified)
  InitEmoteHash:    0x18C340, // ACCmdInterp::InitializeEmoteInputActionHash -- builds the emote table
};
const G = {
  player_pp:   0x444D68, // CPhysicsObj** local player
  objmaint_pp: 0x444D64, // CObjectMaint**
};
const CMDINTERP_VTABLE = BASE.add(0x3E4BD0); // VA 0x7E4BD0
const COMBATMODE_OFF = 0x1C;

// CPhysicsObj field offsets (from the pdb-derived struct layout note).
const OFF = {
  frameQuat: 80,   // +72 Position, +8 Frame, quat w,x,y,z
  origin:    132,  // +72 Position, +8 Frame, +52 m_fOrigin (x,y,z)
  state:     168,  // PhysicsState bitfield
  movement_manager: 196, // MovementManager* (its [0] is the interpreted-motion object)
  autonomous:204,  // last_move_was_autonomous
  jumped:    208,  // jumped_this_frame
  velocity:  224,  // m_velocityVector (x,y,z)
};

function now() { return Date.now(); }
function hx(v) { return '0x' + (v >>> 0).toString(16).padStart(8, '0'); }

function readPtr(rva) { try { return BASE.add(rva).readPointer(); } catch (e) { return NULL; } }
function player() { return readPtr(G.player_pp); }
function objMaint() { return readPtr(G.objmaint_pp); }

function vec3(base, off) {
  return { x: base.add(off).readFloat(), y: base.add(off + 4).readFloat(), z: base.add(off + 8).readFloat() };
}

// The local player's current forward MotionCommand, read from the interpreted
// motion state: MI = *(*(player + movement_manager) + 0); cmd at MI+32 (and a
// mirror at MI+76). This is the field that tracks stance/locomotion for the LOCAL
// (autonomous) player -- established empirically (idle=Ready, walk=WalkForward,
// sit=the sit stance). Returns '0x0' if any deref faults.
function motionCommand(p) {
  try {
    const mm = p.add(OFF.movement_manager).readPointer();
    const mi = mm.readPointer();
    return { mi: mi.toString(), cmd: hx(mi.add(32).readU32()), cmd_mirror: hx(mi.add(76).readU32()) };
  } catch (e) { return { mi: '0x0', cmd: '0x0', cmd_mirror: '0x0' }; }
}

// One-shot animation-action channel observable, read from the interpreted-motion
// object MI = *(*(player+196)+0). A one-shot gesture/emote (MotionCommand family
// 0x13......) is queued as an ACTION here: MI+16 (list head pointer) is non-zero
// while the action plays and returns to 0 when it drains (idle); MI+128 carries
// the action's start stamp (float). This is DISTINCT from MI+32, the sustained
// stance/forward command that holdable stances (sit, 0x43...... "-State" emotes)
// use. All reads are guarded and read-only.
function actionState() {
  const p = player();
  if (p.isNull()) return { inWorld: false };
  try {
    const mm = p.add(OFF.movement_manager).readPointer();
    const mi = mm.readPointer();
    const node = mi.add(16).readU32() >>> 0;
    return {
      inWorld: true,
      mi: mi.toString(),
      stance: hx(mi.add(32).readU32()),   // sustained stance/forward command
      action_node: hx(node),              // 0 => action list empty (idle)
      action_node2: hx(mi.add(100).readU32()),
      action_stamp: mi.add(128).readFloat(),
      action_active: node !== 0,
      ts: now(),
    };
  } catch (e) { return { inWorld: false, error: '' + e }; }
}

// Read a u32 at an absolute VA (guarded) -- used to dereference the emote-table
// key/value pointers parsed from the builder's disassembly.
function derefU32(vaHex) {
  try { return hx(ptr(vaHex).readU32()); } catch (e) { return null; }
}

// A grounded snapshot of the local player's physics/motion-observable state.
function playerState() {
  const p = player();
  if (p.isNull()) return { inWorld: false, player: '0x0' };
  try {
    const qw = p.add(OFF.frameQuat).readFloat();
    const qz = p.add(OFF.frameQuat + 12).readFloat();
    const headingRad = -2.0 * Math.atan2(qz, qw);
    const mc = motionCommand(p);
    return {
      inWorld: true,
      player: p.toString(),
      motion_cmd: mc.cmd,        // <== stance/locomotion ground truth (MI+32)
      motion_cmd_mirror: mc.cmd_mirror,
      motion_interp: mc.mi,
      origin: vec3(p, OFF.origin),
      velocity: vec3(p, OFF.velocity),
      quat: { w: qw, x: p.add(OFF.frameQuat + 4).readFloat(), y: p.add(OFF.frameQuat + 8).readFloat(), z: qz },
      heading_deg: headingRad * 180.0 / Math.PI,
      state: p.add(OFF.state).readU32() >>> 0,
      last_move_autonomous: p.add(OFF.autonomous).readS32(),
      jumped_this_frame: p.add(OFF.jumped).readS32(),
      ts: now(),
    };
  } catch (e) { return { inWorld: false, error: '' + e, ts: now() }; }
}

// Live combat mode (or null): reads GetCombatSystem()->combatMode. Read-only; never sets.
function combatMode() {
  try {
    const getcs = new NativeFunction(BASE.add(RVA.GetCombatSystem), 'pointer', [], 'mscdecl');
    const cs = getcs();
    if (cs.isNull()) return null;
    return { cs: cs.toString(), mode: cs.add(COMBATMODE_OFF).readS32(), ts: now() };
  } catch (e) { return { error: '' + e }; }
}

// Disassemble `count` instructions from BASE+rva. This IS the prologue evidence and
// also lets the wrapper find the terminating `ret`/`ret imm16` (caller-cleanup proof).
function disasm(rva, count) {
  const out = [];
  let cur = BASE.add(rva);
  try {
    for (let i = 0; i < count; i++) {
      const insn = Instruction.parse(cur);
      const bytes = cur.readByteArray(insn.size);
      out.push({
        va: cur.toString(),
        rva: hx(cur.sub(BASE).toInt32()),
        mnemonic: insn.mnemonic,
        op: insn.opStr,
        size: insn.size,
        bytes: Array.from(new Uint8Array(bytes)).map((b) => b.toString(16).padStart(2, '0')).join(' '),
      });
      if (insn.mnemonic === 'ret' || insn.mnemonic === 'retn') break;
      cur = insn.next;
    }
  } catch (e) { out.push({ error: '' + e, at: cur.toString() }); }
  return out;
}

function bytesHex(rva, n) {
  try {
    const b = BASE.add(rva).readByteArray(n);
    return Array.from(new Uint8Array(b)).map((x) => x.toString(16).padStart(2, '0')).join(' ');
  } catch (e) { return 'ERR ' + e; }
}

// ---- ACCmdInterp instance discovery (input-free) -----------------------------
// Scan rw memory for the vtable pointer; validate instance+8 == player CPhysicsObj
// (SetMotion does `mov eax,[ecx+8]`). Heap address changes per login -> rescan.
function findCmdInterp() {
  const want = CMDINTERP_VTABLE;
  const a = want.toUInt32();
  const pat = [a & 0xff, (a >> 8) & 0xff, (a >> 16) & 0xff, (a >> 24) & 0xff]
    .map((b) => b.toString(16).padStart(2, '0')).join(' ');
  const pl = player();
  if (pl.isNull()) return { instance: null, reason: 'no player (not in world)' };
  for (const r of Process.enumerateRanges('rw-')) {
    let hits = [];
    try { hits = Memory.scanSync(r.base, r.size, pat); } catch (e) { continue; }
    for (const h of hits) {
      try {
        if (!h.address.readPointer().equals(want)) continue;
        if (h.address.add(8).readPointer().equals(pl)) {
          return { instance: h.address.toString(), vtable: want.toString(), player: pl.toString(), ts: now() };
        }
      } catch (e) { /* torn region */ }
    }
  }
  return { instance: null, reason: 'vtable+player pair not found', vtable: want.toString() };
}

// ---- Main-thread call pump ---------------------------------------------------
// Active calls (SetMotion) must run on the game main thread. We drain the queue
// from a per-frame main-thread hook. EndScene (d3d9) is the high-frequency choice
// (measured ~1000 hits/s here with the client's frame cap patched); Client::UseTime
// alone fires <1/s while the client is backgrounded, which stalls queued calls by
// >1s. We drain from EndScene primarily and also from UseTime as a fallback for a
// build/config where the d3d9 offset does not resolve. Frida's Interceptor
// coexists with the bridge's existing inline EndScene hook (verified live).
//
// EndScene resolution -- the shared, Decal-safe resolver. Never hardcode a d3d9.dll RVA;
// see _endscene.js for the rule, the ADR 0008 B0(a) Decal guard this file never had, and
// the incident that taught us both. (This file used to hardcode 0x666d0 -- the "d3d9
// offset does not resolve" case the comment above anticipates was in fact permanent once
// that RVA drifted, silently demoting every run to the <1/s UseTime fallback.)
//
// If a loader does not substitute this marker it stays a comment, resolveEndScene is
// undefined, and installPump's try/catch records the ReferenceError: no EndScene hook,
// honest error, live client.
// #include _endscene.js

const g_pending = [];
let g_pumpInstalled = false;
// null once SOME pump (EndScene or the UseTime fallback) is live; otherwise why neither
// installed. callSetMotion checks it so a queued call fails with the real reason.
let g_pumpError = 'pump not installed (call installPump first)';
function drain() {
  while (g_pending.length) {
    const j = g_pending.shift();
    try { j(); } catch (e) { send({ type: 'callerr', msg: '' + e, ts: now() }); }
  }
}
// Sanity-check ANY address (acclient or d3d9) before hooking it: the bytes must
// decode cleanly for a few instructions and start with a normal function-entry
// mnemonic. Guards against a stale offset landing mid-instruction and corrupting
// the Interceptor trampoline on a hot path.
function saneAt(addr) {
  try {
    let cur = addr;
    const ok = new Set(['push', 'mov', 'sub', 'lea', 'xor', 'test', 'cmp', 'call', 'jmp', 'and', 'movzx', 'nop']);
    const first = Instruction.parse(cur);
    if (!ok.has(first.mnemonic)) return false;
    for (let i = 0; i < 6; i++) { const insn = Instruction.parse(cur); cur = insn.next; }
    return true;
  } catch (e) { return false; }
}
function installPump() {
  if (g_pumpInstalled) return { ok: true, note: 'already installed' };
  const out = { ok: false, endScene: null, useTime: null };
  let esError = null;
  try {
    // Resolves (with the retry CreateDevice needs over RDP) and sanity-checks, or
    // throws. No fallback RVA on purpose: a guessed address is what broke this in the
    // first place, so a failure here degrades to the UseTime pump -- never to a patch.
    const es = resolveEndScene();
    Interceptor.attach(es, { onEnter() { drain(); } });
    out.endScene = es.toString();
    out.endSceneRva = endSceneRva(es);
    out.ok = true;
    send({ type: 'pump', ok: true, endScene: es.toString(), rva: endSceneRva(es) });
  } catch (e) {
    esError = String(e && e.message ? e.message : e);
    out.endScene = 'ERR ' + esError;
    send({ type: 'pump', ok: false, error: esError });
  }
  try {
    const ut = BASE.add(RVA.UseTime);
    if (saneAt(ut)) { Interceptor.attach(ut, { onEnter() { drain(); } }); out.useTime = ut.toString(); out.ok = true; }
    else { out.useTime = 'SKIP: prologue sanity failed'; }
  } catch (e) { out.useTime = 'ERR ' + e; }
  g_pumpInstalled = out.ok;
  // A live UseTime fallback is still a pump, so only report an error when NEITHER
  // installed. Lead with the EndScene reason: it is the one that explains a run that
  // "works" but crawls at the <1/s UseTime rate.
  g_pumpError = out.ok ? null
    : ('no main-thread hook installed (endScene: ' + (esError || out.endScene) +
       '; useTime: ' + out.useTime + ')');
  out.ts = now();
  return out;
}

const fSetMotion = new NativeFunction(BASE.add(RVA.SetMotion), 'void', ['pointer', 'uint32', 'int'], 'thiscall');
function callSetMotion(instStr, motion, fOn) {
  // The job runs on the main-thread pump. If the pump is not draining (e.g. the
  // hooks failed to install), resolve with a timeout instead of blocking the
  // synchronous RPC forever -- otherwise the "leave standing" cleanup could wedge.
  return new Promise((resolve) => {
    let done = false;
    const finish = (r) => { if (!done) { done = true; resolve(r); } };
    // No pump means nothing will ever drain this queue. The 2s timeout below would
    // eventually catch that, but it reports the useless 'pump-timeout' -- name the real
    // reason (a failed EndScene resolve) instead, and fail fast.
    if (g_pumpError !== null) {
      finish({ ok: false, error: 'no main-thread pump: ' + g_pumpError,
               motion: hx(motion), fOn: fOn | 0, ts: now() });
      return;
    }
    g_pending.push(() => {
      let err = null;
      try { fSetMotion(ptr(instStr), motion >>> 0, fOn | 0); } catch (e) { err = '' + e; }
      finish({ ok: err === null, error: err, motion: hx(motion), fOn: fOn | 0, ts: now() });
    });
    setTimeout(() => finish({ ok: false, error: 'pump-timeout (not drained)', motion: hx(motion), fOn: fOn | 0, ts: now() }), 2000);
  });
}

// ---- Passive SetMotion capture (sit + emote motion-id harvesting) ------------
// Armed on demand (NOT at load): Interceptor rewrites the target's prologue, so
// attaching here at load would contaminate disasm()'s prologue evidence for
// SetMotion. Callers verify the prologue first, then arm.
let g_smHook = null;
const g_setmotionCaps = [];
function armSetMotion() {
  if (g_smHook) return { ok: true, note: 'already armed' };
  g_setmotionCaps.length = 0;
  try {
    g_smHook = Interceptor.attach(BASE.add(RVA.SetMotion), {
      onEnter() {
        const sp = this.context.esp;
        let motion = 0, fOn = 0, inst = '0x0';
        try {
          motion = sp.add(4).readU32() >>> 0;
          fOn = sp.add(8).readS32();
          inst = this.context.ecx.toString();
        } catch (e) {}
        const rec = { motion: hx(motion), fOn: fOn, inst: inst, ts: now() };
        g_setmotionCaps.push(rec);
        // Flat payload (not nested under `rec`) so the log line carries a top-level
        // `motion` field that emote-test's capture reader can pick up.
        send({ type: 'setmotion', motion: rec.motion, fOn: rec.fOn, inst: rec.inst, ts: rec.ts });
      },
    });
    return { ok: true, at: BASE.add(RVA.SetMotion).toString(), ts: now() };
  } catch (e) { return { ok: false, error: '' + e }; }
}
function disarmSetMotion() {
  if (g_smHook) { try { g_smHook.detach(); } catch (e) {} g_smHook = null; }
  return g_setmotionCaps.slice();
}

// ---- Passive text-emote capture (candidate DoEmote + send leaf) --------------
// Attaches ONLY when armed, and ONLY to an address the wrapper has already
// prologue-verified. Records receiver + candidate stack args + return, and dumps
// raw pointer bytes (encoding left UNLABELED -- the note must not assume it).
const g_emoteCaps = [];
const g_emoteHooks = [];

function dumpMaybeString(p) {
  try {
    if (p.isNull()) return null;
    const raw = p.readByteArray(48);
    const arr = Array.from(new Uint8Array(raw));
    return {
      ptr: p.toString(),
      raw_hex: arr.map((b) => b.toString(16).padStart(2, '0')).join(' '),
      raw_ascii: arr.map((b) => (b >= 0x20 && b < 0x7f) ? String.fromCharCode(b) : '.').join(''),
    };
  } catch (e) { return { ptr: p.toString(), err: '' + e }; }
}

function armEmoteCapture(rva, label) {
  try {
    const h = Interceptor.attach(BASE.add(rva), {
      onEnter(args) {
        const sp = this.context.esp;
        const rec = { label: label, rva: hx(rva), ts: now(), ecx: this.context.ecx.toString(),
          edx: this.context.edx.toString(), retaddr: '0x0', stack: [] };
        try { rec.retaddr = sp.readPointer().toString(); } catch (e) {}
        for (let i = 1; i <= 4; i++) {
          try {
            const dw = sp.add(i * 4).readPointer();
            rec.stack.push({ slot: i, val: dw.toString(), asPtr: dumpMaybeString(dw) });
          } catch (e) { rec.stack.push({ slot: i, err: '' + e }); }
        }
        rec.ecx_deref = dumpMaybeString(this.context.ecx);
        this._rec = rec;
      },
      onLeave(retval) {
        if (this._rec) {
          this._rec.eax = retval.toString();
          g_emoteCaps.push(this._rec);
          send({ type: 'emote', rec: this._rec });
        }
      },
    });
    g_emoteHooks.push(h);
    return { ok: true, label: label, at: BASE.add(rva).toString() };
  } catch (e) { return { ok: false, error: '' + e }; }
}

function disarmEmoteCapture() {
  for (const h of g_emoteHooks) { try { h.detach(); } catch (e) {} }
  g_emoteHooks.length = 0;
  return { ok: true };
}

// ---- Downstream motion watch ------------------------------------------------
// Observe what SetMotion actually triggers inside the client (dispatch to the
// interpreter / the networked movement event). These are real in-code call sites,
// so they fire regardless of how our own SetMotion call is routed. Each hook is
// prologue-gated by the wrapper before arming. Streams ecx + a few stack dwords.
const g_watchHooks = [];
function armWatch(rva, label, argc) {
  try {
    const h = Interceptor.attach(BASE.add(rva), {
      onEnter() {
        const sp = this.context.esp;
        const rec = { type: 'watch', label: label, rva: hx(rva), ecx: this.context.ecx.toString(),
          args: [], ts: now() };
        for (let i = 1; i <= (argc || 3); i++) {
          try { rec.args.push(hx(sp.add(i * 4).readU32())); } catch (e) { rec.args.push('ERR'); }
        }
        send(rec);
      },
    });
    g_watchHooks.push(h);
    return { ok: true, label: label, at: BASE.add(rva).toString() };
  } catch (e) { return { ok: false, error: '' + e }; }
}
function disarmWatch() {
  for (const h of g_watchHooks) { try { h.detach(); } catch (e) {} }
  g_watchHooks.length = 0;
  return { ok: true };
}

rpc.exports = {
  armWatch: armWatch,
  disarmWatch: disarmWatch,
  info: () => ({
    module: MOD, base: BASE.toString(), player: player().toString(),
    objMaint: objMaint().toString(), inWorld: !player().isNull(), ts: now(),
  }),
  disasm: (rvaHex, count) => disasm(parseInt(rvaHex, 16), count || 12),
  bytes: (rvaHex, n) => bytesHex(parseInt(rvaHex, 16), n || 16),
  derefU32: (vaHex) => derefU32(vaHex),
  actionState: actionState,
  playerState: playerState,
  combatMode: combatMode,
  findCmdInterp: findCmdInterp,
  installPump: installPump,
  callSetMotion: callSetMotion,
  captureOn: armSetMotion,
  captureOff: disarmSetMotion,
  captureDump: () => g_setmotionCaps.slice(),
  armEmote: (rvaHex, label) => armEmoteCapture(parseInt(rvaHex, 16), label || 'emote'),
  disarmEmote: disarmEmoteCapture,
  emoteDump: () => g_emoteCaps.slice(),
};

send({ type: 'ready', base: BASE.toString(), player: player().toString(), ts: now() });
