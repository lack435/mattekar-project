// frame_cadence_probe.js -- #1413: is the retail client's SIMULATION stalling under UE
// GPU load, or only its publish?
//
// Hypothesis: the client is single-threaded (Client::UseTime -> render -> EndScene ->
// DoFrameSleep), so when the editor saturates the shared GPU queue the client blocks
// inside its D3D9 submit/present and the whole loop -- physics, prediction, network --
// stops advancing. The mirror then shows a world that steps.
//
// Passive, read-only. Attach-based listeners only (never replace). Per second it sends:
//   useTime    : Client::UseTime  count, ms inside, max inter-arrival gap (loop stall)
//   frameSleep : Device::DoFrameSleep count, ms inside (the client's own limiter)
//   endScene   : d3d9!EndScene count, ms inside (resolved at run time, never hardcoded)
//   devicePresent / swapchainPresent : IDirect3DDevice9::Present / IDirect3DSwapChain9::
//                Present count, ms inside, max ms -- read from the client's LIVE device
//                vtable on the first EndScene; the D3D9 runtime/UMD waits on the GPU here
//   kmt        : every win32u NtGdiDdDDI* (WDDM kernel thunk) the client called this
//                second, with count / ms inside / max ms -- the submit and present
//                thunks are where a full GPU queue blocks the caller
// If maxGap on UseTime tracks the ms inside the kmt submit/present thunks, the
// simulation is blocked on the GPU. If UseTime keeps its cadence while EndScene slows, only the
// publish is affected.
//
// RVAs: acclient.exe has no ASLR; both are live-verified in re/offsets/client-functions.md.
// DoFrameSleep is MinHooked by the bridge (first byte 0xE9) so its prologue is checked
// against the bridge-patched shape, not the pristine one.
'use strict';

// #include _endscene.js

const BASE = Process.getModuleByName('acclient.exe').base;
const RVA_USETIME = 0x11FA0;   // Client::UseTime      (VA 0x411FA0)
const RVA_FRAMESLEEP = 0x392B0; // Device::DoFrameSleep (VA 0x4392B0)

const k32 = Process.getModuleByName('kernel32.dll');
const QPC = new NativeFunction(k32.getExportByName('QueryPerformanceCounter'), 'int', ['pointer'], 'stdcall');
const QPF = new NativeFunction(k32.getExportByName('QueryPerformanceFrequency'), 'int', ['pointer'], 'stdcall');
const qbuf = Memory.alloc(8);
QPF(qbuf);
const FREQ = qbuf.readU64().toNumber();
function nowMs() { QPC(qbuf); return qbuf.readU64().toNumber() * 1000 / FREQ; }

function mkStat(name) {
  return { name, n: 0, inside: 0, maxInside: 0, lastEnter: -1, maxGap: 0, depth: 0 };
}
function reset(s) { s.n = 0; s.inside = 0; s.maxInside = 0; s.maxGap = 0; }
function attachTimed(addr, s) {
  Interceptor.attach(addr, {
    onEnter() {
      const t = nowMs();
      if (s.depth++ === 0) {
        if (s.lastEnter >= 0) { const gap = t - s.lastEnter; if (gap > s.maxGap) s.maxGap = gap; }
        s.lastEnter = t;
        this.t0 = t;
      }
    },
    onLeave() {
      if (--s.depth === 0) {
        const d = nowMs() - this.t0;
        s.n++; s.inside += d; if (d > s.maxInside) s.maxInside = d;
      }
    }
  });
}

function prologueOk(addr, expect) {
  try { for (let i = 0; i < expect.length; i++) if (addr.add(i).readU8() !== expect[i]) return false; return true; }
  catch (e) { return false; }
}

const stats = {};
const installed = {};
const errors = {};

// Client::UseTime -- pristine prologue on this build (later_actions_probe saneAt uses a
// looser check; here we insist on the exact bytes so a drifted build patches nothing).
// Chorizite-confirmed VA 0x411FA0: `push ebx; mov ebx,ecx; ...` -- accept any of the
// known-safe first mnemonics via Instruction.parse rather than bytes we have not recorded.
try {
  const ut = BASE.add(RVA_USETIME);
  const insn = Instruction.parse(ut);
  const ok = new Set(['push', 'mov', 'sub', 'lea', 'xor', 'test', 'cmp', 'jmp']);
  if (!ok.has(insn.mnemonic)) throw new Error('UseTime prologue unexpected: ' + insn.toString());
  stats.useTime = mkStat('useTime'); attachTimed(ut, stats.useTime); installed.useTime = ut.toString() + ' ' + insn.toString();
} catch (e) { errors.useTime = String(e); }

