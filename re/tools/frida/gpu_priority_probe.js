// gpu_priority_probe.js -- #1413 mitigation experiment: does raising THIS process's GPU
// scheduling priority class shorten the EndScene semaphore wait?
//
// frame_stall_probe.js proved the mirror stall is the NVIDIA UMD waiting inside d3d9
// EndScene (a Semaphore, 1000 ms timeout, signaled at ~550 ms) for the GPU to drain the
// client's queued work while the UE editor saturates the GPU. The Windows GPU scheduler
// favors the foreground process; D3DKMTSetProcessSchedulingPriorityClass lets a process
// ask for a higher class for itself. This probe:
//   1. reads the current class (D3DKMTGetProcessSchedulingPriorityClass),
//   2. measures frames for BASELINE_S seconds (the caller is expected to be turning),
//   3. sets the class to HIGH (falls back to ABOVE_NORMAL if HIGH is refused),
//   4. measures again for TEST_S seconds,
//   5. RESTORES the original class before the collector unloads it.
// Everything is process-local and reversible; nothing is patched. Frame timing brackets
// the client's own RenderDeviceD3D::EndScene (pristine acclient function, RVA 0x1A0E10),
// because timing the MinHook'd d3d9 EndScene address with Interceptor reads ~1 ms while
// the raw backtrace shows the wait beneath it (Frida/MinHook interplay -- time the caller).
'use strict';

const BASELINE_S = 6, TEST_S = 8;
const PRIORITY_CLASS = { 0: 'IDLE', 1: 'BELOW_NORMAL', 2: 'NORMAL', 3: 'ABOVE_NORMAL', 4: 'HIGH', 5: 'REALTIME' };

const BASE = Process.getModuleByName('acclient.exe').base;
const k32 = Process.getModuleByName('kernel32.dll');
const QPC = new NativeFunction(k32.getExportByName('QueryPerformanceCounter'), 'int', ['pointer'], 'stdcall');
const QPF = new NativeFunction(k32.getExportByName('QueryPerformanceFrequency'), 'int', ['pointer'], 'stdcall');
const qbuf = Memory.alloc(8); QPF(qbuf); const FREQ = qbuf.readU64().toNumber();
function nowMs() { QPC(qbuf); return qbuf.readU64().toNumber() * 1000 / FREQ; }

function exp(mod, name) { const m = Process.findModuleByName(mod); return m ? m.findExportByName(name) : null; }
const GetCls = new NativeFunction(exp('gdi32.dll', 'D3DKMTGetProcessSchedulingPriorityClass'), 'uint32', ['pointer', 'pointer'], 'stdcall');
const SetCls = new NativeFunction(exp('gdi32.dll', 'D3DKMTSetProcessSchedulingPriorityClass'), 'uint32', ['pointer', 'uint32'], 'stdcall');
const hProc = ptr(-1);  // GetCurrentProcess() pseudo-handle

function getClass() { const out = Memory.alloc(4); const st = GetCls(hProc, out); return { status: '0x' + (st >>> 0).toString(16), cls: st === 0 ? out.readU32() : null }; }
function setClass(c) { const st = SetCls(hProc, c); return '0x' + (st >>> 0).toString(16); }

// ---- frame timing on RenderDeviceD3D::EndScene ----
const RVA_RDD_ENDSCENE = 0x1A0E10;
const es = BASE.add(RVA_RDD_ENDSCENE);
const first = Instruction.parse(es);
if (!new Set(['push', 'mov', 'sub', 'lea', 'xor', 'test', 'cmp']).has(first.mnemonic)) throw new Error('RenderDeviceD3D::EndScene prologue unexpected: ' + first);
const win = { n: 0, ms: 0, max: 0, over100: 0 };
Interceptor.attach(es, {
  onEnter() { this.t0 = nowMs(); },
  onLeave() { const d = nowMs() - this.t0; win.n++; win.ms += d; if (d > win.max) win.max = d; if (d > 100) win.over100++; }
});
function snap(label) {
  const o = { type: 'window', label, endScenes: win.n, avgMs: win.n ? +(win.ms / win.n).toFixed(1) : 0, maxMs: +win.max.toFixed(1), over100ms: win.over100 };
  win.n = 0; win.ms = 0; win.max = 0; win.over100 = 0;
  return o;
}

const orig = getClass();
send({ type: 'start', original: orig, originalName: PRIORITY_CLASS[orig.cls], baselineSeconds: BASELINE_S, testSeconds: TEST_S });

let phase = 'baseline', sec = 0, applied = null;
const timer = setInterval(() => {
  sec++;
  const s = snap(phase); s.sec = sec; send(s);
  if (phase === 'baseline' && sec >= BASELINE_S) {
    // Raise. HIGH first; if the kernel refuses (privilege), ABOVE_NORMAL.
    let st = setClass(4); applied = 4;
    if (st !== '0x0') { st = setClass(3); applied = 3; }
    const now = getClass();
    send({ type: 'raise', requested: PRIORITY_CLASS[applied], status: st, nowClass: now.cls, nowName: PRIORITY_CLASS[now.cls] });
    phase = 'raised'; snap('discard');
  } else if (phase === 'raised' && sec >= BASELINE_S + TEST_S) {
    const st = orig.cls !== null ? setClass(orig.cls) : 'skipped (original unknown)';
    const now = getClass();
    send({ type: 'restore', status: st, nowClass: now.cls, nowName: PRIORITY_CLASS[now.cls] });
    phase = 'restored';
  }
}, 1000);
