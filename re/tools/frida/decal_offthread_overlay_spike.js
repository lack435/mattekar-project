// decal_offthread_overlay_spike.js -- #1438: can Decal's overlay be produced OFF the client's
// simulation thread while the client runs SIM_ONLY (ADR 0044)?
//
// Today Decal draws only inside the device's EndScene vtable slot (client -> bridge
// OverlayEndScene -> Decal detour -> EndSceneO -> real d3d9 EndScene), and every EndScene /
// readback waits roughly one co-resident GPU frame. ADR 0044's SIM_ONLY therefore forces
// RENDER whenever Inject.dll is loaded, and the #1413 stall survives for every Decal session.
//
// The experiment: skip the client's render span exactly as render_bypass_spike.js does (so
// the SIMULATION thread never touches D3D), then drive the overlay pass from THIS script's
// thread (the Frida JS thread, NOT the client's thread) at OVERLAY_HZ:
//
//   BeginScene(dev)  ->  dev->vtbl[42](dev)  (bridge wrapper -> Decal draws -> real EndScene)
//
// The bridge's OverlayEndScene brackets Decal's draw with its transparent render target and
// reads it back into shared memory, so if this works the mirror gets its overlay with the
// stall paid by a thread nobody waits on. Per second it reports the sim thread's
// Client::UseTime cadence and worst gap (the thing #1413 is about), the off-thread pass's
// count / total / max ms and HRESULTs, and how many D3D9 draw / readback calls landed on the
// off thread during the pass (proof Decal actually drew and the bridge actually read back).
//
// Deliberately violates the "call the client only on the render thread" rule: that IS the
// question. The device was not created D3DCREATE_MULTITHREADED; the sim thread makes no D3D
// calls with the span skipped except texture creation during loads, so the run stays put
// (no teleport) and any crash is the experiment's answer.
//
// Variants set by a wrapper script before the include (see decal_offthread_overlay_*.js):
//   TURN_SECONDS -- turn left for N seconds after arming (ACCmdInterp::SetMotion on the
//                   sim thread from the UseTime tick, the bridge's own input mechanism) so
//                   the mirror camera moves and the editor renders heavily (#1413 repro).
//   OVERLAY_HZ   -- off-thread pass rate (default 10).
//   NO_PASS      -- skip the span but run no overlay pass (control: pure SIM_ONLY cadence).
// RESULTS (2026-09-17, Decal 3.0 client, editor PIE in Holtburg, 25 s self-driven turn):
//   baseline (client renders as today)     : 40-80 iterations/s, two freezes of 1.8 s and 3.0 s
//   control (span skipped, no pass)        : 570-590/s, worst gap 22 ms; with every counted device
//     slot hooked (that build hooked them in all variants; today's needs FULL_COUNTERS_VARIANT)
//     the sim thread made no draw/SetTexture/readback calls -- one SetTexture in 32 s
//   off-thread pass at 10 Hz               : mechanically works (Decal's DrawPrimitiveUP/SetTexture/
//     StretchRect and the bridge's GetRenderTargetData all land on the Frida thread, S_OK both
//     ends, 3-16 ms per pass with the editor idle) -- BUT under contention a pass blocks 1-5 s in
//     the driver and the SIM THREAD STOPS FOR THE SAME INTERVAL (gaps of 1.5 / 3.1 / 2.0 / 3.1 s
//     coinciding with 4.6 / 1.0 / 5.1 s passes) although it issues no draw calls. The second run
//     deadlocked the client outright: sim thread, pass thread and the Frida agent thread all in a
//     kernel wait, window not pumping, WM_CLOSE never processed. HYPOTHESIS, not established
//     by this probe (it sees only the sim thread's waits, not lock ownership): the device was
//     not created D3DCREATE_MULTITHREADED, and the sim thread's own resource work (texture
//     streaming while turning) shares a runtime/driver lock with the pass thread's GPU wait.
//     Variants without a pass now hook only the cold slots (resource creation, scene
//     brackets, readback) so the unload stays bounded; pass FULL_COUNTERS_VARIANT to repeat
//     the full-accounting control. The packaged-player control below ran with cold slots only.
//   Conclusion: an off-thread overlay pass on the CLIENT'S device cannot decouple the sim
//   thread from the co-resident GPU frame. A second bridge-owned device does not work either
//   (decal_second_device_spike.js: Decal's layer surfaces belong to the client device).
//
// PACKAGED PLAYER (2026-09-17, staged Development build, 1920x1080 windowed, Holtburg, same
// 25 s turn, retail client in the background):
//   uncapped packaged game (t.MaxFPS 0, ~85+ fps, GPU queue always full):
//     Decal client rendering as today   : 0-2 iterations/s for most of the run, repeated
//                                          2.5-3.0 s gaps, still starved after the turn stops;
//                                          the packaged mirror hit the 3 s writer-stall
//                                          quarantine four times in 60 s (#1442)
//     Frida span skipped, no pass        : 400-495/s, 8 ms gaps for 21 s, then the client
//                                          hung (see below)
//     SHIPPED hidden-sim-only, no Decal,
//       nothing replaced                 : 190-199/s, gaps <= 16 ms, whole 40 s incl. turn,
//                                          clean unload -- the ADR 0044 mechanism holds
//     draw-only (skip SmartBox::Draw only): 120-127/s, 34-47 ms gaps for 2 s, then hung
//   packaged game capped at 60 fps (t.MaxFPS 60 -- the vsync'd player):
//     Decal client rendering as today   : 63-78/s, worst gaps 20-55 ms, no freezes
//   HANGS: every run that REPLACED SmartBox::Draw via Frida with Decal loaded under the
//   uncapped packaged game hung the client within seconds (sim thread parked in a kernel
//   wait, window not pumping, WM_CLOSE unprocessed). The shipped bridge bypass, which uses
//   MinHook detours and no Decal, never hung. Whether the hang is a Frida-replace artifact
//   or intrinsic to "world skipped + Decal draws + saturated GPU" is unresolved and gates
//   the draw-only fallback design for #1438.
'use strict';

