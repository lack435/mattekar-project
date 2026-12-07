// decal_overlay_capture_proto.js -- prototype the Decal overlay capture (ADR 0008 B1a).
//
// Validates the chosen mechanism WITHOUT touching the shipping bridge. Grabs the REAL
// device device-free (Decal BeginSceneO), VTABLE-hooks the real device's EndScene slot
// (== Decal's detour) so our wrapper brackets the whole overlay pass.
//   PHASE 1: call the detour, capture the finished BACKBUFFER (3D + overlay). [proven]
//   PHASE 2 (default): on the capture frame, bind a cleared TRANSPARENT render target
//     before the detour and redirect backbuffer-dst StretchRects onto it, so every
//     overlay element lands on our surface; capture THAT -> the isolated overlay.
'use strict';

const PSZ = Process.pointerSize;
const V_RELEASE = 2, V_GETBACKBUFFER = 18, V_GETRTDATA = 32, V_STRETCHRECT = 34,
      V_CREATERT = 28, V_CREATEOFFSCREEN = 36, V_SETRT = 37, V_GETRT = 38,
      V_ENDSCENE = 42, V_CLEAR = 43;
const V_S_GETDESC = 12, V_S_LOCKRECT = 13, V_S_UNLOCKRECT = 14;
const D3DPOOL_SYSTEMMEM = 2, D3DLOCK_READONLY = 0x10, D3DFMT_A8R8G8B8 = 21,
      D3DCLEAR_TARGET = 1;

function vslot(obj, i) { return obj.readPointer().add(i * PSZ).readPointer(); }
function nf(addr, ret, args) { return new NativeFunction(addr, ret, args, 'stdcall'); }
function release(obj) { nf(vslot(obj, V_RELEASE), 'uint', ['pointer'])(obj); }

let hooked = false, want = 0, phase2 = true;
let oldDetour = null, wrapperCb = null;
let myRT = null, bbSurf = null, capturing = false;
let W = 0, H = 0;
// MUST restore the vtable slot before unload: it points at our NativeCallback, which
// Frida frees on detach -- leaving a dangling slot that crashes the next EndScene.
let hookedSlot = null, origPtr = null;

// Copy a surface (backbuffer or RT) to SYSTEMMEM staging, lock, send pixels to Python.
function captureSurface(dev, src, label) {
  const CreateOffscreen = nf(vslot(dev, V_CREATEOFFSCREEN), 'int', ['pointer', 'uint', 'uint', 'uint', 'uint', 'pointer', 'pointer']);
  const GetRTData = nf(vslot(dev, V_GETRTDATA), 'int', ['pointer', 'pointer', 'pointer']);
  const desc = Memory.alloc(32);
  nf(vslot(src, V_S_GETDESC), 'int', ['pointer', 'pointer'])(src, desc);
  const fmt = desc.readU32(), w = desc.add(24).readU32(), h = desc.add(28).readU32();
  const ppS = Memory.alloc(PSZ);
  if (CreateOffscreen(dev, w, h, fmt, D3DPOOL_SYSTEMMEM, ppS, NULL) !== 0) { send({ type: 'error', msg: 'CreateOffscreen failed' }); return; }
  const staging = ppS.readPointer();
  let ok = false;
  if (GetRTData(dev, src, staging) === 0) {
    const lr = Memory.alloc(8);
    if (nf(vslot(staging, V_S_LOCKRECT), 'int', ['pointer', 'pointer', 'pointer', 'uint'])(staging, lr, NULL, D3DLOCK_READONLY) === 0) {
      const pitch = lr.readU32(), bits = lr.add(4).readPointer();
      send({ type: 'frame', label: label, w: w, h: h, pitch: pitch, fmt: fmt }, bits.readByteArray(pitch * h));
      nf(vslot(staging, V_S_UNLOCKRECT), 'int', ['pointer'])(staging);
      ok = true;
    }
  }
  release(staging);
  if (!ok) send({ type: 'error', msg: 'GetRenderTargetData/LockRect failed' });
}

