// portal_geom_dump.js -- dump the tunnel mesh: lock the (MANAGED) VB + IB and read them; record
// the two draw subsets; attempt to grab each draw's DEFAULT-pool texture via GetRenderTargetData.
'use strict';
const m = Process.getModuleByName('acclient.exe');
const RENDER_NORMAL_MODE = 0x053B40;
const TELE_LIFESTONE = 0x2A29B0, TELE_MARKETPLACE = 0x2A2A40;
const fTeleLife = new NativeFunction(m.base.add(TELE_LIFESTONE), 'bool', [], 'mscdecl');
const fTeleMkt = new NativeFunction(m.base.add(TELE_MARKETPLACE), 'bool', [], 'mscdecl');
const PSZ = Process.pointerSize;
function vslot(o, i) { return o.readPointer().add(i * PSZ).readPointer(); }
function vfn(o, i, ret, args) { return new NativeFunction(vslot(o, i), ret, args, 'stdcall'); }
const D_GETSTREAMSOURCE = 101, D_GETINDICES = 105, D_GETTEXTURE = 64, D_DRAWIP = 82;
const D_CREATEOFFSCREEN = 36, D_GETRTDATA = 32;
const R_RELEASE = 2, BUF_GETDESC = 13, BUF_LOCK = 11, BUF_UNLOCK = 12;
const TEX_GETLEVELDESC = 17, TEX_GETSURFACE = 18;
const S_GETDESC = 12, S_LOCKRECT = 13, S_UNLOCKRECT = 14, S_RELEASE = 2;
const D3DLOCK_READONLY = 0x10, D3DPOOL_SYSTEMMEM = 2;

let fr_rnm = 0;
Interceptor.attach(m.base.add(RENDER_NORMAL_MODE), { onEnter() { fr_rnm++; } });
const g_pending = [];
function onMainThread(fn) {
  return new Promise((res, rej) => {
    // No pump -> nothing drains this queue, so reject now instead of hanging forever.
    if (g_pumpError !== null) { rej(new Error('no main-thread pump: ' + g_pumpError)); return; }
    g_pending.push(() => { try { res(fn()); } catch (e) { rej(new Error(String(e))); } });
  });
}

let capturing = false, gotVBIB = false;
const seenPc = {};

function grabTexture(dev, tag) {
  const ppT = Memory.alloc(PSZ);
  if (vfn(dev, D_GETTEXTURE, 'int', ['pointer', 'uint', 'pointer'])(dev, 0, ppT) !== 0) return;
  const t = ppT.readPointer(); if (t.isNull()) return;
  try {
    const d = Memory.alloc(32);
    if (vfn(t, TEX_GETLEVELDESC, 'int', ['pointer', 'uint', 'pointer'])(t, 0, d) !== 0) { vfn(t, R_RELEASE, 'uint', ['pointer'])(t); return; }
    const fmt = d.readU32() >>> 0, w = d.add(24).readU32(), h = d.add(28).readU32();
    const ppSrc = Memory.alloc(PSZ);
    if (vfn(t, TEX_GETSURFACE, 'int', ['pointer', 'uint', 'pointer'])(t, 0, ppSrc) !== 0) { vfn(t, R_RELEASE, 'uint', ['pointer'])(t); return; }
    const src = ppSrc.readPointer();
    const ppSys = Memory.alloc(PSZ);
    if (vfn(dev, D_CREATEOFFSCREEN, 'int', ['pointer', 'uint', 'uint', 'uint', 'uint', 'pointer', 'pointer'])(dev, w, h, fmt, D3DPOOL_SYSTEMMEM, ppSys, ptr(0)) !== 0) { vfn(src, R_RELEASE, 'uint', ['pointer'])(src); vfn(t, R_RELEASE, 'uint', ['pointer'])(t); send({ type: 'texinfo', tag, w, h, fmt: '0x' + fmt.toString(16), note: 'CreateOffscreen-fail' }); return; }
    const sys = ppSys.readPointer();
    const hr = vfn(dev, D_GETRTDATA, 'int', ['pointer', 'pointer', 'pointer'])(dev, src, sys);
    if (hr === 0) {
      const lr = Memory.alloc(8);
      if (vfn(sys, S_LOCKRECT, 'int', ['pointer', 'pointer', 'pointer', 'uint'])(sys, lr, ptr(0), D3DLOCK_READONLY) === 0) {
        const pitch = lr.readInt(), bits = lr.add(4).readPointer();
        send({ type: 'tex', tag, w, h, pitch, fmt: '0x' + fmt.toString(16) }, bits.readByteArray(pitch * h));
        vfn(sys, S_UNLOCKRECT, 'int', ['pointer'])(sys);
      }
    } else {
      send({ type: 'texinfo', tag, w, h, fmt: '0x' + fmt.toString(16), note: 'GetRenderTargetData hr=0x' + (hr >>> 0).toString(16) });
    }
    vfn(sys, R_RELEASE, 'uint', ['pointer'])(sys);
    vfn(src, R_RELEASE, 'uint', ['pointer'])(src);
  } catch (e) { send({ type: 'texerr', tag, e: String(e) }); }
  vfn(t, R_RELEASE, 'uint', ['pointer'])(t);
}