// #include _endscene.js

const TURN = (typeof TURN_SECONDS !== 'undefined') ? (TURN_SECONDS | 0) : 0;
const HZ = (typeof OVERLAY_HZ !== 'undefined') ? (OVERLAY_HZ | 0) : 10;
const PASS = !((typeof NO_PASS !== 'undefined') && !!NO_PASS);
//   KEEP_RENDER  -- baseline: skip nothing, run no pass; the client renders as today (what a
//                   Decal session gets now), so only the turn and the cadence report run.
const KEEP_RENDER = (typeof KEEP_RENDER_VARIANT !== 'undefined') && !!KEEP_RENDER_VARIANT;
//   DRAW_ONLY    -- the #1438 fallback design: skip only SmartBox::Draw (the world) on the sim
//                   thread; StartFrame/EndFrame still run, so Decal draws and the bridge
//                   captures inside the client's own EndScene, and the sim thread pays the
//                   co-resident GPU wait per frame. No off-thread pass.
const DRAW_ONLY = (typeof DRAW_ONLY_VARIANT !== 'undefined') && !!DRAW_ONLY_VARIANT;
//   FULL_COUNTERS -- hook every counted device slot in any variant (the draw/SetTexture slots
//                   fire tens of thousands of times per second while the client renders and
//                   can make the probe unload time out; without this flag only the pass
//                   variant hooks them). Needed to observe "no sim-thread draw calls" in a
//                   control run; the editor-session control below was taken with it.
const FULL_COUNTERS = (typeof FULL_COUNTERS_VARIANT !== 'undefined') && !!FULL_COUNTERS_VARIANT;
const BASE = Process.getModuleByName('acclient.exe').base;
const RVA = { StartFrame: 0x3E6A0, SmartBoxDraw: 0x55610, EndFrame: 0x3FCD0, UseTime: 0x11FA0 };
const PLAYER_PP = BASE.add(0x444D68);
const PO_CELL = 76, PO_ORIGIN = 132;
const PSZ = Process.pointerSize;
const V_BEGINSCENE = 41, V_ENDSCENE = 42;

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
function d3d9Range(p) {
  const m = Process.getModuleByName('d3d9.dll');
  const rel = p.sub(m.base).toInt32();
  return rel >= 0 && rel < m.size;
}
function modName(a) {
  const m = Process.findModuleByAddress(a);
  return m ? (m.name + '!0x' + a.sub(m.base).toUInt32().toString(16)) : a.toString();
}
function hex(v) { return typeof v === 'number' ? '0x' + (v >>> 0).toString(16) : String(v); }

