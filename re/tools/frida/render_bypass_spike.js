// render_bypass_spike.js -- ADR 0044 P0 gate: skip the retail client's whole render span and
// watch what the mirror depends on.
//
// While loaded, the three functions Client::UseTime calls back to back are REPLACED so the
// client issues no D3D9 scene work (no Clear, no draw, no Present) while simulation,
// prediction, network and input keep running:
//
//   SceneTool::StartFrame  RVA 0x3E6A0   void __cdecl ()          caller: no pushes, no adjust
//   SmartBox::Draw         RVA 0x55610   void __thiscall (this)   caller: mov ecx,[esi+0x120]
//   SceneTool::EndFrame    RVA 0x3FCD0   void __cdecl (int)       caller: push 1 ... add esp,4
//
// Prototypes pinned live by render_span_prototype_probe.js. Interceptor.replace reverts on
// unload, so the bypass lasts exactly the collect window. acclient.exe has no ASLR; every RVA
// is prologue-checked before use.
//
// THE SHIM (learned from run 1): the bridge publishes, applies UE input, consumes the MCP
// action mailbox and ticks the load handshake from its EndScene hook. Bypassing EndFrame
// removed EndScene, so for 100 s nothing bridge-driven ran and the enter-world request sat
// unconsumed. ADR 0044 moves that block to the FrameSleep tick; this spike stands in for
// that move by having the EndFrame stub call the device's slot-42 EndScene -- the bridge's
// overlay wrapper -> MinHook'd HookedEndScene (publish/input/mailbox/handshake) -> real
// d3d9 EndScene -- with NO scene begun and nothing drawn. The live device is captured from
// the first real EndScene before the bypass is armed. The shim call is timed, which also
// answers whether an EndScene with no queued GPU work still waits on the driver semaphore.
//
// Per second it reports: Client::UseTime iterations, worst gap, swallowed calls, the shim
// EndScene's count / total / max ms, and -- the gate's real question -- SmartBox.creature_mode
// / m_fViewDistFOV transitions (the ADR 0012 portal-exit edge; plausibly draw-owned) and the
// local player's cell/position. Raw SmartBox / player pointers are reported so a null is
// attributable (no SmartBox, no player, or liveness mismatch).
'use strict';

// #include _endscene.js

