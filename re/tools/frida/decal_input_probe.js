// decal_input_probe.js -- determine how Decal/Virindi UI receives input.
//
// B0(d) for ADR 0008. Answers, read-only (no synthetic clicks required):
//   1. Who owns the main window proc?  If a Decal module subclassed the
//      "Turbine Device Class" window, posted window messages reach plugin UI
//      (PostMessage path viable). If it is acclient.exe, Decal does not use WM.
//   2. Who READS the DirectInput8 mouse/keyboard?  DI8 GetDeviceState (vtbl 9)
//      / GetDeviceData (vtbl 10) are shared dinput8.dll code; hooking them and
//      attributing the RETURN-ADDRESS module tells us whether acclient or a
//      Decal input DLL polls the devices -- and DI is FOREGROUND-gated, which
//      matters because Mattekar runs the client hidden/backgrounded.
//   3. (optional active) whether a posted WM_MOUSEMOVE reaches the window proc.
'use strict';

const PSZ = Process.pointerSize; // 4 (32-bit)
function exp(m, n) { return Process.getModuleByName(m).getExportByName(n); }
function vfn(obj, idx, ret, args) {
  return new NativeFunction(obj.readPointer().add(idx * PSZ).readPointer(), ret, args, 'stdcall');
}
function guid(bytes) { const m = Memory.alloc(16); m.writeByteArray(bytes); return m; }

const FindWindowW    = new NativeFunction(exp('user32.dll', 'FindWindowW'), 'pointer', ['pointer', 'pointer'], 'stdcall');
const GetWindowLongW = new NativeFunction(exp('user32.dll', 'GetWindowLongW'), 'int32', ['pointer', 'int'], 'stdcall');
const GetClassLongW  = new NativeFunction(exp('user32.dll', 'GetClassLongW'), 'uint32', ['pointer', 'int'], 'stdcall');

const _modCache = {};
function modOf(addr) {
  try {
    const key = addr.toString();
    if (_modCache[key]) return _modCache[key];
    const m = Process.findModuleByAddress(addr);
    const s = m ? (m.name + '+0x' + addr.sub(m.base).toString(16)) : ('?@' + addr);
    _modCache[key] = s; return s;
  } catch (e) { return '?@' + addr; }
}
function callerMod(retAddr) {
  try { const m = Process.findModuleByAddress(retAddr); return m ? m.name : ('?@' + retAddr); }
  catch (e) { return '??'; }
}

function reportStatic() {
  const cls = Memory.allocUtf16String('Turbine Device Class');
  const hwnd = FindWindowW(cls, NULL);
  const out = { type: 'static', hwnd: hwnd.toString() };
  if (!hwnd.isNull()) {
    const wp  = ptr(GetWindowLongW(hwnd, -4) >>> 0);   // GWL_WNDPROC
    const cwp = ptr(GetClassLongW(hwnd, -24) >>> 0);   // GCL_WNDPROC
    out.wndproc = wp.toString();  out.wndprocMod = modOf(wp);
    out.classWndproc = cwp.toString(); out.classWndprocMod = modOf(cwp);
    // Stash for the (optional) wndproc counter below.
    globalThis.__wndproc = wp;
    globalThis.__hwnd = hwnd;
  }
  out.modules = Process.enumerateModules()
    .filter(m => /decal|virindi|dinput|d3d9|acclient/i.test(m.name))
    .map(m => ({ name: m.name, base: m.base.toString(), size: m.size }));
  send(out);
}

// DI8 device method addresses (shared from dinput8.dll) via a throwaway device.
const DI8Create = new NativeFunction(exp('dinput8.dll', 'DirectInput8Create'), 'int',
  ['pointer', 'uint', 'pointer', 'pointer', 'pointer'], 'stdcall');
const GetModuleHandleW = new NativeFunction(exp('kernel32.dll', 'GetModuleHandleW'), 'pointer', ['pointer'], 'stdcall');
const IID_IDirectInput8A = guid([0x30, 0x80, 0x79, 0xBF, 0x3A, 0x48, 0xA2, 0x4D, 0xAA, 0x99, 0x5D, 0x64, 0xED, 0x36, 0x97, 0x00]);
const GUID_SysKeyboard   = guid([0x61, 0x2B, 0x1D, 0x6F, 0xA0, 0xD5, 0xCF, 0x11, 0xBF, 0xC7, 0x44, 0x45, 0x53, 0x54, 0x00, 0x00]);

function diMethods() {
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
  const m = { gds: vt.add(9 * PSZ).readPointer(), gdd: vt.add(10 * PSZ).readPointer() };
  vfn(dev, 2, 'uint', ['pointer'])(dev);
  vfn(di, 2, 'uint', ['pointer'])(di);
  return m;
}

const di = {};   // key: "cb=NN <mod>" -> count
const wm = {};    // key: message id -> count (only while __wndproc hooked)
function bump(o, k) { o[k] = (o[k] || 0) + 1; }

try {
  reportStatic();

  const m = diMethods();
  send({ type: 'info', gds: m.gds.toString(), gdd: m.gdd.toString() });

  Interceptor.attach(m.gds, {  // GetDeviceState(this, cb, buf)
    onEnter(args) { bump(di, 'GetDeviceState cb=' + args[1].toUInt32() + ' <- ' + callerMod(this.returnAddress)); }
  });
  Interceptor.attach(m.gdd, {  // GetDeviceData(this, cbObj, rgdod, pdwInOut, flags)
    onEnter(args) { bump(di, 'GetDeviceData cbObj=' + args[1].toUInt32() + ' <- ' + callerMod(this.returnAddress)); }
  });

  // Optional: count window messages hitting the main window proc, so an
  // injected WM_MOUSEMOVE from the driver can be seen to arrive (or not).
  if (globalThis.__wndproc && !globalThis.__wndproc.isNull()) {
    Interceptor.attach(globalThis.__wndproc, {  // WndProc(hwnd, msg, wparam, lparam)
      onEnter(args) {
        const msg = args[1].toUInt32();
        if (msg >= 0x0200 && msg <= 0x020E) bump(wm, '0x' + msg.toString(16) + ' <- ' + callerMod(this.returnAddress));
      }
    });
  }

  rpc.exports = { dump() { return { di: di, wm: wm }; } };
} catch (e) { send({ type: 'fatal', msg: '' + e }); }
