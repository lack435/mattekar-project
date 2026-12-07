// d3dservice_probe.js -- ADR 0008 B2a: OBSERVE Decal's D3DService marker API live.
//
// A raw CoCreate'd ID3DService can't render markers (it isn't wired to Decal's render context),
// so we don't self-drive. Instead: CoCreate a throwaway instance ONCE (client thread) purely to
// resolve the SHARED class-vtable code addresses, then attach passive Interceptor hooks to those
// creator code addresses + ID3DService::Invoke AT TOP LEVEL (outside any callback, so they are
// actually active). When a real plugin (GoArrow) creates a marker, the calls route through the
// same shared code -> our hooks fire -> we log the creation path (early-bound vtable vs late-bound
// Invoke) and the marker's args (anchor guid/coords + style). See re/offsets/d3dservice-api.md.
'use strict';

const PSZ = Process.pointerSize;
const base = Process.getModuleByName('acclient.exe').base;
const USETIME = base.add(0x11FA0); // Client::UseTime (per-tick, main thread; for the one CoCreate)

function guid(s) {
  const h = s.replace(/[{}-]/g, ''); const b = Memory.alloc(16);
  const by = (i) => parseInt(h.substr(i * 2, 2), 16);
  b.writeU8(by(3)); b.add(1).writeU8(by(2)); b.add(2).writeU8(by(1)); b.add(3).writeU8(by(0));
  b.add(4).writeU8(by(5)); b.add(5).writeU8(by(4)); b.add(6).writeU8(by(7)); b.add(7).writeU8(by(6));
  for (let i = 0; i < 8; i++) b.add(8 + i).writeU8(by(8 + i));
  return b;
}
const CLSID_CService = guid('F0CC07A0-2C89-4FA4-9356-714665BC2F8B');
const IID_ID3DService = guid('0BB41679-549E-4916-8B70-6A7B3CA1A31C');
const CoCreateInstanceAddr = Process.getModuleByName('ole32.dll').getExportByName('CoCreateInstance');
const CoCreateInstance = new NativeFunction(CoCreateInstanceAddr, 'int',
  ['pointer', 'pointer', 'uint32', 'pointer', 'pointer'], 'stdcall');

function guidEq(a, b) { for (let i = 0; i < 16; i++) if (a.add(i).readU8() !== b.add(i).readU8()) return false; return true; }

// Top-level (active immediately): detect ANY caller CoCreating CService -> confirms a plugin
// really uses D3DService, and gives its (wired) instance pointer. Catches lazy/late creation;
// a plugin that CoCreated at startup (before we attached) is missed here but its later marker
// creator calls are still caught by the vtable-code hooks.
// Sanity: does Interceptor fire at all for EXTERNAL callers here? Hook a function the client
// calls constantly (GetTickCount) at top level (flushed at load). If this count stays 0, the
// problem is the Frida mechanism, not our D3DService addresses.
let sanityHits = 0;
try {
  Interceptor.attach(Process.getModuleByName('kernel32.dll').getExportByName('GetTickCount'),
    { onEnter() { sanityHits++; } });
} catch (e) { send({ type: 'error', msg: 'sanity attach: ' + e }); }
rpc.exports = { sanity() { return sanityHits; } };

let installedFor = null;
Interceptor.attach(CoCreateInstanceAddr, {
  onEnter(a) { this.isSvc = !a[0].isNull() && guidEq(a[0], CLSID_CService); this.ppv = a[4]; },
  onLeave(ret) {
    if (!this.isSvc) return;
    let inst = ptr(0); try { inst = this.ppv.readPointer(); } catch (e) {}
    let caller = '?'; try { const m = Process.findModuleByAddress(this.returnAddress); if (m) caller = m.name; } catch (e) {}
    send({ type: 'cocreate_seen', hr: ret.toInt32() >>> 0, inst: inst.toString(), caller });
    if (!installedFor && !inst.isNull()) { installedFor = inst; setTimeout(() => { installObserve(inst.readPointer()); }, 20); }
  }
});

