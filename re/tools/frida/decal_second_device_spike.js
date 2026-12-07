// decal_second_device_spike.js -- #1438 follow-up to decal_offthread_overlay_spike.js.
//
// That spike showed an off-thread overlay pass on the CLIENT'S device cannot decouple the
// sim thread (shared unguarded runtime/driver lock; it blocked and then deadlocked). This one
// asks the next question: can a SECOND, bridge-owned D3D9 device (created multithreaded, on a
// hidden window, never presented) carry Decal's overlay instead?
//
// Decal hooks device creation and retargets its renderer onto any device created in the
// process (the ADR 0008 B0(a) incident, where a throwaway resolver device blanked Virindi's
// overlay when it was released). Here that behaviour is the mechanism: create the device,
// KEEP it, and drive Clear(backbuffer, transparent black) -> BeginScene -> vtbl[42] (Decal's
// detour on the new device, if it re-hooked it) -> GetRenderTargetData of the device's own
// backbuffer on this script's thread at OVERLAY_HZ, with the client's render span skipped so
// the sim thread makes no D3D calls at all. No separate render target is bound: Decal
// composites onto the backbuffer with StretchRect, so the backbuffer is what is read back.
//
// Per second: sim thread cadence / worst gap, pass count / ms / HRESULTs, which module owns
// the new device's slot 42, draw calls keyed by WHICH device (`this`) and thread, and the
// number of sampled non-black pixels (every 8th pixel, whole 32-bit value nonzero) in the
// readback -- Decal's overlay actually landing.
//
// The second device is deliberately leaked at unload: releasing a device Decal retargeted
// onto is the B0(a) crash. Relaunch the client after this spike.
//
// Variants (wrapper scripts): TURN_SECONDS, OVERLAY_HZ (default 10), KEEP_CLIENT
// (do not skip the client's span; the client keeps rendering on its own device).
// RESULT (2026-09-17): NEGATIVE. Decal's CreateDevice hook fires for the second device and it
// re-hooks that device's BeginScene/EndScene (Inject.dll in both slots), its EndScene detour
// runs on the off thread and the sim thread is untouched (580-640 iterations/s) -- but every
// traced StretchRect it issues there fails with D3DERR_INVALIDCALL (0x8876086C); the trace
// budget (64 per second) exceeds the ~60 calls per second the 10 Hz pass produces, so at
// that rate every call is traced. Ownership was checked with IDirect3DSurface9::GetDevice
// on every traced call (second run, 2026-09-17):
// the layer surfaces it composites (X8R8G8B8 297x65, 100x20 and the 20x163 bar, default
// pool) all report the CLIENT device as owner, and the final blit is client-owned bar ->
// dev2 backbuffer (rect 0,170,20,333) -- a cross-device StretchRect, which D3D9 rejects.
// Clear/BeginScene/EndScene/GetRenderTargetData on dev2 all return S_OK, so the black
// readback is Decal drawing nothing there, not a broken pass. Decal hooks a new device but
// does not recreate its resources on it; a bridge-owned device cannot host the overlay
// without Decal re-hosting its own resources, which is not the bridge's to change.
'use strict';

// #include _endscene.js

const TURN = (typeof TURN_SECONDS !== 'undefined') ? (TURN_SECONDS | 0) : 0;
const HZ = (typeof OVERLAY_HZ !== 'undefined') ? (OVERLAY_HZ | 0) : 10;
const KEEP_CLIENT = (typeof KEEP_CLIENT_VARIANT !== 'undefined') && !!KEEP_CLIENT_VARIANT;
const W = 1024, H = 768;
const BASE = Process.getModuleByName('acclient.exe').base;
const RVA = { StartFrame: 0x3E6A0, SmartBoxDraw: 0x55610, UseTime: 0x11FA0 };
const PLAYER_PP = BASE.add(0x444D68);
const PO_CELL = 76, PO_ORIGIN = 132;
const PSZ = Process.pointerSize;