// Device::DoFrameSleep -- either pristine (A0 97 81 83 00) or bridge-MinHooked (E9 ...).
try {
  const fs = BASE.add(RVA_FRAMESLEEP);
  const pristine = prologueOk(fs, [0xA0, 0x97, 0x81, 0x83, 0x00]);
  const hooked = fs.readU8() === 0xE9;
  if (!pristine && !hooked) throw new Error('DoFrameSleep prologue unexpected: ' + fs.readU8().toString(16));
  stats.frameSleep = mkStat('frameSleep'); attachTimed(fs, stats.frameSleep);
  installed.frameSleep = fs.toString() + (hooked ? ' (bridge-hooked)' : ' (pristine)');
} catch (e) { errors.frameSleep = String(e); }

// Split the client's own user-mode time. Chorizite-listed entry points (no ASLR; each is
// prologue-sanity-checked before attach):
//   SceneTool::StartFrame 0x3E6A0 .. SceneTool::EndFrame 0x3FCD0  -> the RENDER pass span
//   gmClient::UseTime     0x017C0                                  -> UI / game-module tick
//   CInputManager::UseTime 0x31D60                                 -> input
// Whatever is left of Client::UseTime after render + UI + input + Present + DoFrameSleep is
// simulation/network/physics.
const RVA_SCENE_START = 0x3E6A0, RVA_SCENE_END = 0x3FCD0, RVA_GMCLIENT_USETIME = 0x17C0, RVA_INPUT_USETIME = 0x31D60;
function saneEntry(addr) {
  try {
    const ok = new Set(['push', 'mov', 'sub', 'lea', 'xor', 'test', 'cmp', 'jmp', 'and', 'movzx']);
    return ok.has(Instruction.parse(addr).mnemonic);
  } catch (e) { return false; }
}
function attachChecked(key, rva) {
  try {
    const a = BASE.add(rva);
    if (!saneEntry(a)) throw new Error('prologue sanity failed at ' + a);
    stats[key] = mkStat(key); attachTimed(a, stats[key]); installed[key] = a.toString();
  } catch (e) { errors[key] = String(e); }
}
attachChecked('gmClientUseTime', RVA_GMCLIENT_USETIME);
attachChecked('inputUseTime', RVA_INPUT_USETIME);
// Render span: StartFrame enter .. EndFrame leave, reported as renderSpan (n = frames).
stats.renderSpan = mkStat('renderSpan');
try {
  const st = BASE.add(RVA_SCENE_START), en = BASE.add(RVA_SCENE_END);
  if (!saneEntry(st) || !saneEntry(en)) throw new Error('SceneTool prologue sanity failed');
  const r = stats.renderSpan; let t0 = -1;
  Interceptor.attach(st, { onEnter() { t0 = nowMs(); } });
  Interceptor.attach(en, { onLeave() {
    if (t0 < 0) return;
    const d = nowMs() - t0; t0 = -1;
    r.n++; r.inside += d; if (d > r.maxInside) r.maxInside = d;
  } });
  installed.renderSpan = st.toString() + '..' + en.toString();
} catch (e) { errors.renderSpan = String(e); }

