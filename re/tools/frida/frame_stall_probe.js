// frame_stall_probe.js -- #1413: WHAT inside the client's render pass takes hundreds of ms?
//
// frame_cadence_probe.js showed that while the view turns the whole stall sits inside
// SceneTool::StartFrame..EndFrame (570-610 ms per frame), not in Present or the kernel
// submits. This probe attributes that time two ways, both attach-only:
//
//  1. DIRECT timers on the suspects, reported per LONG frame (render span > LONG_MS):
//     TexMerge::MakeNewSurface, CSurface::UseTextureMap, CSurface::releaseCustomSurface,
//     Render::FlushGraphicsResources, CPhysicsPart::SetTextureMap (bridge-hooked), the
//     D3D9 device's CreateTexture / CreateVertexBuffer / CreateIndexBuffer (live vtable),
//     ntdll NtReadFile / NtCreateFile (DAT loads), win32u Lock2 / CreateAllocation.
//  2. SAMPLED backtraces: from hot leaves the render thread hits constantly (device
//     DrawIndexedPrimitive / SetTexture, QueryPerformanceCounter, GetTickCount, timeGetTime,
//     NtReadFile, the WDDM submit/wait thunks), once the current render span has already
//     run past SAMPLE_AFTER_MS, at most one sample per SAMPLE_EVERY_MS. Each frame of the
//     backtrace is bucketed by module (+RVA for acclient/acbridge), giving inclusive counts
//     per module and a leaf histogram, so the long frames land on a module and address.
//
// RVAs: acclient.exe has no ASLR; each is prologue-checked (pristine or bridge-MinHooked E9).
'use strict';

// #include _endscene.js

const LONG_MS = 20, SAMPLE_AFTER_MS = 10, SAMPLE_EVERY_MS = 2;
const BASE = Process.getModuleByName('acclient.exe').base;
const PSZ = Process.pointerSize;

const k32 = Process.getModuleByName('kernel32.dll');
// Clock through ntdll's RtlQueryPerformanceCounter, NOT kernel32!QueryPerformanceCounter:
// the sampler below hooks the kernel32 export, so timing through it from inside its own
// callback would re-enter the hook (Frida suppresses same-thread re-entry, but do not lean on it).
const QPC = new NativeFunction(Process.getModuleByName('ntdll.dll').getExportByName('RtlQueryPerformanceCounter'), 'int', ['pointer'], 'stdcall');
const QPF = new NativeFunction(k32.getExportByName('QueryPerformanceFrequency'), 'int', ['pointer'], 'stdcall');
const qbuf = Memory.alloc(8); QPF(qbuf); const FREQ = qbuf.readU64().toNumber();
function nowMs() { QPC(qbuf); return qbuf.readU64().toNumber() * 1000 / FREQ; }

const installed = {}, errors = {};
let renderTid = 0;

// ---- render span -------------------------------------------------------------------
const RVA_SCENE_START = 0x3E6A0, RVA_SCENE_END = 0x3FCD0;
const span = { t0: -1, n: 0, inside: 0, max: 0, longFrames: 0 };
// per-frame counters for the direct suspects; snapshotted into `longs` when a frame is long
const cur = {};           // key -> {n, ms}
const longs = [];         // up to 8 long-frame records per tick
let lastSample = 0, samplesThisFrame = 0, totalSamples = 0;
function bump(key, ms) { const c = cur[key] || (cur[key] = { n: 0, ms: 0 }); c.n++; c.ms += ms; }
function resetCur() { for (const k of Object.keys(cur)) delete cur[k]; }