const ntdll = Process.getModuleByName('ntdll.dll'), k32 = Process.getModuleByName('kernel32.dll');
const QPC = new NativeFunction(ntdll.getExportByName('RtlQueryPerformanceCounter'), 'int', ['pointer'], 'stdcall');
const QPF = new NativeFunction(k32.getExportByName('QueryPerformanceFrequency'), 'int', ['pointer'], 'stdcall');
const qbuf = Memory.alloc(8); QPF(qbuf); const FREQ = qbuf.readU64().toNumber();
function nowMs() { QPC(qbuf); return qbuf.readU64().toNumber() * 1000 / FREQ; }
function exp(mod, name) { return Process.getModuleByName(mod).getExportByName(name); }
function vfn(obj, idx, ret, args) {
  return new NativeFunction(obj.readPointer().add(idx * PSZ).readPointer(), ret, args, 'stdcall');
}
function modName(a) {
  const m = Process.findModuleByAddress(a);
  return m ? (m.name + '!0x' + a.sub(m.base).toUInt32().toString(16)) : a.toString();
}
function hex(v) { return typeof v === 'number' ? '0x' + (v >>> 0).toString(16) : String(v); }
function expectPrologue(rva, firstMnemonics) {
  const a = BASE.add(rva); const i = Instruction.parse(a);
  if (!firstMnemonics.has(i.mnemonic)) throw new Error('prologue drifted at 0x' + rva.toString(16) + ': ' + i.toString());
  return a;
}

const installed = {}, errors = {};
let simTid = 0;

// Every message is also appended as a JSON line to OUT_FILE (default below) so a slow
// probe unload -- which drops the collector's buffered messages -- cannot lose a run.
const OUT = (typeof OUT_FILE !== 'undefined') ? String(OUT_FILE) : 'decal_second_device_spike.jsonl';
let _outFile = null;
try { _outFile = new File(OUT, 'a'); } catch (e) { _outFile = null; }
function emit(msg) {
  try { if (_outFile) { _outFile.write(JSON.stringify(msg) + String.fromCharCode(10)); _outFile.flush(); } } catch (e) {}
  send(msg);
}

// ---- sim thread cadence + optional turn (same mechanism as the first spike) --------------
const loop = { n: 0, last: -1, maxGap: 0 };
let lastPlayer = null;
function readPlayer() {
  try {
    const pl = PLAYER_PP.readPointer(); if (pl.isNull()) return null;
    return { cell: '0x' + pl.add(PO_CELL).readU32().toString(16), x: +pl.add(PO_ORIGIN).readFloat().toFixed(2), y: +pl.add(PO_ORIGIN + 4).readFloat().toFixed(2) };
  } catch (e) { return null; }
}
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
function stopTurnNow() { try { if (turn.on && turn.inst) { fSetMotion(turn.inst, MOTION_TURN_LEFT, 0); turn.on = false; turn.done = true; } } catch (e) {} }
try {
  const ut = expectPrologue(RVA.UseTime, new Set(['push', 'mov', 'sub']));
  Interceptor.attach(ut, { onEnter() {
    if (!simTid) simTid = Process.getCurrentThreadId();
    const t = nowMs();
    if (loop.last >= 0) { const g = t - loop.last; if (g > loop.maxGap) loop.maxGap = g; }
    loop.last = t; loop.n++;
    if (armed && TURN > 0) turnTick(t);
    if ((loop.n & 31) === 0) lastPlayer = readPlayer();
  } });
  installed.UseTime = ut.toString();
} catch (e) { errors.UseTime = String(e); }

// ---- draw-call accounting keyed by device and thread -------------------------------------
const SLOTS = { SetRenderTarget: 37, GetRenderTargetData: 32, Clear: 43, DrawPrimitive: 81, DrawIndexedPrimitive: 82,
                DrawPrimitiveUP: 83, DrawIndexedPrimitiveUP: 84, SetTexture: 65, StretchRect: 34,
                CreateTexture: 23, CreateVertexBuffer: 26, CreateIndexBuffer: 27, CreateOffscreenPlainSurface: 36,
                UpdateSurface: 30, UpdateTexture: 31, BeginScene: 41, EndScene: 42, Present: 17 };