// Variants set by a wrapper script BEFORE the include (see render_bypass_spike_*.js):
//   KEEP_DRAW    -- skip only StartFrame + EndFrame; leave SmartBox::Draw in place (its draw
//                   calls fail fast outside BeginScene, so no GPU work is queued either way)
//   WALK_SECONDS -- walk forward for N seconds after arming, via ACCmdInterp::SetMotion on the
//                   render thread (the bridge's own input mechanism), to see whether the
//                   simulation advances the player with the span skipped
const KEEP_DRAW = (typeof KEEP_DRAW_VARIANT !== 'undefined') && !!KEEP_DRAW_VARIANT;
//   SKIP_VARIANT -- 'all' (default) or exactly one of 'StartFrame' | 'Draw' | 'EndFrame': skip only
//                   that function, to bisect which of the three carries the inbound net-blob
//                   dispatch the teleport needs. Shim placement follows: when EndFrame is
//                   skipped the shim runs in its stub; when StartFrame alone is skipped, EndFrame
//                   early-exits on the in-scene guard (no EndScene), so the shim runs at the end of
//                   Client::UseTime instead; when only Draw is skipped the real EndScene fires and
//                   the bridge publishes by itself (no shim).
const SKIP = (typeof SKIP_VARIANT !== 'undefined') ? String(SKIP_VARIANT) : 'all';
const SKIP_START = SKIP === 'all' || SKIP === 'StartFrame';
const SKIP_DRAW = (SKIP === 'all' || SKIP === 'Draw') && !KEEP_DRAW;
const SKIP_END = SKIP === 'all' || SKIP === 'EndFrame';
const SHIM_AT_USETIME = SKIP_START && !SKIP_END;
const SHIM_ENABLED = SKIP_END || SHIM_AT_USETIME;
//   UI_PASS      -- the EndFrame stub calls RenderUI::RenderObjects (RVA 0x488A0, void cdecl(),
//                   the legacy UI pass EndFrame normally runs under its in-scene guard) before the
//                   shim. Its draws fail fast with no scene begun, so no GPU work; tests whether the
//                   UI pass is what chat-command dispatch / teleport processing depends on.
const UI_PASS = (typeof UI_PASS_VARIANT !== 'undefined') && !!UI_PASS_VARIANT;
//   CHAT_AT_SECONDS -- dispatch a chat/admin command FROM INSIDE the probe, on the render thread,
//                   N seconds after arming, exactly the way input_apply.cpp ApplyChatCommand does
//                   (GetCommunication 0x16F230 -> PStringWide ctor 0x2730 -> OnChatCommand 0x1821A0
//                   -> dtor 0x11B0). Needed because the MCP server serializes tool calls behind a
//                   running probe (verified 2026-09-15: a hook-free probe deferred send_command's
//                   effect until it unloaded), so an MCP-sent command never lands mid-probe. The
//                   command teleports to Yaraq when standing in Holtburg (landblock 0xA9B4) and to
//                   Holtburg otherwise, so it always moves.
const CHAT_AT = (typeof CHAT_AT_SECONDS !== 'undefined') ? (CHAT_AT_SECONDS | 0) : 0;
//   LOGOFF_AT_SECONDS -- return to the character list from inside the probe N seconds after arming,
//                   the way input_apply.cpp ApplyLogoff does: CPlayerSystem::LogOffCharacter(this, 0)
//                   (RVA 0x1642C0, thiscall, ONE stack arg) on the CPlayerSystem* global 0x47119C. The
//                   client finalizes on a later tick; the probe reports the player pointer going null.
const LOGOFF_AT = (typeof LOGOFF_AT_SECONDS !== 'undefined') ? (LOGOFF_AT_SECONDS | 0) : 0;
const WALK = (typeof WALK_SECONDS !== 'undefined') ? (WALK_SECONDS | 0) : 0;
const BASE = Process.getModuleByName('acclient.exe').base;
const RVA = { StartFrame: 0x3E6A0, SmartBoxDraw: 0x55610, EndFrame: 0x3FCD0, UseTime: 0x11FA0 };
const SMARTBOX_PP = BASE.add(0x43DA58), PLAYER_PP = BASE.add(0x444D68);
const SB_CREATURE_MODE = 0xBC, SB_VDIST_FOV = 0xC4, SB_PLAYER = 0xF8;
const PO_CELL = 76, PO_ORIGIN = 132;   // CPhysicsObj, same offsets object_walk.cpp reads
const PSZ = Process.pointerSize;

const ntdll = Process.getModuleByName('ntdll.dll'), k32 = Process.getModuleByName('kernel32.dll');
const QPC = new NativeFunction(ntdll.getExportByName('RtlQueryPerformanceCounter'), 'int', ['pointer'], 'stdcall');
const QPF = new NativeFunction(k32.getExportByName('QueryPerformanceFrequency'), 'int', ['pointer'], 'stdcall');
const qbuf = Memory.alloc(8); QPF(qbuf); const FREQ = qbuf.readU64().toNumber();
function nowMs() { QPC(qbuf); return qbuf.readU64().toNumber() * 1000 / FREQ; }

function expectPrologue(rva, firstMnemonics) {
  const a = BASE.add(rva); const i = Instruction.parse(a);
  if (!firstMnemonics.has(i.mnemonic)) throw new Error('prologue drifted at 0x' + rva.toString(16) + ': ' + i.toString());
  return a;
}

const installed = {}, errors = {};
let renderTid = 0, waitBtBudget = 40;
const swallowed = { StartFrame: 0, SmartBoxDraw: 0, EndFrame: 0 };
const shim = { n: 0, ms: 0, max: 0, lastHr: null, fn: null, dev: null };
const uiPass = { fn: null, n: 0, ms: 0, max: 0 };
if (UI_PASS) {
  try {
    const a = BASE.add(0x488A0); const i = Instruction.parse(a);
    if (!new Set(['push', 'mov', 'sub', 'cmp', 'test']).has(i.mnemonic)) throw new Error('RenderUI::RenderObjects prologue: ' + i);
    uiPass.fn = new NativeFunction(a, 'void', [], 'mscdecl'); installed.uiPass = a.toString() + ' ' + i.toString();
  } catch (e) { errors.uiPass = String(e); }
}