// vtable slot -> creator name (7..22) + the arg shape after `this` (esp+8...). f=float, i=int, s=BSTR.
const CREATORS = {
  7: ['NewD3DObj', []],
  8: ['PointToObject', ['i:guid', 'x:color']],
  9: ['PointToCoords', ['f:lat', 'f:lng', 'f:alt', 'x:color']],
  10: ['MarkObjectWithIcon', ['i:guid', 'i:icon']],
  11: ['MarkObjectWithIconFromFile', ['i:guid', 's:file']],
  12: ['MarkObjectWithShape', ['i:guid', 'i:shape', 'x:color']],
  13: ['MarkObjectWithShapeFromFile', ['i:guid', 's:file', 'x:color']],
  14: ['MarkObjectWith2DText', ['i:guid', 's:text', 's:font', 'x:options']],
  15: ['MarkObjectWith3DText', ['i:guid', 's:text', 's:font', 'x:options']],
  16: ['MarkCoordsWithIcon', ['f:lat', 'f:lng', 'f:alt', 'i:icon']],
  17: ['MarkCoordsWithIconFromFile', ['f:lat', 'f:lng', 'f:alt', 's:file']],
  18: ['MarkCoordsWithShape', ['f:lat', 'f:lng', 'f:alt', 'i:shape', 'x:color']],
  19: ['MarkCoordsWithShapeFromFile', ['f:lat', 'f:lng', 'f:alt', 's:file', 'x:color']],
  20: ['MarkCoordsWith2DText', ['f:lat', 'f:lng', 'f:alt', 's:text', 's:font', 'x:options']],
  21: ['MarkCoordsWith3DText', ['f:lat', 'f:lng', 'f:alt', 's:text', 's:font', 'x:options']],
};
const SVC_INVOKE_SLOT = 6;

// ID3DObj setter slots (vtable/declaration order) we care about + arg shapes after `this`.
const OBJ_SETTERS = {
  7: ['SetIcon', ['i:icon']],
  10: ['SetShape', ['i:shape']],
  13: ['Set2DText', ['s:text', 's:font', 'x:options']],
  14: ['Set3DText', ['s:text', 's:font', 'x:options']],
  15: ['SetScale', ['f:scale']],
  25: ['put_color', ['x:color']],
  30: ['AnchorToObject', ['i:guid', 'f:fractH', 'f:dx', 'f:dy', 'f:dz']],
  31: ['AnchorToCoords', ['f:lat', 'f:lng', 'f:alt']],
  40: ['OrientToCamera', ['x:tilt']],
  42: ['OrientToObject', ['i:guid', 'f:fractH', 'x:tilt']],
  47: ['put_visible', ['x:visible']],
};
let objHooksInstalled = false;
function installObjHooks(objVtbl) {
  if (objHooksInstalled) return; objHooksInstalled = true;
  Object.keys(OBJ_SETTERS).forEach((slotStr) => {
    const slot = parseInt(slotStr, 10);
    const [name, specs] = OBJ_SETTERS[slot];
    const code = objVtbl.add(slot * PSZ).readPointer();
    Interceptor.attach(code, {
      onEnter() {
        const sp = this.context.esp;
        const self = sp.add(4).readPointer(); // ID3DObj* (marker id)
        const parts = specs.map((s, i) => readArg(sp, i, s));
        send({ type: 'objcall', marker: self.toString(), method: name, args: parts });
      }
    });
  });
  Interceptor.flush();
  send({ type: 'objhooks', n: Object.keys(OBJ_SETTERS).length });
}

function readArg(sp, idx, spec) {                 // sp = esp; arg0(this)=esp+4, param1=esp+8...
  const at = sp.add(8 + idx * 4);
  const kind = spec.split(':')[0], nm = spec.split(':')[1];
  if (kind === 'f') return nm + '=' + at.readFloat().toFixed(3);
  if (kind === 'x') return nm + '=0x' + (at.readU32() >>> 0).toString(16);
  if (kind === 's') { const p = at.readPointer(); let v = ''; try { v = p.isNull() ? '' : p.readUtf16String(); } catch (e) {} return nm + '="' + v + '"'; }
  return nm + '=0x' + (at.readU32() >>> 0).toString(16); // i (guid etc.) as hex
}