function prologueOk(addr) {
  try {
    const b0 = addr.readU8(); if (b0 === 0xE9) return 'bridge-hooked';
    const ok = new Set(['push', 'mov', 'sub', 'lea', 'xor', 'test', 'cmp', 'jmp', 'and', 'movzx']);
    const i = Instruction.parse(addr); return ok.has(i.mnemonic) ? i.toString() : null;
  } catch (e) { return null; }
}
function timed(key, addr) {
  Interceptor.attach(addr, {
    onEnter() { this.t0 = nowMs(); },
    onLeave() { bump(key, nowMs() - this.t0); }
  });
}
function attachSuspect(key, rva) {
  try {
    const a = BASE.add(rva); const p = prologueOk(a);
    if (!p) throw new Error('prologue sanity failed at ' + a);
    timed(key, a); installed[key] = a.toString() + ' (' + p + ')';
  } catch (e) { errors[key] = String(e); }
}
try {
  const st = BASE.add(RVA_SCENE_START), en = BASE.add(RVA_SCENE_END);
  if (!prologueOk(st) || !prologueOk(en)) throw new Error('SceneTool prologue sanity failed');
  Interceptor.attach(st, { onEnter() {
    span.t0 = nowMs(); resetCur(); samplesThisFrame = 0;
    slowest.ms = 0; slowest.key = null; slowest.caller = null;
  } });
  Interceptor.attach(en, { onLeave() {
    if (span.t0 < 0) return;
    const d = nowMs() - span.t0; span.t0 = -1;
    span.n++; span.inside += d; if (d > span.max) span.max = d;
    if (d > LONG_MS) {
      span.longFrames++;
      if (longs.length < 6) {
        const rec = { ms: +d.toFixed(1), samples: samplesThisFrame,
                      slowestCall: { ms: +slowest.ms.toFixed(1), method: slowest.key, caller: slowest.caller } };
        // top 8 timed keys by ms inside this frame (client suspects, system thunks, device slots)
        const keys = Object.keys(cur).sort((a, b) => cur[b].ms - cur[a].ms).slice(0, 8);
        rec.top = keys.map((k) => [k, cur[k].n, +cur[k].ms.toFixed(1)]);
        longs.push(rec);
      }
    }
  } });
  installed.renderSpan = st.toString() + '..' + en.toString();
} catch (e) { errors.renderSpan = String(e); }

// ---- direct suspects (client) ------------------------------------------------------
attachSuspect('TexMerge_MakeNewSurface', 0x105410);
attachSuspect('CSurface_UseTextureMap', 0x137090);
attachSuspect('CSurface_releaseCustomSurface', 0x136C10);
attachSuspect('Render_FlushGraphicsResources', 0x14E260);
attachSuspect('CPhysicsPart_SetTextureMap', 0x10E900);
attachSuspect('SmartBox_set_mid_radius', 0x531C0);
// Run 5's raw backtrace: ... nvd3dum < d3d9 < acbridge (overlay EndScene wrapper in device
// slot 42) < RenderDeviceD3D::EndScene 0x5a0e10 < SceneTool::EndFrame < Client::UseTime.
// Time the client's own EndScene wrapper -- a pristine acclient function, so no hook
// interplay -- and SceneTool::EndFrame itself.
attachSuspect('RenderDeviceD3D_EndScene', 0x1A0E10);
attachSuspect('SceneTool_EndFrame', RVA_SCENE_END);

// ---- direct suspects (system) ------------------------------------------------------
function sysExport(mod, name) { const m = Process.findModuleByName(mod); return m ? m.findExportByName(name) : null; }
for (const [key, mod, name] of [
  ['NtReadFile', 'ntdll.dll', 'NtReadFile'], ['NtCreateFile', 'ntdll.dll', 'NtCreateFile'],
  ['kmt_Lock2', 'win32u.dll', 'NtGdiDdDDILock2'], ['kmt_CreateAllocation', 'win32u.dll', 'NtGdiDdDDICreateAllocation'],
  ['kmt_Submit', 'win32u.dll', 'NtGdiDdDDISubmitCommandToHwQueue'], ['kmt_WaitCpu', 'win32u.dll', 'NtGdiDdDDIWaitForSynchronizationObjectFromCpu'],
]) {
  try { const a = sysExport(mod, name); if (!a) throw new Error('no export'); timed(key, a); installed[key] = mod + '!' + name; }
  catch (e) { errors[key] = String(e); }
}