// ---- observation --------------------------------------------------------------------
const loop = { n: 0, last: -1, maxGap: 0 };
let cm = null, fov = null, lastPlayer = null, raw = { sb: null, pl: null, sbPlayer: null };
const transitions = [];
function readSmartBox() {
  try {
    const sb = SMARTBOX_PP.readPointer(); const pl = PLAYER_PP.readPointer();
    raw.sb = sb.toString(); raw.pl = pl.toString(); raw.sbPlayer = null;
    if (sb.isNull() || pl.isNull()) return null;
    const sbp = sb.add(SB_PLAYER).readPointer(); raw.sbPlayer = sbp.toString();
    if (!sbp.equals(pl)) return null;
    return { cm: sb.add(SB_CREATURE_MODE).readS32(), fov: sb.add(SB_VDIST_FOV).readFloat(), pl };
  } catch (e) { return null; }
}
function readPlayer(pl) {
  try {
    return { cell: '0x' + pl.add(PO_CELL).readU32().toString(16),
             x: +pl.add(PO_ORIGIN).readFloat().toFixed(2), y: +pl.add(PO_ORIGIN + 4).readFloat().toFixed(2), z: +pl.add(PO_ORIGIN + 8).readFloat().toFixed(2) };
  } catch (e) { return null; }
}
try {
  const ut = expectPrologue(RVA.UseTime, new Set(['push', 'mov', 'sub']));
  Interceptor.attach(ut, { onLeave() {
    if (SHIM_AT_USETIME && bypassArmed && shim.fn !== null) {
      if (WALK > 0) walkTick();
      const t0 = nowMs();
      try { shim.lastHr = shim.fn(shim.dev) >>> 0; } catch (e) { shim.lastHr = 'threw ' + e; }
      const d = nowMs() - t0; shim.n++; shim.ms += d; if (d > shim.max) shim.max = d;
    }
  }, onEnter() {
    if (!renderTid) renderTid = Process.getCurrentThreadId();
    if (bypassArmed) { chatTick(); logoffTick(); }
    const t = nowMs();
    if (loop.last >= 0) { const g = t - loop.last; if (g > loop.maxGap) loop.maxGap = g; }
    loop.last = t; loop.n++;
    const sb = readSmartBox();
    if (sb) {
      if (cm !== null && sb.cm !== cm) transitions.push({ tMs: +t.toFixed(0), field: 'creature_mode', from: cm, to: sb.cm });
      if (fov !== null && Math.abs(sb.fov - fov) > 0.02) transitions.push({ tMs: +t.toFixed(0), field: 'm_fViewDistFOV', from: +fov.toFixed(3), to: +sb.fov.toFixed(3) });
      cm = sb.cm; fov = sb.fov; lastPlayer = readPlayer(sb.pl);
    } else { cm = null; fov = null; lastPlayer = null; }
  } });
  installed.UseTime = ut.toString();
} catch (e) { errors.UseTime = String(e); }


// ---- is the client still talking to the server while the span is skipped? -------------
// Counts per tick: winsock sendto/recvfrom/WSASendTo/WSARecvFrom (the client's UDP), and
// SmartBox::ProcessNetBlobs (0x54B10) / SmartBox::UseTime (0x554B0) calls. If sends stop,
// the outgoing chat command never leaves; if ProcessNetBlobs stops, inbound handling lives
// inside the skipped span.
const net = { sendto: 0, recvfrom: 0, WSASendTo: 0, WSARecvFrom: 0, ProcessNetBlobs: 0, SmartBoxUseTime: 0 };
function countHook(key, addr) {
  try { Interceptor.attach(addr, { onEnter() { net[key]++; } }); installed['count_' + key] = addr.toString(); }
  catch (e) { errors['count_' + key] = String(e); }
}
try {
  const ws = Process.getModuleByName('ws2_32.dll');
  for (const n of ['sendto', 'recvfrom', 'WSASendTo', 'WSARecvFrom']) { const a = ws.findExportByName(n); if (a) countHook(n, a); }
} catch (e) { errors.winsock = String(e); }
countHook('ProcessNetBlobs', BASE.add(0x54B10));
countHook('SmartBoxUseTime', BASE.add(0x554B0));

