// di_probe.js -- observe how AC reads DirectInput8 (read-only).
//
// DI8 device vtables are shared from dinput8.dll, so a throwaway device gives us
// the GetDeviceState (vtbl 9) / GetDeviceData (vtbl 10) code addresses that the
// client's real devices also use. We hook both and count calls, bucketed by the
// state size (cb=256 => keyboard, cb=16/20 => mouse) -- telling us AC's input path
// and the exact place to inject for Phase 6 write-back.
'use strict';

// EndScene resolution -- the shared, Decal-safe resolver, used by the frame-counter
// sanity hook below. Never hardcode a d3d9.dll RVA: d3d9.dll is a system dll and Windows
// Update moves its internals (the 0x666D0 this file used to trust now lands mid-function,
// so the "proves AC renders" counter proved nothing). See _endscene.js for the rule, the
// ADR 0008 B0(a) Decal guard this probe never had, and the incident.
//
// If a loader does not substitute this marker it stays a comment, resolveEndScene is
// undefined, and the try/catch at the hook records the ReferenceError as g_pumpError: no
// hook, honest error, live client.
// #include _endscene.js

// null once the EndScene counter hook is live; otherwise why we refused to install it.
// This probe has no main-thread queue, so nothing else depends on it -- the `pump` event
// is how the failure becomes visible instead of a silently-missing counter.
let g_pumpError = 'EndScene not resolved';

const PSZ = Process.pointerSize;
function exp(m, n) { return Process.getModuleByName(m).getExportByName(n); }
function vfn(obj, idx, ret, args) {
  return new NativeFunction(obj.readPointer().add(idx * PSZ).readPointer(), ret, args, 'stdcall');
}
function guid(bytes) { const m = Memory.alloc(16); m.writeByteArray(bytes); return m; }

const DI8Create = new NativeFunction(exp('dinput8.dll', 'DirectInput8Create'), 'int',
  ['pointer', 'uint', 'pointer', 'pointer', 'pointer'], 'stdcall');
const GetModuleHandleW = new NativeFunction(exp('kernel32.dll', 'GetModuleHandleW'), 'pointer', ['pointer'], 'stdcall');

const IID_IDirectInput8A = guid([0x30, 0x80, 0x79, 0xBF, 0x3A, 0x48, 0xA2, 0x4D, 0xAA, 0x99, 0x5D, 0x64, 0xED, 0x36, 0x97, 0x00]);
const GUID_SysKeyboard = guid([0x61, 0x2B, 0x1D, 0x6F, 0xA0, 0xD5, 0xCF, 0x11, 0xBF, 0xC7, 0x44, 0x45, 0x53, 0x54, 0x00, 0x00]);

function deviceMethods() {
  const ppDI = Memory.alloc(PSZ);
  let hr = DI8Create(GetModuleHandleW(NULL), 0x0800, IID_IDirectInput8A, ppDI, NULL);
  if (hr !== 0) throw new Error('DirectInput8Create 0x' + (hr >>> 0).toString(16));
  const di = ppDI.readPointer();
  const CreateDevice = vfn(di, 3, 'int', ['pointer', 'pointer', 'pointer', 'pointer']);
  const ppDev = Memory.alloc(PSZ);
  hr = CreateDevice(di, GUID_SysKeyboard, ppDev, NULL);
  if (hr !== 0) { vfn(di, 2, 'uint', ['pointer'])(di); throw new Error('CreateDevice 0x' + (hr >>> 0).toString(16)); }
  const dev = ppDev.readPointer();
  const vt = dev.readPointer();
  const m = {
    acquire: vt.add(7 * PSZ).readPointer(),
    gds: vt.add(9 * PSZ).readPointer(),
    gdd: vt.add(10 * PSZ).readPointer(),
    poll: vt.add(25 * PSZ).readPointer(),
  };
  vfn(dev, 2, 'uint', ['pointer'])(dev);
  vfn(di, 2, 'uint', ['pointer'])(di);
  return m;
}

const counts = {};
function bump(k) { counts[k] = (counts[k] || 0) + 1; }
let lastReport = 0;
function maybeReport() { const n = Date.now(); if (n - lastReport > 1000) { lastReport = n; send({ type: 'counts', counts: counts }); } }

try {
  const m = deviceMethods();
  send({ type: 'info', gds: m.gds.toString(), gdd: m.gdd.toString(), acquire: m.acquire.toString(), poll: m.poll.toString() });

  // Sanity: EndScene is known to fire every frame -- proves the hook mechanism + that AC renders.
  try {
    // Resolves (with the retry CreateDevice needs over RDP) and sanity-checks, or throws.
    const endscene = resolveEndScene();
    Interceptor.attach(endscene, { onEnter() { bump('EndScene'); maybeReport(); } });
    g_pumpError = null;
    send({ type: 'pump', ok: true, endScene: endscene.toString(), rva: endSceneRva(endscene) });
  } catch (e) {
    // No fallback RVA on purpose: a guessed address is what broke this in the first
    // place. Swallowing this (as the old `catch (e) {}` did) is what made a stale RVA
    // look like "AC is not rendering" -- report it instead. The DI hooks below are
    // independent of EndScene and still install.
    g_pumpError = String(e && e.message ? e.message : e);
    send({ type: 'pump', ok: false, error: g_pumpError });
  }
  Interceptor.attach(m.acquire, { onEnter() { bump('Acquire'); maybeReport(); } });
  Interceptor.attach(m.poll, { onEnter() { bump('Poll'); maybeReport(); } });

  Interceptor.attach(m.gds, {  // GetDeviceState(this, cbData, lpvData)
    onEnter(args) {
      this.cb = args[1].toUInt32();
      this.buf = args[2];
    },
    onLeave() {
      // For the keyboard (cb=256), note how many keys are currently down (sanity).
      let down = -1;
      if (this.cb === 256) {
        down = 0;
        for (let i = 0; i < 256; i++) { if ((this.buf.add(i).readU8() & 0x80) !== 0) down++; }
      }
      bump('GetDeviceState cb=' + this.cb + (this.cb === 256 ? (' keysDown=' + down) : ''));
      maybeReport();
    }
  });
  Interceptor.attach(m.gdd, {  // GetDeviceData(this, cbObjectData, rgdod, pdwInOut, flags)
    onEnter(args) {
      const cbObj = args[1].toUInt32();
      let inCount = -1; try { inCount = args[3].readU32(); } catch (e) {}
      bump('GetDeviceData cbObj=' + cbObj + ' inCount=' + inCount);
      maybeReport();
    }
  });
} catch (e) { send({ type: 'fatal', msg: '' + e }); }