// ---- sampling ----------------------------------------------------------------------
const incl = {};   // module (or module!rva bucket) -> inclusive count
const leaf = {};   // first non-system frame -> count
const SYS = new Set(['ntdll.dll', 'kernel32.dll', 'kernelbase.dll', 'win32u.dll', 'gdi32.dll', 'gdi32full.dll', 'winmm.dll', 'winmmbase.dll', 'frida-agent-32.dll']);
function bucket(addr) {
  const m = Process.findModuleByAddress(addr);
  if (!m) return '?';
  if (m.name === 'acclient.exe' || m.name === 'acbridge.dll') {
    // 4 KiB buckets keep the histogram small but still point at a function neighbourhood
    const rva = addr.sub(m.base).toUInt32();
    return m.name + '!0x' + (rva & ~0xFFF).toString(16);
  }
  return m.name;
}
function sample(ctx) {
  if (span.t0 < 0) return;
  const t = nowMs();
  if (t - span.t0 < SAMPLE_AFTER_MS || t - lastSample < SAMPLE_EVERY_MS) return;
  if (renderTid && Process.getCurrentThreadId() !== renderTid) return;
  lastSample = t; samplesThisFrame++; totalSamples++;
  let bt;
  try { bt = Thread.backtrace(ctx, Backtracer.FUZZY).slice(0, 24); } catch (e) { return; }
  const seen = new Set(); let leafKey = null;
  for (const a of bt) {
    const b = bucket(a);
    const modName = b.split('!')[0];
    if (!seen.has(b)) { seen.add(b); incl[b] = (incl[b] || 0) + 1; }
    if (leafKey === null && !SYS.has(modName) && b !== '?') leafKey = b;
  }
  if (leafKey === null) leafKey = bt.length ? bucket(bt[0]) : '?';
  leaf[leafKey] = (leaf[leafKey] || 0) + 1;
}
function sampler(key, addr) {
  try {
    if (!addr) throw new Error('no address');
    Interceptor.attach(addr, { onEnter() { sample(this.context); } }); installed['sample_' + key] = addr.toString();
  } catch (e) { errors['sample_' + key] = String(e); }
}
sampler('QPC', k32.getExportByName('QueryPerformanceCounter'));
sampler('GetTickCount', k32.getExportByName('GetTickCount'));
sampler('timeGetTime', sysExport('winmm.dll', 'timeGetTime'));
sampler('NtReadFile', sysExport('ntdll.dll', 'NtReadFile'));
sampler('kmt_Submit', sysExport('win32u.dll', 'NtGdiDdDDISubmitCommandToHwQueue'));
sampler('kmt_WaitCpu', sysExport('win32u.dll', 'NtGdiDdDDIWaitForSynchronizationObjectFromCpu'));