const installed = {}, errors = {};
let simTid = 0;

// Every emit() is also appended as a JSON line to OUT_FILE (a wrapper may set it; default
// below), so a slow probe unload -- which drops the collector's buffered messages -- cannot
// lose a run. Read the file back after the run.
const OUT = (typeof OUT_FILE !== 'undefined') ? String(OUT_FILE)
  : 'decal_overlay_spike.jsonl';
let _outFile = null;
try { _outFile = new File(OUT, 'a'); } catch (e) { _outFile = null; }
function emit(msg) {
  try { if (_outFile) { _outFile.write(JSON.stringify(msg) + String.fromCharCode(10)); _outFile.flush(); } } catch (e) {}
  send(msg);
}

// ---- sim thread cadence -------------------------------------------------------------
const loop = { n: 0, last: -1, maxGap: 0 };
let lastPlayer = null;
function readPlayer() {
  try {
    const pl = PLAYER_PP.readPointer(); if (pl.isNull()) return null;
    return { cell: '0x' + pl.add(PO_CELL).readU32().toString(16),
             x: +pl.add(PO_ORIGIN).readFloat().toFixed(2), y: +pl.add(PO_ORIGIN + 4).readFloat().toFixed(2) };
  } catch (e) { return null; }
}
try {
  const ut = expectPrologue(RVA.UseTime, new Set(['push', 'mov', 'sub']));
  Interceptor.attach(ut, { onEnter() {
    if (!simTid) simTid = Process.getCurrentThreadId();
    const t = nowMs();
    if (loop.last >= 0) { const g = t - loop.last; if (g > loop.maxGap) loop.maxGap = g; }
    loop.last = t; loop.n++;
    if (bypassArmed && TURN > 0) turnTick(t);
    if ((loop.n & 31) === 0) lastPlayer = readPlayer();
  } });
  installed.UseTime = ut.toString();
} catch (e) { errors.UseTime = String(e); }

// ---- self-driven turn (TURN_SECONDS) -------------------------------------------------
const turn = { inst: null, started: -1, on: false, done: false, err: null };
const MOTION_TURN_LEFT = 0x6500000E;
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
function turnTick(t) {
  if (turn.done || turn.err) return;
  try {
    if (turn.inst === null) {
      turn.inst = findCmdInterp();
      if (turn.inst === null) { turn.err = 'ACCmdInterp not found'; emit({ type: 'turn', err: turn.err }); return; }
      turn.started = t; fSetMotion(turn.inst, MOTION_TURN_LEFT, 1); turn.on = true;
      emit({ type: 'turn', state: 'start', seconds: TURN }); return;
    }
    if ((t - turn.started) / 1000 >= TURN) { fSetMotion(turn.inst, MOTION_TURN_LEFT, 0); turn.on = false; turn.done = true; emit({ type: 'turn', state: 'stop' }); }
  } catch (e) { turn.err = String(e); emit({ type: 'turn', err: turn.err }); }
}
function stopTurnNow() {
  try { if (turn.on && turn.inst) { fSetMotion(turn.inst, MOTION_TURN_LEFT, 0); turn.on = false; turn.done = true; } } catch (e) {}
}

// ---- off-thread overlay pass ----------------------------------------------------------
const pass = { dev: null, BeginScene: null, n: 0, ms: 0, max: 0, lastBegin: null, lastEnd: null, threw: null,
               slot42: null, running: false, tid: 0 };