const counts = { dev2_off: {}, dev2_other: {}, client_sim: {}, client_off: {}, client_other: {} };
for (const b of Object.keys(counts)) for (const k of Object.keys(SLOTS)) counts[b][k] = 0;
let clientDev = null;
const attachedAddrs = new Set();
// StretchRect tracing on the second device: Decal composites its layers with it, so the
// source/destination surfaces say where its content lives and whether it reaches the backbuffer.
const srTrace = []; let srBudget = 0; let dev2Backbuffer = null;
function surfDesc(surf) {
  try {
    if (surf.isNull()) return 'null';
    const GetDesc = vfn(surf, 12, 'int', ['pointer', 'pointer']);
    const d = Memory.alloc(32);
    if (GetDesc(surf, d) !== 0) return 'desc-failed';
    // D3DSURFACE_DESC: Format, Type, Usage, Pool, MultiSampleType, MultiSampleQuality, Width, Height
    return d.readU32() + '/u' + d.add(8).readU32() + '/p' + d.add(12).readU32() + '/' + d.add(24).readU32() + 'x' + d.add(28).readU32();
  } catch (e) { return 'err'; }
}
// Which device owns a surface: IDirect3DSurface9::GetDevice (vtbl slot 3; AddRef'd, so
// released right after). This is the ownership evidence behind any cross-device claim.
function surfOwner(surf) {
  try {
    if (surf.isNull()) return 'null';
    const GetDevice = vfn(surf, 3, 'int', ['pointer', 'pointer']);
    const p = Memory.alloc(PSZ); p.writePointer(ptr(0));
    if (GetDevice(surf, p) !== 0) return 'getdevice-failed';
    const d = p.readPointer();
    if (d.isNull()) return 'null-device';
    vfn(d, 2, 'uint', ['pointer'])(d);
    if (pass.dev2 !== null && d.equals(pass.dev2)) return 'dev2';
    if (clientDev !== null && d.equals(clientDev)) return 'client';
    return 'other:' + d.toString();
  } catch (e) { return 'err'; }
}
function rectStr(r) {
  try { return r.isNull() ? 'full' : [r.readS32(), r.add(4).readS32(), r.add(8).readS32(), r.add(12).readS32()].join(','); } catch (e) { return '?'; }
}
function traceStretchRect(addr) {
  Interceptor.attach(addr, {
    onEnter(args) {
      this.on = pass.dev2 !== null && args[0].equals(pass.dev2) && srBudget > 0;
      if (!this.on) return;
      srBudget--;
      this.rec = { src: surfDesc(args[1]), srcOwner: surfOwner(args[1]), srcRect: rectStr(args[2]),
                   dst: surfDesc(args[3]), dstOwner: surfOwner(args[3]), dstRect: rectStr(args[4]),
                   dstIsBackbuffer: dev2Backbuffer !== null && args[3].equals(dev2Backbuffer),
                   dstPtr: args[3].toString(), srcPtr: args[1].toString() };
    },
    onLeave(retval) { if (this.on) { this.rec.hr = hex(retval.toInt32()); srTrace.push(this.rec); } }
  });
}
function attachSlotCounters(dev, label) {
  const vt = dev.readPointer();
  for (const k of Object.keys(SLOTS)) {
    try {
      const a = vt.add(SLOTS[k] * PSZ).readPointer();
      installed['slot_' + label + '_' + k] = modName(a);
      if (attachedAddrs.has(a.toString())) continue;   // same code for both devices (real d3d9)
      attachedAddrs.add(a.toString());
      Interceptor.attach(a, { onEnter(args) {
        const self = args[0]; const tid = Process.getCurrentThreadId();
        const isDev2 = pass.dev2 !== null && self.equals(pass.dev2);
        const isClient = clientDev !== null && self.equals(clientDev);
        let b;
        if (isDev2) b = (pass.tid && tid === pass.tid) ? 'dev2_off' : 'dev2_other';
        else if (isClient) b = (simTid && tid === simTid) ? 'client_sim' : ((pass.tid && tid === pass.tid) ? 'client_off' : 'client_other');
        else return;
        counts[b][k]++;
      } });
    } catch (e) { errors['slot_' + label + '_' + k] = String(e); }
  }
}