// ---- optional self-driven walk (WALK_SECONDS) ----------------------------------------
// Same mechanism as frame_cadence_walk.js: find the ACCmdInterp instance (vtable 0x3E4BD0,
// instance+8 == player), SetMotion(WalkForward 0x45000005, on) for WALK seconds, then off.
const walk = { inst: null, started: -1, on: false, done: false, err: null };
const fSetMotion = new NativeFunction(BASE.add(0x18C140), 'void', ['pointer', 'uint32', 'int'], 'thiscall');
function findCmdInterp() {
  const want = BASE.add(0x3E4BD0); const a = want.toUInt32();
  const pat = [a & 0xff, (a >> 8) & 0xff, (a >> 16) & 0xff, (a >> 24) & 0xff].map((b) => b.toString(16).padStart(2, '0')).join(' ');
  const pl = PLAYER_PP.readPointer(); if (pl.isNull()) return null;
  for (const r of Process.enumerateRanges('rw-')) {
    let hits = []; try { hits = Memory.scanSync(r.base, r.size, pat); } catch (e) { continue; }
    for (const h of hits) { try { if (h.address.readPointer().equals(want) && h.address.add(8).readPointer().equals(pl)) return h.address; } catch (e) {} }
  }
  return null;
}
function walkTick() {
  if (walk.done || walk.err) return;
  try {
    const t = nowMs();
    if (walk.inst === null) {
      walk.inst = findCmdInterp();
      if (walk.inst === null) { walk.err = 'ACCmdInterp not found'; send({ type: 'walk', err: walk.err }); return; }
      walk.started = t; fSetMotion(walk.inst, 0x45000005, 1); walk.on = true;
      send({ type: 'walk', state: 'start', inst: walk.inst.toString(), seconds: WALK }); return;
    }
    if ((t - walk.started) / 1000 >= WALK) { fSetMotion(walk.inst, 0x45000005, 0); walk.on = false; walk.done = true; send({ type: 'walk', state: 'stop' }); }
  } catch (e) { walk.err = String(e); send({ type: 'walk', err: walk.err }); }
}


// ---- in-probe chat command (CHAT_AT_SECONDS) ------------------------------------------
const chat = { fired: false, armedAt: -1, cmd: null, hr: null };
const GetComm = new NativeFunction(BASE.add(0x16F230), 'pointer', [], 'mscdecl');
const PStrCtor = new NativeFunction(BASE.add(0x2730), 'void', ['pointer', 'pointer'], 'thiscall');
const OnChat = new NativeFunction(BASE.add(0x1821A0), 'int', ['pointer', 'pointer', 'int'], 'thiscall');
const PStrDtor = new NativeFunction(BASE.add(0x11B0), 'void', ['pointer'], 'thiscall');
function chatTick() {
  if (CHAT_AT <= 0 || chat.fired) return;
  const t = nowMs();
  if (chat.armedAt < 0) { chat.armedAt = t; return; }
  if ((t - chat.armedAt) / 1000 < CHAT_AT) return;
  chat.fired = true;
  try {
    const pl = PLAYER_PP.readPointer(); const lb = pl.isNull() ? 0 : (pl.add(PO_CELL).readU32() >>> 16);
    chat.cmd = (lb === 0xA9B4) ? '@telepoi Yaraq' : '@telepoi Holtburg';
    const comm = GetComm(); if (comm.isNull()) { chat.hr = 'no communication'; send({ type: 'chat', chat }); return; }
    const pstr = Memory.alloc(16); const wide = Memory.allocUtf16String(chat.cmd);
    PStrCtor(pstr, wide);
    try { chat.hr = OnChat(comm, pstr, 0); } finally { PStrDtor(pstr); }
  } catch (e) { chat.hr = 'threw ' + e; }
  send({ type: 'chat', chat });
}


// ---- in-probe logoff (LOGOFF_AT_SECONDS) ----------------------------------------------
const logoff = { fired: false, armedAt: -1, result: null };
const LogOffCharacter = new NativeFunction(BASE.add(0x1642C0), 'void', ['pointer', 'int'], 'thiscall');
const PLAYER_SYSTEM_PP = BASE.add(0x47119C);
function logoffTick() {
  if (LOGOFF_AT <= 0 || logoff.fired) return;
  const t = nowMs();
  if (logoff.armedAt < 0) { logoff.armedAt = t; return; }
  if ((t - logoff.armedAt) / 1000 < LOGOFF_AT) return;
  logoff.fired = true;
  try {
    const ps = PLAYER_SYSTEM_PP.readPointer();
    if (ps.isNull()) { logoff.result = 'no CPlayerSystem'; }
    else { LogOffCharacter(ps, 0); logoff.result = 'requested'; }
  } catch (e) { logoff.result = 'threw ' + e; }
  send({ type: 'logoff', logoff });
}