// d3d9!EndScene -- run-time resolved (throwaway HAL device; Decal-guarded by the include).
// Its first entry also hands us the client's REAL device (args[0]); from that device's
// vtable we read the code addresses of IDirect3DDevice9::Present (slot 17) and, via
// GetSwapChain(0) (slot 14; AddRef'd, so Released right after), IDirect3DSwapChain9::Present
// (slot 3). AC presents through the SWAPCHAIN (present_hook.cpp header), and Present -- not
// EndScene -- is where the D3D9 runtime/UMD waits on the GPU, so it is the call that must be
// timed to split "client simulation" from "waiting on the GPU". Reading vtable slots is a
// read; GetSwapChain is the one client-device call, made on the render thread inside
// EndScene as the rules require. Both addresses must lie inside d3d9.dll or we refuse them.
let presentResolved = false;
function d3d9Range(p) {
  const m = Process.getModuleByName('d3d9.dll');
  const rel = p.sub(m.base).toInt32();
  return rel >= 0 && rel < m.size;
}
function resolvePresentFromDevice(dev) {
  presentResolved = true;
  const found = {};
  try {
    const vt = dev.readPointer();
    const devPresent = vt.add(17 * Process.pointerSize).readPointer();
    if (d3d9Range(devPresent)) found.devicePresent = devPresent;
    else errors.devicePresent = 'device vtbl[17] outside d3d9.dll: ' + devPresent;
    const GetSwapChain = new NativeFunction(vt.add(14 * Process.pointerSize).readPointer(), 'int',
      ['pointer', 'uint', 'pointer'], 'stdcall');
    const out = Memory.alloc(Process.pointerSize); out.writePointer(ptr(0));
    const hr = GetSwapChain(dev, 0, out);
    const sc = out.readPointer();
    if (hr === 0 && !sc.isNull()) {
      const svt = sc.readPointer();
      const scPresent = svt.add(3 * Process.pointerSize).readPointer();
      if (d3d9Range(scPresent)) found.swapchainPresent = scPresent;
      else errors.swapchainPresent = 'swapchain vtbl[3] outside d3d9.dll: ' + scPresent;
      const Release = new NativeFunction(svt.add(2 * Process.pointerSize).readPointer(), 'uint', ['pointer'], 'stdcall');
      Release(sc);
    } else { errors.swapchainPresent = 'GetSwapChain hr=0x' + (hr >>> 0).toString(16); }
  } catch (e) { errors.present = String(e); }
  // Attach OUTSIDE the EndScene callback (next JS turn), never from inside a live detour.
  setTimeout(() => {
    for (const k of Object.keys(found)) {
      try { stats[k] = mkStat(k); attachTimed(found[k], stats[k]); installed[k] = found[k].toString(); }
      catch (e) { errors[k] = String(e); }
    }
    send({ type: 'present_resolved', installed, errors });
  }, 0);
}
try {
  const es = resolveEndScene();
  stats.endScene = mkStat('endScene');
  const s = stats.endScene;
  Interceptor.attach(es, {
    onEnter(args) {
      const t = nowMs();
      if (s.depth++ === 0) {
        if (s.lastEnter >= 0) { const gap = t - s.lastEnter; if (gap > s.maxGap) s.maxGap = gap; }
        s.lastEnter = t; this.t0 = t;
      }
      if (!presentResolved) resolvePresentFromDevice(args[0]);
      else if (WALK > 0 && s.depth === 1) walk.tick();
    },
    onLeave() {
      if (--s.depth === 0) { const d = nowMs() - this.t0; s.n++; s.inside += d; if (d > s.maxInside) s.maxInside = d; }
    }
  });
  installed.endScene = es.toString() + ' rva ' + endSceneRva(es);
} catch (e) { errors.endScene = String(e); }

// WDDM kernel thunks: where a full GPU queue actually blocks the caller. On this OS the
// D3D9 runtime does NOT go through D3DKMTRender/D3DKMTPresent (verified live 2026-09-15:
// hooks on gdi32 and on the win32u NtGdiDdDDIRender/Present stubs saw 0 hits while the
// client presented ~340/s). Rather than guess the next name, attach to EVERY win32u
// NtGdiDdDDI* export and report only the ones that fire, with time inside each. Exports,
// so no address trust needed; attach-only, never replace.
const kmtStats = {};
let kmtAttached = 0;
try {
  const w = Process.getModuleByName('win32u.dll');
  for (const ex of w.enumerateExports()) {
    if (ex.type !== 'function' || !ex.name.startsWith('NtGdiDdDDI')) continue;
    const s = mkStat(ex.name);
    kmtStats[ex.name] = s;
    try { attachTimed(ex.address, s); kmtAttached++; } catch (e) { errors['kmt:' + ex.name] = String(e); }
  }
  installed.kmt = 'win32u NtGdiDdDDI* attached: ' + kmtAttached;
} catch (e) { errors.kmt = String(e); }

send({ type: 'installed', installed, errors, qpcFreq: FREQ });