// ---- live device: CreateTexture/CreateVertexBuffer/CreateIndexBuffer timers, Draw/SetTexture samplers
let devResolved = false;
function onDevice(dev) {
  devResolved = true;
  const found = [];
  try {
    const vt = dev.readPointer();
    const d3d9 = Process.getModuleByName('d3d9.dll');
    const slot = (i) => vt.add(i * PSZ).readPointer();
    const inD3d9 = (p) => { const r = p.sub(d3d9.base).toInt32(); return r >= 0 && r < d3d9.size; };
    for (const [key, idx, kind] of [['dev_SetTexture', 65, 's'], ['dev_DrawIndexedPrimitive', 82, 's'], ['dev_DrawPrimitive', 81, 's'],
                                    ['dev_DrawIndexedPrimitiveUP', 84, 's']]) {
      const a = slot(idx);
      if (inD3d9(a)) found.push([key, a, kind]); else errors[key] = 'vtbl slot outside d3d9.dll: ' + a;
    }
    // Every IDirect3DDevice9 method (119 slots), timed. Run 1 showed the render thread stuck in
    // ONE call for ~500 ms with a d3d9/nvd3dum leaf and no kernel time -- a user-mode wait
    // inside the D3D9 runtime/UMD. This names the method and its acclient caller.
    let n = 0;
    const seenAddr = new Set();
    // slot 42 (EndScene) is expected to point OUTSIDE d3d9 -- into the bridge's overlay
    // wrapper -- which is why the generic pass below skipped it. Record where it points and
    // time it anyway (attach-only), whatever module owns it.
    try {
      const es42 = slot(42); const m = Process.findModuleByAddress(es42);
      installed.slot42 = m ? m.name + '!0x' + es42.sub(m.base).toUInt32().toString(16) : es42.toString();
      found.push(['dev[42]', es42, 'd']); seenAddr.add(es42.toString()); n++;
    } catch (e) { errors.slot42 = String(e); }
    for (let i = 0; i < 119; i++) {
      const a = slot(i);
      if (!inD3d9(a) || seenAddr.has(a.toString())) continue;
      seenAddr.add(a.toString());
      found.push(['dev[' + i + ']', a, 'd']); n++;
    }
    installed.deviceSlots = n;
  } catch (e) { errors.device = String(e); }
  setTimeout(() => {
    for (const [key, a, kind] of found) {
      try {
        if (kind === 'd') {
          const idx = parseInt(key.slice(4), 10);
          Interceptor.attach(a, {
            onEnter(args) {
              this.t0 = nowMs(); this.ra = this.returnAddress;
              if (idx === 100) hookResource('vb', args[2], 11, 12);        // SetStreamSource(stream, pVB, off, stride)
              else if (idx === 104) hookResource('ib', args[1], 11, 12);   // SetIndices(pIB)
              else if (idx === 65) hookResource('tex', args[2], 19, 20);   // SetTexture(stage, pTex)
            },
            onLeave() {
              const d = nowMs() - this.t0; bump(key, d);
              if (d > slowest.ms) { slowest.ms = d; slowest.key = key; slowest.caller = callerOf(this.ra); }
            }
          });
        } else sampler(key, a);
      } catch (e) { errors[key] = String(e); }
    }
    send({ type: 'device_resolved', installed, errors });
  }, 0);
}
// ---- resource interfaces (NOT device methods): Lock / LockRect --------------------
// Run 2 showed ALL device methods together cost ~10 ms of a 560 ms frame and no single one
// exceeded 0.5 ms, while the render thread hit no sampling point for most of the frame and
// the few leaves were nvd3dum. A Lock on a GPU-busy resource is serviced inside the UMD as a
// user-mode wait with no device method and no kernel thunk on the stack -- exactly that shape.
// All instances of a d3d9 resource class share one vtable, so the first IDirect3DVertexBuffer9
// / IndexBuffer9 / BaseTexture9 the client binds (SetStreamSource arg2 / SetIndices arg1 /
// SetTexture arg2) gives the class's Lock (slot 11) / LockRect (slot 19) code address.
const resHooked = { vb: false, ib: false, tex: false };
function hookResource(kind, obj, lockSlot, unlockSlot) {
  if (resHooked[kind] || obj.isNull()) return;
  resHooked[kind] = true;
  try {
    const vt = obj.readPointer();
    const d3d9 = Process.getModuleByName('d3d9.dll');
    const inD3d9 = (p) => { const r = p.sub(d3d9.base).toInt32(); return r >= 0 && r < d3d9.size; };
    const lock = vt.add(lockSlot * PSZ).readPointer(), unlock = vt.add(unlockSlot * PSZ).readPointer();
    if (!inD3d9(lock) || !inD3d9(unlock)) { errors[kind + '_Lock'] = 'outside d3d9.dll'; return; }
    setTimeout(() => {
      for (const [key, a] of [[kind + '_Lock', lock], [kind + '_Unlock', unlock]]) {
        try {
          Interceptor.attach(a, {
            onEnter(args) { this.t0 = nowMs(); this.ra = this.returnAddress; this.flags = key.endsWith('_Lock') ? (kind === 'tex' ? args[4] : args[4]) : null; },
            onLeave() {
              const d = nowMs() - this.t0; bump(key, d);
              if (d > slowest.ms) { slowest.ms = d; slowest.key = key + (this.flags !== null ? ' flags=0x' + this.flags.toUInt32().toString(16) : ''); slowest.caller = callerOf(this.ra); }
            }
          });
          installed[key] = a.toString();
        } catch (e) { errors[key] = String(e); }
      }
      send({ type: 'resource_resolved', kind, installed, errors });
    }, 0);
  } catch (e) { errors[kind] = String(e); }
}
// Kernel waits/yields, RENDER THREAD ONLY (run 3 summed them process-wide -- ~2.1 s of
// NtWaitForSingleObject per 0.56 s frame -- which is other threads; useless). For a wait on
// the render thread longer than WAIT_BT_MS, record the handle and a bucketed backtrace so
// the wait lands on a caller (acclient / acbridge / d3d9 / nvd3dum).
const WAIT_BT_MS = 2;
const waitCallers = {};   // "key|handle|frames..." -> {n, ms}
let waitBtBudget = 300;
// Run 4: every long frame was ONE NtWaitForSingleObject on the same handle (0x7c8), ~500-550
// ms, from nvd3dum under d3d9. Characterize it: object type (NtQueryObject), the timeout the
// caller passed, the wait's return status (0 = signaled, 0x102 = STATUS_TIMEOUT), and a full
// raw backtrace (module!rva, 32 frames) for the first few long waits per tick so the d3d9
// entry point and the acclient call site are reachable.
const NtQueryObject = new NativeFunction(sysExport('ntdll.dll', 'NtQueryObject'), 'uint32',
  ['pointer', 'uint32', 'pointer', 'uint32', 'pointer'], 'stdcall');