// ---- the second device -------------------------------------------------------------------
const pass = { d3d: null, dev2: null, hwnd: null, rt: null, sys: null, tid: 0, running: false,
               n: 0, ms: 0, max: 0, lastClear: null, lastBegin: null, lastEnd: null, lastRtd: null, threw: null,
               slot42: null, opaquePixels: -1, samples: 0 };
function createSecondDevice() {
  const Direct3DCreate9 = new NativeFunction(exp('d3d9.dll', 'Direct3DCreate9'), 'pointer', ['uint'], 'stdcall');
  const GetModuleHandleW = new NativeFunction(exp('kernel32.dll', 'GetModuleHandleW'), 'pointer', ['pointer'], 'stdcall');
  const CreateWindowExW = new NativeFunction(exp('user32.dll', 'CreateWindowExW'), 'pointer',
    ['uint32', 'pointer', 'pointer', 'uint32', 'int', 'int', 'int', 'int', 'pointer', 'pointer', 'pointer', 'pointer'], 'stdcall');
  const NIL = ptr(0);
  pass.d3d = Direct3DCreate9(32);
  if (pass.d3d.isNull()) throw new Error('Direct3DCreate9 failed');
  pass.hwnd = CreateWindowExW(0, Memory.allocUtf16String('STATIC'), Memory.allocUtf16String('acdecaloverlay'),
    0, 0, 0, W, H, NIL, NIL, GetModuleHandleW(NIL), NIL);
  const pp = Memory.alloc(64);
  for (let i = 0; i < 64; i += 4) pp.add(i).writeU32(0);
  pp.add(0).writeU32(W); pp.add(4).writeU32(H);
  pp.add(8).writeU32(21);          // BackBufferFormat = A8R8G8B8
  pp.add(12).writeU32(1);          // BackBufferCount
  pp.add(24).writeU32(1);          // SwapEffect = DISCARD
  pp.add(28).writePointer(pass.hwnd);
  pp.add(32).writeU32(1);          // Windowed
  const CreateDevice = vfn(pass.d3d, 16, 'int', ['pointer', 'uint', 'uint', 'pointer', 'uint', 'pointer', 'pointer']);
  const ppDev = Memory.alloc(PSZ);
  // HAL, hardware VP, MULTITHREADED (0x4): the runtime takes its device lock on every call.
  const hr = CreateDevice(pass.d3d, 0, 1, pass.hwnd, 0x40 | 0x4, pp, ppDev);
  if (hr !== 0) throw new Error('CreateDevice hr=' + hex(hr));
  pass.dev2 = ppDev.readPointer();
  installed.dev2 = pass.dev2.toString();
  installed.dev2_createDeviceSlot = modName(pass.d3d.readPointer().add(16 * PSZ).readPointer());
  // System-memory readback surface. The pass reads the device's own backbuffer back (Decal
  // composites onto the backbuffer with StretchRect), so no separate render target is bound.
  const CreateOffscreen = vfn(pass.dev2, 36, 'int', ['pointer', 'uint', 'uint', 'uint', 'uint', 'pointer', 'pointer']);
  const pSys = Memory.alloc(PSZ);
  const h2 = CreateOffscreen(pass.dev2, W, H, 21, 2 /*SYSTEMMEM*/, pSys, NIL);
  if (h2 !== 0) throw new Error('CreateOffscreenPlainSurface hr=' + hex(h2));
  pass.sys = pSys.readPointer();
  const GetBackBuffer0 = vfn(pass.dev2, 18, 'int', ['pointer', 'uint', 'uint', 'uint', 'pointer']);
  const pBb0 = Memory.alloc(PSZ); pBb0.writePointer(ptr(0));
  if (GetBackBuffer0(pass.dev2, 0, 0, 0, pBb0) === 0) { dev2Backbuffer = pBb0.readPointer(); installed.dev2Backbuffer = dev2Backbuffer.toString() + ' ' + surfDesc(dev2Backbuffer); }
  traceStretchRect(pass.dev2.readPointer().add(34 * PSZ).readPointer());
}
function runPass() {
  if (!armed || pass.dev2 === null || pass.running) return;
  pass.running = true;
  const t0 = nowMs();
  try {
    if (!pass.tid) pass.tid = Process.getCurrentThreadId();
    const dev = pass.dev2;
    const BeginScene = vfn(dev, 41, 'int', ['pointer']);
    const Clear = vfn(dev, 43, 'int', ['pointer', 'uint', 'pointer', 'uint', 'uint', 'float', 'uint']);
    const GetRenderTargetData = vfn(dev, 32, 'int', ['pointer', 'pointer', 'pointer']);
    // Decal composites its layers with StretchRect onto the BACKBUFFER (the bridge wraps
    // StretchRect for exactly that reason), so clear the backbuffer to transparent black and
    // read IT back after the pass rather than a bound render target. Clear is legal outside
    // BeginScene/EndScene in D3D9; its HRESULT is recorded rather than assumed.
    const GetBackBuffer = vfn(dev, 18, 'int', ['pointer', 'uint', 'uint', 'uint', 'pointer']);
    pass.lastClear = Clear(dev, 0, ptr(0), 1 /*TARGET*/, 0x00000000, 1.0, 0) >>> 0;
    pass.lastBegin = BeginScene(dev) >>> 0;
    const s42 = dev.readPointer().add(42 * PSZ).readPointer();
    pass.slot42 = modName(s42);
    pass.lastEnd = (new NativeFunction(s42, 'int', ['pointer'], 'stdcall'))(dev) >>> 0;
    const pBb = Memory.alloc(PSZ); pBb.writePointer(ptr(0));
    const hBb = GetBackBuffer(dev, 0, 0, 0 /*MONO*/, pBb);
    const bb = pBb.readPointer();
    if (hBb !== 0 || bb.isNull()) throw new Error('GetBackBuffer hr=' + hex(hBb));
    pass.lastRtd = GetRenderTargetData(dev, bb, pass.sys) >>> 0;
    vfn(bb, 2, 'uint', ['pointer'])(bb);
    if (pass.lastRtd === 0) {
      const LockRect = vfn(pass.sys, 13, 'int', ['pointer', 'pointer', 'pointer', 'uint']);
      const UnlockRect = vfn(pass.sys, 14, 'int', ['pointer']);
      const lr = Memory.alloc(8);
      if (LockRect(pass.sys, lr, ptr(0), 0x10 /*READONLY*/) === 0) {
        const pitch = lr.readS32(); const bits = lr.add(4).readPointer();
        let opaque = 0, samples = 0;
        for (let y = 0; y < H; y += 8) {
          const row = bits.add(y * pitch);
          for (let x = 0; x < W; x += 8) { samples++; if (row.add(x * 4).readU32() !== 0) opaque++; }
        }
        pass.opaquePixels = opaque; pass.samples = samples;
        UnlockRect(pass.sys);
      }
    }
  } catch (e) { pass.threw = String(e); }
  const d = nowMs() - t0; pass.n++; pass.ms += d; if (d > pass.max) pass.max = d;
  pass.running = false;
}
function passLoop() { runPass(); setTimeout(passLoop, Math.max(1, (1000 / HZ) | 0)); }