// Optional movement (reproduces the "worsens while driving around" report: dressing and
// landblocks stream as the character travels). OFF unless a wrapper script defines
// WALK_SECONDS > 0 before including this file (see frame_cadence_walk.js). Mechanism is
// the bridge's own input path: ACCmdInterp::SetMotion(this, motion, fOn) (RVA 0x18C140,
// prototype authoritative in re/offsets/client-functions.md / bridge/src/input_apply.cpp),
// called on the render thread from the EndScene tick. The instance is found the way
// later_actions_probe.js finds it: scan rw memory for the ACCmdInterp vtable pointer and
// require instance+8 == the player CPhysicsObj. Walk forward, with a short left turn every
// few seconds so a wall does not end the run; every motion is switched OFF at WALK_SECONDS,
// before the collector unloads us (a leftover motion would keep the character walking).
const WALK = (typeof WALK_SECONDS !== 'undefined') ? (WALK_SECONDS | 0) : 0;
const MOTION_WALK_FORWARD = 0x45000005, MOTION_TURN_LEFT = 0x6500000E;
const walk = { inst: null, started: -1, on: false, turning: false, done: false, err: null };
if (WALK > 0) {
  const fSetMotion = new NativeFunction(BASE.add(0x18C140), 'void', ['pointer', 'uint32', 'int'], 'thiscall');
  const CMDINTERP_VT = BASE.add(0x3E4BD0);
  const PLAYER_PP = BASE.add(0x444D68);
  function findCmdInterp() {
    const a = CMDINTERP_VT.toUInt32();
    const pat = [a & 0xff, (a >> 8) & 0xff, (a >> 16) & 0xff, (a >> 24) & 0xff]
      .map((b) => b.toString(16).padStart(2, '0')).join(' ');
    const pl = PLAYER_PP.readPointer();
    if (pl.isNull()) return null;
    for (const r of Process.enumerateRanges('rw-')) {
      let hits = [];
      try { hits = Memory.scanSync(r.base, r.size, pat); } catch (e) { continue; }
      for (const h of hits) {
        try { if (h.address.readPointer().equals(CMDINTERP_VT) && h.address.add(8).readPointer().equals(pl)) return h.address; }
        catch (e) {}
      }
    }
    return null;
  }
  // Driven from the EndScene tick (render thread). Cheap after the one-time scan.
  function walkTick() {
    if (walk.done || walk.err) return;
    try {
      const t = nowMs();
      if (walk.inst === null) {
        walk.inst = findCmdInterp();
        if (walk.inst === null) { walk.err = 'ACCmdInterp instance not found'; send({ type: 'walk', err: walk.err }); return; }
        walk.started = t;
        fSetMotion(walk.inst, MOTION_WALK_FORWARD, 1); walk.on = true;
        send({ type: 'walk', state: 'start', inst: walk.inst.toString(), seconds: WALK });
        return;
      }
      const el = (t - walk.started) / 1000;
      if (el >= WALK) {
        if (walk.turning) fSetMotion(walk.inst, MOTION_TURN_LEFT, 0);
        fSetMotion(walk.inst, MOTION_WALK_FORWARD, 0);
        walk.on = false; walk.turning = false; walk.done = true;
        send({ type: 'walk', state: 'stop' });
        return;
      }
      // turn left during the last second of every 4s block
      const wantTurn = (el % 4) >= 3;
      if (wantTurn !== walk.turning) { fSetMotion(walk.inst, MOTION_TURN_LEFT, wantTurn ? 1 : 0); walk.turning = wantTurn; }
    } catch (e) { walk.err = String(e); send({ type: 'walk', err: walk.err }); }
  }
  walk.tick = walkTick;
}

// Per-second report. Values are ms unless noted; n = calls in the window.
let sec = 0;
const timer = setInterval(() => {
  sec++;
  const out = { type: 'tick', sec };
  for (const k of Object.keys(stats)) {
    const s = stats[k];
    out[k] = { n: s.n, insideMs: +s.inside.toFixed(1), maxInsideMs: +s.maxInside.toFixed(1), maxGapMs: +s.maxGap.toFixed(1) };
    reset(s);
  }
  const kmt = {};
  for (const k of Object.keys(kmtStats)) {
    const s = kmtStats[k];
    if (s.n > 0) kmt[k.replace('NtGdiDdDDI', '')] = { n: s.n, insideMs: +s.inside.toFixed(1), maxInsideMs: +s.maxInside.toFixed(1) };
    reset(s);
  }
  out.kmt = kmt;
  if (WALK > 0) out.walk = { on: walk.on, turning: walk.turning, done: walk.done, err: walk.err };
  send(out);
}, 1000);