const handleTypes = {};
function handleType(h) {
  const k = h.toString();
  if (handleTypes[k] !== undefined) return handleTypes[k];
  try {
    const buf = Memory.alloc(0x200); const ret = Memory.alloc(4);
    const st = NtQueryObject(h, 2 /* ObjectTypeInformation */, buf, 0x200, ret);
    // PUBLIC_OBJECT_TYPE_INFORMATION: UNICODE_STRING TypeName {USHORT Length, USHORT Max, PWSTR Buffer}
    handleTypes[k] = st === 0 ? buf.add(4).readPointer().readUtf16String(buf.readU16() / 2) : ('status 0x' + (st >>> 0).toString(16));
  } catch (e) { handleTypes[k] = 'err ' + e; }
  return handleTypes[k];
}
function fullFrame(a) {
  const m = Process.findModuleByAddress(a);
  return m ? m.name + '!0x' + a.sub(m.base).toUInt32().toString(16) : a.toString();
}
const rawWaits = [];   // first RAW_WAITS per tick: {ms, handle, type, timeoutMs, status, bt[]}
const RAW_WAITS = 2;
function waitHook(key, name) {
  try {
    const a = sysExport('ntdll.dll', name); if (!a) throw new Error('no export');
    Interceptor.attach(a, {
      onEnter(args) {
        this.on = renderTid !== 0 && Process.getCurrentThreadId() === renderTid;
        if (!this.on) return;
        this.t0 = nowMs(); this.hp = args[0]; this.h = args[0].toString();
        // NtWaitForSingleObject(h, alertable, PLARGE_INTEGER timeout); NtWaitForMultipleObjects(n, h[], type, alertable, timeout)
        this.timeoutMs = null;
        try {
          const tp = key === 'NtWaitForSingleObject' ? args[2] : (key === 'NtWaitForMultipleObjects' ? args[4] : ptr(0));
          if (!tp.isNull()) { const v = tp.readS64().toNumber(); this.timeoutMs = v < 0 ? +(-v / 10000).toFixed(1) : 'abs'; }
        } catch (e) {}
        this.bt = null;
        if (waitBtBudget > 0) { try { this.bt = Thread.backtrace(this.context, Backtracer.FUZZY).slice(0, 32); } catch (e) {} }
      },
      onLeave(retval) {
        if (!this.on) return;
        const d = nowMs() - this.t0; bump(key, d);
        if (d > slowest.ms) { slowest.ms = d; slowest.key = key + ' h=' + this.h; slowest.caller = this.bt ? bucket(this.bt[0]) : '?'; }
        if (d >= WAIT_BT_MS && this.bt) {
          waitBtBudget--;
          const frames = this.bt.map(bucket).filter((b) => !SYS.has(b.split('!')[0])).slice(0, 6).join(' < ');
          const k = key + ' h=' + this.h + ' | ' + frames;
          const c = waitCallers[k] || (waitCallers[k] = { n: 0, ms: 0 }); c.n++; c.ms += d;
          if (d >= 50 && rawWaits.length < RAW_WAITS) {
            rawWaits.push({ ms: +d.toFixed(1), handle: this.h, type: handleType(this.hp), timeoutMs: this.timeoutMs,
                            status: '0x' + (retval.toUInt32() >>> 0).toString(16), bt: this.bt.map(fullFrame) });
          }
        }
      }
    });
    installed[key] = 'ntdll!' + name + ' (render thread only)';
  } catch (e) { errors[key] = String(e); }
}
waitHook('NtWaitForSingleObject', 'NtWaitForSingleObject');
waitHook('NtWaitForMultipleObjects', 'NtWaitForMultipleObjects');
waitHook('NtDelayExecution', 'NtDelayExecution');
waitHook('NtYieldExecution', 'NtYieldExecution');
// the client's own loader ticks (main thread): a render path that waits on a load shows here
attachSuspect('DBCache_UseTime', 0x14390);
attachSuspect('DBOCache_UseTime', 0x16AC0);
attachSuspect('AsyncCache_UseTime', 0x17710);