// ---- the bypass (armed once the live device is known) ---------------------------------
const stubs = {};   // keep NativeCallbacks alive for the script's lifetime
let bypassArmed = false;
function arm() {
  if (!SKIP_START) { installed.StartFrame = 'KEPT (variant)'; }
  else try {
    const a = expectPrologue(RVA.StartFrame, new Set(['jmp', 'push', 'mov', 'sub']));
    stubs.StartFrame = new NativeCallback(() => { swallowed.StartFrame++; }, 'void', [], 'mscdecl');
    Interceptor.replace(a, stubs.StartFrame); installed.StartFrame = a.toString();
  } catch (e) { errors.StartFrame = String(e); }
  if (!SKIP_DRAW) { installed.SmartBoxDraw = 'KEPT (variant)'; }
  else try {
    const a = expectPrologue(RVA.SmartBoxDraw, new Set(['mov', 'push']));
    stubs.SmartBoxDraw = new NativeCallback((self) => { swallowed.SmartBoxDraw++; }, 'void', ['pointer'], 'thiscall');
    Interceptor.replace(a, stubs.SmartBoxDraw); installed.SmartBoxDraw = a.toString();
  } catch (e) { errors.SmartBoxDraw = String(e); }
  if (!SKIP_END) { installed.EndFrame = 'KEPT (variant)'; }
  else try {
    const a = expectPrologue(RVA.EndFrame, new Set(['mov', 'push', 'sub']));
    stubs.EndFrame = new NativeCallback((flag) => {
      swallowed.EndFrame++;
      if (WALK > 0) walkTick();
      if (uiPass.fn !== null) { const u0 = nowMs(); try { uiPass.fn(); } catch (e) { errors.uiPassCall = String(e); } const ud = nowMs() - u0; uiPass.n++; uiPass.ms += ud; if (ud > uiPass.max) uiPass.max = ud; }
      // The shim: run the bridge's EndScene block with no scene and nothing drawn.
      if (shim.fn !== null && SHIM_ENABLED) {
        const t0 = nowMs();
        try { shim.lastHr = shim.fn(shim.dev) >>> 0; } catch (e) { shim.lastHr = 'threw ' + e; }
        const d = nowMs() - t0; shim.n++; shim.ms += d; if (d > shim.max) shim.max = d;
      }
    }, 'void', ['int'], 'mscdecl');
    Interceptor.replace(a, stubs.EndFrame); installed.EndFrame = a.toString();
  } catch (e) { errors.EndFrame = String(e); }
  bypassArmed = !errors.StartFrame && !errors.SmartBoxDraw && !errors.EndFrame;
  installed.skipVariant = SKIP + (SHIM_AT_USETIME ? ' (shim at UseTime exit)' : (SKIP_END ? ' (shim in EndFrame stub)' : ' (no shim; real EndScene runs)'));
  send({ type: 'armed', bypassArmed, installed, errors, shimTarget: shim.fn ? installed.shim : null });
}

// Capture the live device from the FIRST real EndScene, resolve the device's slot-42 target
// (the bridge's overlay wrapper when the bridge is loaded), then arm on the next JS turn.
let captured = false;
try {
  const es = resolveEndScene();
  const l = Interceptor.attach(es, { onEnter(args) {
    if (captured) return; captured = true;
    try {
      const dev = args[0]; const slot42 = dev.readPointer().add(42 * PSZ).readPointer();
      const m = Process.findModuleByAddress(slot42);
      shim.dev = dev; shim.fn = new NativeFunction(slot42, 'int', ['pointer'], 'stdcall');
      installed.shim = (m ? m.name + '!0x' + slot42.sub(m.base).toUInt32().toString(16) : slot42.toString()) + ' dev=' + dev.toString();
    } catch (e) { errors.shim = String(e); }
    setTimeout(() => { l.detach(); arm(); }, 0);
  } });
  installed.endSceneCapture = es.toString();
} catch (e) {
  errors.endSceneCapture = String(e);
  // No live EndScene to capture from (e.g. it never fires): arm without the shim and say so.
  setTimeout(arm, 0);
}