function setupPhase2(dev) {
  // Backbuffer surface (for StretchRect-dst comparison) + its size.
  const pp = Memory.alloc(PSZ);
  if (nf(vslot(dev, V_GETBACKBUFFER), 'int', ['pointer', 'uint', 'uint', 'uint', 'pointer'])(dev, 0, 0, 0, pp) !== 0) return false;
  bbSurf = pp.readPointer();
  const desc = Memory.alloc(32);
  nf(vslot(bbSurf, V_S_GETDESC), 'int', ['pointer', 'pointer'])(bbSurf, desc);
  W = desc.add(24).readU32(); H = desc.add(28).readU32();
  // A transparent A8R8G8B8 render target the overlay will be redirected onto.
  const ppRT = Memory.alloc(PSZ);
  const CreateRT = nf(vslot(dev, V_CREATERT), 'int', ['pointer', 'uint', 'uint', 'uint', 'uint', 'uint', 'uint', 'pointer', 'pointer']);
  if (CreateRT(dev, W, H, D3DFMT_A8R8G8B8, 0 /*MULTISAMPLE_NONE*/, 0, 0 /*Lockable*/, ppRT, NULL) !== 0) { send({ type: 'error', msg: 'CreateRenderTarget failed' }); return false; }
  myRT = ppRT.readPointer();
  // Redirect backbuffer-dst StretchRects onto myRT while capturing (Decal names the
  // backbuffer explicitly, so an RT swap alone would miss those blits).
  Interceptor.attach(vslot(dev, V_STRETCHRECT), {  // StretchRect(this,src,srcR,dst,dstR,filter)
    onEnter(args) { if (capturing && bbSurf && args[3].equals(bbSurf)) args[3] = myRT; }
  });
  send({ type: 'info', note: 'phase2 ready: transparent RT ' + W + 'x' + H, rt: myRT.toString() });
  return true;
}

function installVtableHook(dev) {
  const slot = dev.readPointer().add(V_ENDSCENE * PSZ);
  const orig = slot.readPointer();
  oldDetour = nf(orig, 'int', ['pointer']);
  if (phase2 && !setupPhase2(dev)) phase2 = false;  // fall back to phase-1 capture

  const SetRT = nf(vslot(dev, V_SETRT), 'int', ['pointer', 'uint', 'pointer']);
  const GetRT = nf(vslot(dev, V_GETRT), 'int', ['pointer', 'uint', 'pointer']);
  const Clear = nf(vslot(dev, V_CLEAR), 'int', ['pointer', 'uint', 'pointer', 'uint', 'uint', 'float', 'uint']);
  const ppOld = Memory.alloc(PSZ);

  wrapperCb = new NativeCallback(function (d) {
    if (want > 0 && phase2 && myRT) {
      want--;
      GetRT(d, 0, ppOld); const oldRT = ppOld.readPointer();
      SetRT(d, 0, myRT);
      Clear(d, 0, NULL, D3DCLEAR_TARGET, 0x00000000, 1.0, 0);  // transparent
      capturing = true;
      const rc = oldDetour(d);     // Decal composites overlay -> myRT (+ redirected blits)
      capturing = false;
      SetRT(d, 0, oldRT); release(oldRT);
      try { captureSurface(d, myRT, 'overlay'); } catch (e) { send({ type: 'error', msg: 'cap ' + e }); }
      return rc;
    }
    const rc = oldDetour(d);
    if (want > 0) { want--; try { captureSurface(d, bbSurf || d, 'backbuffer'); } catch (e) { send({ type: 'error', msg: 'cap ' + e }); } }
    return rc;
  }, 'int', ['pointer'], 'stdcall');

  Memory.protect(slot, PSZ, 'rw-');
  slot.writePointer(wrapperCb);
  hookedSlot = slot; origPtr = orig;   // for restore-on-unload
  send({ type: 'info', note: 'vtable-hooked EndScene slot', origDetour: orig.toString(), origMod: (Process.findModuleByAddress(orig) || {}).name });
}

// Put Decal's original detour back BEFORE the script unloads (else the dangling
// NativeCallback in the slot crashes the client on the next EndScene). Spin briefly so
// no call is mid-flight through our wrapper when we swap back.
function restoreVtable() {
  if (!hookedSlot || !origPtr) return;
  try { Memory.protect(hookedSlot, PSZ, 'rw-'); hookedSlot.writePointer(origPtr); } catch (e) {}
  hookedSlot = null;
}

function main() {
  const inj = Process.getModuleByName('Inject.dll');
  const beginSceneO = inj.getExportByName('BeginSceneO').readPointer();
  Interceptor.attach(beginSceneO, {
    onEnter(args) { if (!hooked) { hooked = true; try { installVtableHook(args[0]); } catch (e) { send({ type: 'fatal', msg: 'install ' + e }); } } }
  });
  rpc.exports = {
    capture(p2) { phase2 = !!p2; want = 1;
      send({ type: 'info', note: 'capture: phase2=' + phase2 + ' myRT=' + (myRT ? myRT.toString() : 'null') + ' hooked=' + hooked }); },
    restore() { restoreVtable(); return true; },  // driver MUST call before unload
  };
  send({ type: 'ready' });
}
try { main(); } catch (e) { send({ type: 'fatal', msg: '' + e }); }