// ---- skip the client's span (unless KEEP_CLIENT) -----------------------------------
const stubs = {};
let armed = false;
function arm() {
  if (KEEP_CLIENT) { installed.clientSpan = 'kept (client renders on its own device)'; }
  else {
    try {
      const a = expectPrologue(RVA.StartFrame, new Set(['jmp', 'push', 'mov', 'sub']));
      stubs.StartFrame = new NativeCallback(() => {}, 'void', [], 'mscdecl');
      Interceptor.replace(a, stubs.StartFrame); installed.StartFrame = a.toString();
    } catch (e) { errors.StartFrame = String(e); }
    try {
      const a = expectPrologue(RVA.SmartBoxDraw, new Set(['mov', 'push', 'jmp']));
      stubs.SmartBoxDraw = new NativeCallback((self) => {}, 'void', ['pointer'], 'thiscall');
      Interceptor.replace(a, stubs.SmartBoxDraw); installed.SmartBoxDraw = a.toString();
    } catch (e) { errors.SmartBoxDraw = String(e); }
    if (errors.StartFrame || errors.SmartBoxDraw) { emit({ type: 'armed', armed: false, installed, errors }); return; }
  }
  try { createSecondDevice(); attachSlotCounters(pass.dev2, 'dev2'); } catch (e) { errors.dev2 = String(e); }
  armed = !errors.dev2;
  emit({ type: 'armed', armed, hz: HZ, turnSeconds: TURN, keepClientRender: KEEP_CLIENT, installed, errors });
  if (armed) setTimeout(passLoop, 200);
}