// slowest single timed call inside the current render span (reset per frame)
const slowest = { ms: 0, key: null, caller: null };
function callerOf(ra) {
  const m = Process.findModuleByAddress(ra);
  return m ? m.name + '!0x' + ra.sub(m.base).toUInt32().toString(16) : ra.toString();
}
try {
  const es = resolveEndScene();
  Interceptor.attach(es, { onEnter(args) {
    if (!renderTid) renderTid = Process.getCurrentThreadId();
    if (!devResolved) onDevice(args[0]);
  } });
  installed.endScene = es.toString() + ' rva ' + endSceneRva(es);
} catch (e) { errors.endScene = String(e); }

send({ type: 'installed', installed, errors, qpcFreq: FREQ, longMs: LONG_MS });

function top(obj, n) {
  return Object.keys(obj).sort((a, b) => obj[b] - obj[a]).slice(0, n).map((k) => [k, obj[k]]);
}
let sec = 0;
setInterval(() => {
  sec++;
  const out = { type: 'tick', sec,
    renderSpan: { n: span.n, insideMs: +span.inside.toFixed(1), maxMs: +span.max.toFixed(1), longFrames: span.longFrames },
    longFrames: longs.slice(),
    samples: totalSamples,
    inclusiveTop: top(incl, 14),
    leafTop: top(leaf, 14),
    renderThreadWaits: Object.keys(waitCallers).sort((a, b) => waitCallers[b].ms - waitCallers[a].ms).slice(0, 8)
      .map((k) => [k, waitCallers[k].n, +waitCallers[k].ms.toFixed(1)]),
  };
  out.rawWaits = rawWaits.slice(); rawWaits.length = 0;
  for (const k of Object.keys(waitCallers)) delete waitCallers[k];
  waitBtBudget = 300;
  span.n = 0; span.inside = 0; span.max = 0; span.longFrames = 0; longs.length = 0;
  totalSamples = 0; for (const k of Object.keys(incl)) delete incl[k]; for (const k of Object.keys(leaf)) delete leaf[k];
  send(out);
}, 1000);