let armed = false;
let observeInstalled = false;
function installObserve(vtbl) {
  if (observeInstalled) return; observeInstalled = true;
  Object.keys(CREATORS).forEach((slotStr) => {
    const slot = parseInt(slotStr, 10);
    const [name, specs] = CREATORS[slot];
    const code = vtbl.add(slot * PSZ).readPointer();
    Interceptor.attach(code, {
      onEnter() {
        const sp = this.context.esp;
        const parts = specs.map((s, i) => readArg(sp, i, s));
        send({ type: 'call', path: 'vtable', method: name, args: parts });
        // The [out,retval] ID3DObj** is the last stack arg; save its target so onLeave can
        // read the created marker and (once) hook the shared ID3DObj setter vtable.
        this.pOut = sp.add(8 + specs.length * 4).readPointer();
      },
      onLeave() {
        if (objHooksInstalled || !this.pOut || this.pOut.isNull()) return;
        let obj = ptr(0); try { obj = this.pOut.readPointer(); } catch (e) { return; }
        if (!obj.isNull()) installObjHooks(obj.readPointer());
      }
    });
  });
  // Late-bound: ID3DService::Invoke -- log the dispid so we see if a plugin creates via Invoke.
  const invokeCode = vtbl.add(SVC_INVOKE_SLOT * PSZ).readPointer();
  Interceptor.attach(invokeCode, {
    onEnter() { const sp = this.context.esp; send({ type: 'call', path: 'invoke', method: 'Invoke', args: ['dispid=0x' + (sp.add(8).readU32() >>> 0).toString(16)] }); }
  });
  Interceptor.flush(); // CRITICAL: activate the hooks now (we're in a setTimeout callback, not
                       // returning to native code, so attaches are otherwise left pending).
  send({ type: 'armed', creators: Object.keys(CREATORS).length });
}

let svcPtr = null, svcVtbl = null, hooksReady = false, selfTested = false;
Interceptor.attach(USETIME, {
  onEnter() {
    try {
      if (!armed) {
        armed = true;
        const ppv = Memory.alloc(PSZ);
        const hr = CoCreateInstance(CLSID_CService, ptr(0), 1, IID_ID3DService, ppv);
        svcPtr = ppv.readPointer();
        send({ type: 'cocreate', hr: hr >>> 0, svc: svcPtr.toString() });
        if (hr === 0 && !svcPtr.isNull()) {
          svcVtbl = svcPtr.readPointer();
          // Install OUTSIDE this callback (in-callback attach doesn't activate). setTimeout runs
          // on the Frida JS thread; mark ready so a later tick can run the self-test.
          setTimeout(() => { installObserve(svcVtbl); hooksReady = true; }, 50);
        }
        return;
      }
      // Self-test (later tick, client thread): call a creator so we can SEE a hook fire, proving
      // the creator-code hooks work before we rely on them. PointToCoords errors on this unwired
      // instance (0x8876038A) but the code still runs -> the [vtable] PointToCoords log must appear.
      if (hooksReady && !selfTested) {
        selfTested = true;
        const PTC = new NativeFunction(svcVtbl.add(9 * PSZ).readPointer(), 'int',
          ['pointer', 'float', 'float', 'float', 'int', 'pointer'], 'stdcall');
        const pp = Memory.alloc(PSZ);
        PTC(svcPtr, 11.0, 22.0, 33.0, (0xFF00FF00 | 0), pp);
        send({ type: 'selftest', note: 'called PointToCoords(11,22,33) -- expect a [vtable] PointToCoords log above' });
      }
    } catch (e) { send({ type: 'error', msg: '' + e }); }
  }
});
send({ type: 'ready' });