function onDIP(dev, a) {
  const numVtx = a[4].toUInt32(); if (numVtx < 100) return;
  const primCount = a[6].toUInt32(), startIdx = a[5].toUInt32(), minVtx = a[3].toUInt32();
  if (seenPc[primCount]) return; seenPc[primCount] = true;
  send({ type: 'subset', prim: a[1].toInt32(), baseVtx: a[2].toInt32(), minVtx, numVtx, startIdx, primCount });
  // grab this subset's texture
  grabTexture(dev, 'pc' + primCount);
  // VB + IB once (shared across subsets)
  if (gotVBIB) return;
  try {
    const ppVB = Memory.alloc(PSZ), pOff = Memory.alloc(4), pStr = Memory.alloc(4);
    if (vfn(dev, D_GETSTREAMSOURCE, 'int', ['pointer', 'uint', 'pointer', 'pointer', 'pointer'])(dev, 0, ppVB, pOff, pStr) === 0) {
      const vb = ppVB.readPointer();
      const d = Memory.alloc(24); vfn(vb, BUF_GETDESC, 'int', ['pointer', 'pointer'])(vb, d);
      const size = d.add(16).readU32(), stride = pStr.readU32();
      const pp = Memory.alloc(PSZ);
      if (vfn(vb, BUF_LOCK, 'int', ['pointer', 'uint', 'uint', 'pointer', 'uint'])(vb, 0, 0, pp, D3DLOCK_READONLY) === 0) {
        send({ type: 'vb', size, stride }, pp.readPointer().readByteArray(size));
        vfn(vb, BUF_UNLOCK, 'int', ['pointer'])(vb);
      }
      vfn(vb, R_RELEASE, 'uint', ['pointer'])(vb);
    }
    const ppIB = Memory.alloc(PSZ);
    if (vfn(dev, D_GETINDICES, 'int', ['pointer', 'pointer'])(dev, ppIB) === 0) {
      const ib = ppIB.readPointer();
      const d = Memory.alloc(20); vfn(ib, BUF_GETDESC, 'int', ['pointer', 'pointer'])(ib, d);
      const size = d.add(16).readU32(), fmt = d.readU32() >>> 0;
      const pp = Memory.alloc(PSZ);
      if (vfn(ib, BUF_LOCK, 'int', ['pointer', 'uint', 'uint', 'pointer', 'uint'])(ib, 0, 0, pp, D3DLOCK_READONLY) === 0) {
        send({ type: 'ib', size, fmt: '0x' + fmt.toString(16) }, pp.readPointer().readByteArray(size));
        vfn(ib, BUF_UNLOCK, 'int', ['pointer'])(ib);
      }
      vfn(ib, R_RELEASE, 'uint', ['pointer'])(ib);
    }
    gotVBIB = true;
  } catch (e) { send({ type: 'vbiberr', e: String(e) }); }
}

let installed = false;
// EndScene resolution -- the shared, Decal-safe resolver. NEVER hardcode a d3d9.dll RVA;
// see _endscene.js for the rule, the ADR 0008 B0(a) Decal guard, and the incident that
// taught us both. (The vslot/vfn/PSZ above are this dump's OWN d3d9 work -- locking the
// VB/IB and grabbing textures -- and are unrelated to resolving EndScene.)
//
// If a loader does not substitute this marker it stays a comment, resolveEndScene is
// undefined, and the try/catch below records the ReferenceError as g_pumpError: no hook
// installed, main-thread exports reject with a reason, client alive.
// #include _endscene.js

let fOrig = null;
const cb = new NativeCallback(function (dev) {
  if (!installed) { installed = true; Interceptor.attach(vslot(dev, D_DRAWIP), { onEnter(a) { if (capturing && fr_rnm === 0) { try { onDIP(a[0], a); } catch (e) {} } } }); send({ type: 'installed' }); }
  while (g_pending.length) { const j = g_pending.shift(); try { j(); } catch (e) {} }
  fr_rnm = 0;
  return fOrig ? fOrig(dev) : 0;
}, 'int', ['pointer'], 'stdcall');
// null once the pump is live; otherwise why we refused to install it. On failure we
// install NO hook -- a guessed address is what killed the client.
let g_pumpError = 'EndScene not resolved';
let g_endScene = null;
try {
  // Resolves (with the retry CreateDevice needs over RDP) and sanity-checks, or throws.
  const addr = resolveEndScene();
  g_endScene = addr;
  const orig = Interceptor.replaceFast(addr, cb);
  fOrig = new NativeFunction(orig, 'int', ['pointer'], 'stdcall');
  g_pumpError = null;
  send({ type: 'pump', ok: true, endScene: addr.toString(), rva: endSceneRva(addr) });
} catch (e) {
  g_pumpError = String(e && e.message ? e.message : e);
  send({ type: 'pump', ok: false, error: g_pumpError });
}

rpc.exports = {
  pumpState() {
    return { ok: g_pumpError === null, error: g_pumpError,
             endScene: g_endScene ? g_endScene.toString() : null,
             rva: g_endScene ? endSceneRva(g_endScene) : null };
  },
  start() { capturing = true; gotVBIB = false; for (const k in seenPc) delete seenPc[k]; return true; },
  fireLifestone() { return onMainThread(() => !!fTeleLife()); },
  fireMarketplace() { return onMainThread(() => !!fTeleMkt()); },
  done() { return gotVBIB; },
};