// Draw / readback calls observed ON THE OFF THREAD while a pass is in flight, keyed by
// device vtable slot. The addresses are read from the live device's vtable and must be in
// d3d9.dll (a foreign detour there is not what we want to count).
const SLOTS = { SetRenderTarget: 37, GetRenderTargetData: 32, Clear: 43, DrawPrimitive: 81, DrawIndexedPrimitive: 82,
                DrawPrimitiveUP: 83, DrawIndexedPrimitiveUP: 84, SetTexture: 65, StretchRect: 34,
                // resource creation: what the SIM thread may still do with the span skipped (texture
                // streaming while moving), and therefore where it can collide with the off thread
                CreateTexture: 23, CreateVertexBuffer: 26, CreateIndexBuffer: 27, CreateOffscreenPlainSurface: 36,
                UpdateSurface: 30, UpdateTexture: 31, BeginScene: 41, EndScene: 42 };
const slotHitsSimThread = {};
const readback = { ok: 0, failures: 0, last: null };
// The cold subset: resource creation and the scene brackets fire at most a few times per
// frame, so they are safe to hook in every variant (the draw/SetTexture slots fire tens of
// thousands of times per second while the client renders and make the unload time out).
const COLD_SLOTS = ['CreateTexture', 'CreateVertexBuffer', 'CreateIndexBuffer', 'CreateOffscreenPlainSurface',
                    'UpdateSurface', 'UpdateTexture', 'BeginScene', 'EndScene', 'GetRenderTargetData'];
const slotHits = {}; const slotHitsOffThread = {};
for (const k of Object.keys(SLOTS)) { slotHits[k] = 0; slotHitsOffThread[k] = 0; slotHitsSimThread[k] = 0; }
function attachSlotCounters(dev, coldOnly) {
  const vt = dev.readPointer();
  for (const k of Object.keys(SLOTS)) {
    if (coldOnly && COLD_SLOTS.indexOf(k) < 0) continue;
    try {
      const a = vt.add(SLOTS[k] * PSZ).readPointer();
      installed['slot_' + k] = modName(a);   // attach-only, so a foreign detour is fine to count
      Interceptor.attach(a, { onEnter() {
        slotHits[k]++;
        const tid = Process.getCurrentThreadId();
        this.off = pass.tid && tid === pass.tid;
        if (this.off) slotHitsOffThread[k]++;
        else if (simTid && tid === simTid) slotHitsSimThread[k]++;
      }, onLeave(retval) {
        // A counted GetRenderTargetData proves an attempt; its HRESULT says whether the
        // readback the bridge then publishes actually succeeded.
        if (k === 'GetRenderTargetData' && this.off) { const hr = retval.toInt32() >>> 0; readback.last = hr; if (hr !== 0) readback.failures++; else readback.ok++; }
      } });
    } catch (e) { errors['slot_' + k] = String(e); }
  }
}
function runPass() {
  if (!PASS || KEEP_RENDER || DRAW_ONLY || !bypassArmed || pass.dev === null || pass.running) return;
  pass.running = true;
  const t0 = nowMs();
  try {
    if (!pass.tid) pass.tid = Process.getCurrentThreadId();
    pass.lastBegin = pass.BeginScene(pass.dev) >>> 0;
    // Read slot 42 fresh every pass: Decal re-hooks it periodically.
    const s42 = pass.dev.readPointer().add(V_ENDSCENE * PSZ).readPointer();
    const m = Process.findModuleByAddress(s42);
    pass.slot42 = m ? (m.name + '!0x' + s42.sub(m.base).toUInt32().toString(16)) : s42.toString();
    const fn = new NativeFunction(s42, 'int', ['pointer'], 'stdcall');
    pass.lastEnd = fn(pass.dev) >>> 0;
  } catch (e) { pass.threw = String(e); }
  const d = nowMs() - t0; pass.n++; pass.ms += d; if (d > pass.max) pass.max = d;
  pass.running = false;
}
function passLoop() {
  runPass();
  setTimeout(passLoop, Math.max(1, (1000 / HZ) | 0));
}