// ---- where does the SHIM block? (run 3: 400-490 ms stalls INSIDE the slot-42 call while the
// real d3d9 EndScene returns INVALIDCALL, i.e. bridge code on the EndScene path touching the
// device). Render-thread kernel waits > WAIT_MS get a symbolized backtrace (DebugSymbol resolves
// acbridge.dll frames through its PDB when present), bucketed and reported per tick.
const WAIT_MS = 30;
const waitBuckets = {};   // "callee | frame < frame < ..." -> {n, ms}
function symbolize(a) {
  const m = Process.findModuleByAddress(a);
  if (!m) return a.toString();
  if (m.name === 'acbridge.dll' || m.name === 'acclient.exe') {
    try { const s = DebugSymbol.fromAddress(a); if (s && s.name) return m.name + '!' + s.name; } catch (e) {}
    return m.name + '!0x' + a.sub(m.base).toUInt32().toString(16);
  }
  return m.name;
}
function waitHook(name) {
  try {
    const a = ntdll.getExportByName(name);
    Interceptor.attach(a, {
      onEnter(args) {
        this.on = renderTid !== 0 && Process.getCurrentThreadId() === renderTid;
        if (!this.on) return;
        this.t0 = nowMs(); this.bt = null;
        if (waitBtBudget > 0) { try { this.bt = Thread.backtrace(this.context, Backtracer.FUZZY).slice(0, 20); } catch (e) {} }
      },
      onLeave() {
        if (!this.on) return;
        const d = nowMs() - this.t0;
        if (d < WAIT_MS || !this.bt) return;
        waitBtBudget--;
        const frames = []; const seen = new Set();
        for (const f of this.bt) { const s = symbolize(f); const mod = s.split('!')[0]; if (['ntdll.dll', 'KERNELBASE.dll', 'kernel32.dll', 'KERNEL32.DLL'].includes(mod)) continue; if (!seen.has(s)) { seen.add(s); frames.push(s); } if (frames.length >= 8) break; }
        const k = name + ' | ' + frames.join(' < ');
        const c = waitBuckets[k] || (waitBuckets[k] = { n: 0, ms: 0, max: 0 }); c.n++; c.ms += d; if (d > c.max) c.max = d;
      }
    });
    installed['wait_' + name] = a.toString();
  } catch (e) { errors['wait_' + name] = String(e); }
}
for (const n of ['NtWaitForSingleObject', 'NtWaitForMultipleObjects', 'NtDelayExecution', 'NtYieldExecution']) waitHook(n);

send({ type: 'loaded', installed, errors, qpcFreq: FREQ });

let sec = 0;
setInterval(() => {
  sec++;
  const out = { type: 'tick', sec, bypassArmed, keepDraw: KEEP_DRAW, net: Object.assign({}, net), uiPass: UI_PASS ? { n: uiPass.n, totalMs: +uiPass.ms.toFixed(1), maxMs: +uiPass.max.toFixed(1) } : undefined, walk: WALK > 0 ? { on: walk.on, done: walk.done, err: walk.err } : undefined,
    useTimePerSec: loop.n, maxGapMs: +loop.maxGap.toFixed(1),
    swallowed: { StartFrame: swallowed.StartFrame, SmartBoxDraw: swallowed.SmartBoxDraw, EndFrame: swallowed.EndFrame },
    shimEndScene: { n: shim.n, totalMs: +shim.ms.toFixed(1), maxMs: +shim.max.toFixed(1), lastHr: typeof shim.lastHr === 'number' ? '0x' + shim.lastHr.toString(16) : shim.lastHr },
    creature_mode: cm, viewDistFov: fov === null ? null : +fov.toFixed(3),
    player: lastPlayer, raw,
    transitions: transitions.slice(0, 12),
    renderThreadWaits: Object.keys(waitBuckets).sort((a, b) => waitBuckets[b].ms - waitBuckets[a].ms).slice(0, 6).map((k) => [k, waitBuckets[k].n, +waitBuckets[k].ms.toFixed(1), +waitBuckets[k].max.toFixed(1)]) };
  for (const k of Object.keys(waitBuckets)) delete waitBuckets[k]; waitBtBudget = 40;
  loop.n = 0; loop.maxGap = 0; transitions.length = 0;
  swallowed.StartFrame = 0; swallowed.SmartBoxDraw = 0; swallowed.EndFrame = 0;
  for (const k of Object.keys(net)) net[k] = 0;
  shim.n = 0; shim.ms = 0; shim.max = 0; uiPass.n = 0; uiPass.ms = 0; uiPass.max = 0;
  send(out);
}, 1000);