// Capture the client's device from its first real EndScene (for the accounting), then arm.
let captured = false;
try {
  const es = resolveEndScene();
  const l = Interceptor.attach(es, { onEnter(args) {
    if (captured) return; captured = true;
    try { clientDev = args[0]; installed.clientDevice = clientDev.toString(); attachSlotCounters(clientDev, 'client'); }
    catch (e) { errors.clientDevice = String(e); }
    setTimeout(() => { l.detach(); arm(); }, 0);
  } });
  installed.endSceneCapture = es.toString() + ' rva ' + endSceneRva(es);
} catch (e) { errors.endSceneCapture = String(e); }

emit({ type: 'loaded', installed, errors, qpcFreq: FREQ });

let sec = 0;
setInterval(() => {
  sec++;
  const c = {};
  for (const b of Object.keys(counts)) {
    const o = {}; for (const k of Object.keys(SLOTS)) { if (counts[b][k]) o[k] = counts[b][k]; counts[b][k] = 0; }
    if (Object.keys(o).length) c[b] = o;
  }
  emit({ type: 'tick', sec, armed,
    sim: { useTimePerSec: loop.n, maxGapMs: +loop.maxGap.toFixed(1), tid: simTid, player: lastPlayer },
    pass: { n: pass.n, totalMs: +pass.ms.toFixed(1), maxMs: +pass.max.toFixed(1), tid: pass.tid, clearHr: hex(pass.lastClear), beginHr: hex(pass.lastBegin),
            endHr: hex(pass.lastEnd), readbackHr: hex(pass.lastRtd), slot42: pass.slot42,
            nonBlackSamples: pass.opaquePixels, samples: pass.samples, threw: pass.threw },
    d3dCalls: c, stretchRects: srTrace.splice(0, srTrace.length),
    turn: TURN > 0 ? { on: turn.on, done: turn.done, err: turn.err } : undefined });
  loop.n = 0; loop.maxGap = 0; pass.n = 0; pass.ms = 0; pass.max = 0; srBudget = 64;
}, 1000);

// The probe runner (mcp/frida_actions.py) calls the `cleanup` export before unloading; keep
// `dispose` as an alias for a bare Frida session.
function shutdown() { stopTurnNow(); try { if (_outFile) _outFile.close(); } catch (e) {} _outFile = null; }
rpc.exports = { cleanup() { shutdown(); return true; }, dispose() { shutdown(); } };