// ---- where does the SIM thread block while the off thread waits? ----------------------
// Kernel waits on the sim thread longer than WAIT_MS get a symbolized backtrace (acbridge
// frames via its PDB when present), bucketed per tick. Critical-section contention on modern
// Windows parks in NtWaitForAlertByThreadId / NtWaitForKeyedEvent, so those are hooked too.
const WAIT_MS = 30;
let waitBtBudget = 40;
const waitBuckets = {};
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
        this.on = simTid !== 0 && Process.getCurrentThreadId() === simTid;
        if (!this.on) return;
        this.t0 = nowMs(); this.bt = null;
        if (waitBtBudget > 0) { try { this.bt = Thread.backtrace(this.context, Backtracer.FUZZY).slice(0, 24); } catch (e) {} }
      },
      onLeave() {
        if (!this.on) return;
        const d = nowMs() - this.t0;
        if (d < WAIT_MS || !this.bt) return;
        waitBtBudget--;
        const frames = []; const seen = new Set();
        for (const f of this.bt) {
          const s = symbolize(f); const mod = s.split('!')[0];
          if (['ntdll.dll', 'KERNELBASE.dll', 'kernel32.dll', 'KERNEL32.DLL'].includes(mod)) continue;
          if (!seen.has(s)) { seen.add(s); frames.push(s); }
          if (frames.length >= 10) break;
        }
        const k = name + ' | ' + frames.join(' < ');
        const c = waitBuckets[k] || (waitBuckets[k] = { n: 0, ms: 0, max: 0 }); c.n++; c.ms += d; if (d > c.max) c.max = d;
      }
    });
    installed['wait_' + name] = a.toString();
  } catch (e) { errors['wait_' + name] = String(e); }
}
for (const n of ['NtWaitForSingleObject', 'NtWaitForMultipleObjects', 'NtWaitForAlertByThreadId', 'NtWaitForKeyedEvent', 'NtDelayExecution']) waitHook(n);

// ---- the bypass ----------------------------------------------------------------------
const stubs = {};
let bypassArmed = false;
function arm() {
  if (KEEP_RENDER) {
    bypassArmed = true;   // only gates the turn; nothing is replaced and no pass runs
    installed.variant = 'KEEP_RENDER (baseline: client renders as today)';
    emit({ type: 'armed', bypassArmed, pass: false, keepRender: true, turnSeconds: TURN, installed, errors });
    return;
  }
  if (DRAW_ONLY) { installed.StartFrame = 'KEPT (DRAW_ONLY variant)'; }
  else try {
    const a = expectPrologue(RVA.StartFrame, new Set(['jmp', 'push', 'mov', 'sub']));
    stubs.StartFrame = new NativeCallback(() => {}, 'void', [], 'mscdecl');
    Interceptor.replace(a, stubs.StartFrame); installed.StartFrame = a.toString();
  } catch (e) { errors.StartFrame = String(e); }
  try {
    const a = expectPrologue(RVA.SmartBoxDraw, new Set(['mov', 'push', 'jmp']));
    stubs.SmartBoxDraw = new NativeCallback((self) => {}, 'void', ['pointer'], 'thiscall');
    Interceptor.replace(a, stubs.SmartBoxDraw); installed.SmartBoxDraw = a.toString();
  } catch (e) { errors.SmartBoxDraw = String(e); }
  // EndFrame is NOT stubbed: its whole body sits behind the in-scene flag StartFrame sets
  // (ADR 0044 P0 gate), so with StartFrame skipped it early-exits by itself -- the same
  // two-detour cut the shipped bridge uses.
  installed.EndFrame = 'not stubbed (early-exits on the in-scene flag)';
  bypassArmed = !errors.StartFrame && !errors.SmartBoxDraw;
  emit({ type: 'armed', bypassArmed, pass: PASS, hz: HZ, turnSeconds: TURN, installed, errors });
  if (bypassArmed && PASS && !KEEP_RENDER && !DRAW_ONLY) setTimeout(passLoop, 200);
}

// Capture the live device from the first real EndScene (on the sim thread), install the
// slot counters, then arm on the next JS turn.
let captured = false;
try {
  const es = resolveEndScene();
  const l = Interceptor.attach(es, { onEnter(args) {
    if (captured) return; captured = true;
    try {
      const dev = args[0];
      pass.dev = dev;
      // Decal hooks BeginScene too (slot 41 lands in Inject.dll); call whatever is in the
      // slot -- that is what the client itself calls -- but record which module owns it.
      const bs = dev.readPointer().add(V_BEGINSCENE * PSZ).readPointer();
      pass.BeginScene = new NativeFunction(bs, 'int', ['pointer'], 'stdcall');
      installed.device = dev.toString();
      installed.beginSceneSlot = modName(bs);
      // The draw-call counters sit on the hottest d3d9 entry points (tens of thousands of
      // hits per second while the client renders); only install them when the off-thread
      // pass runs, which is the only variant that reads them.
      if (FULL_COUNTERS || (PASS && !KEEP_RENDER && !DRAW_ONLY)) { attachSlotCounters(dev, false); installed.slotCounters = 'all slots'; }
      else { attachSlotCounters(dev, true); installed.slotCounters = 'cold slots only (resource creation + scene brackets + readback); FULL_COUNTERS_VARIANT hooks the rest'; }
    } catch (e) { errors.device = String(e); }
    setTimeout(() => { l.detach(); arm(); }, 0);
  } });
  installed.endSceneCapture = es.toString() + ' rva ' + endSceneRva(es);
  // A client already in the bridge's own SIM_ONLY never calls EndScene, so the capture above
  // never fires. KEEP_RENDER needs no device (it only turns and reports): arm it anyway after
  // a bounded wait so the shipped sim-only path can be measured with nothing replaced.
  if (KEEP_RENDER) setTimeout(() => { if (!captured) { captured = true; l.detach(); installed.device = 'none (no EndScene in 2 s; shipped SIM_ONLY?)'; arm(); } }, 2000);
} catch (e) { errors.endSceneCapture = String(e); }

emit({ type: 'loaded', installed, errors, qpcFreq: FREQ });

let sec = 0;
setInterval(() => {
  sec++;
  const off = {}; const sim = {}; const all = {};
  for (const k of Object.keys(SLOTS)) {
    if (slotHitsOffThread[k]) off[k] = slotHitsOffThread[k];
    if (slotHitsSimThread[k]) sim[k] = slotHitsSimThread[k];
    if (slotHits[k]) all[k] = slotHits[k];
    slotHitsOffThread[k] = 0; slotHitsSimThread[k] = 0; slotHits[k] = 0;
  }
  const waits = Object.keys(waitBuckets).sort((a, b) => waitBuckets[b].ms - waitBuckets[a].ms).slice(0, 6)
    .map((k) => [k, waitBuckets[k].n, +waitBuckets[k].ms.toFixed(1), +waitBuckets[k].max.toFixed(1)]);
  for (const k of Object.keys(waitBuckets)) delete waitBuckets[k]; waitBtBudget = 40;
  emit({ type: 'tick', sec, bypassArmed,
    sim: { useTimePerSec: loop.n, maxGapMs: +loop.maxGap.toFixed(1), tid: simTid, player: lastPlayer },
    pass: { n: pass.n, totalMs: +pass.ms.toFixed(1), maxMs: +pass.max.toFixed(1), tid: pass.tid,
            beginHr: hex(pass.lastBegin), endHr: hex(pass.lastEnd), slot42: pass.slot42, threw: pass.threw },
    d3dCallsOffThread: off, d3dCallsSimThread: sim, d3dCallsAllThreads: all, simThreadWaits: waits,
    readback: { ok: readback.ok, failures: readback.failures, lastHr: hex(readback.last) },
    turn: TURN > 0 ? { on: turn.on, done: turn.done, err: turn.err } : undefined });
  loop.n = 0; loop.maxGap = 0; pass.n = 0; pass.ms = 0; pass.max = 0;
}, 1000);

// Leave the character still if the collector unloads us mid-turn (Frida calls dispose on unload).
// The probe runner (mcp/frida_actions.py) calls the `cleanup` export before unloading, so the
// turn is stopped even when the collector ends mid-turn; `dispose` stays as an alias.
function shutdown() { stopTurnNow(); try { if (_outFile) _outFile.close(); } catch (e) {} _outFile = null; }
rpc.exports = { cleanup() { shutdown(); return true; }, dispose() { shutdown(); } };
