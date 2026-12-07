// portal_tex_grab.js -- capture a frame of the animated swirl textures. They are DEFAULT-pool, so
// route: GetTexture -> GetSurfaceLevel(0) -> CreateRenderTarget -> StretchRect(src->rt)
// -> CreateOffscreenPlainSurface(SYSTEMMEM) -> GetRenderTargetData(rt->sys) -> LockRect -> read.
'use strict';
const m = Process.getModuleByName('acclient.exe');
const RNM = 0x053B40, TELE_MKT = 0x2A2A40, TELE_LIFE = 0x2A29B0;
const fMkt = new NativeFunction(m.base.add(TELE_MKT), 'bool', [], 'mscdecl');
const fLife = new NativeFunction(m.base.add(TELE_LIFE), 'bool', [], 'mscdecl');
const PSZ = Process.pointerSize;
function vs(o, i) { return o.readPointer().add(i * PSZ).readPointer(); }
function vf(o, i, r, a) { return new NativeFunction(vs(o, i), r, a, 'stdcall'); }
const D_GETTEXTURE = 64, D_DRAWIP = 82, D_CREATERT = 28, D_STRETCHRECT = 34, D_GETRTDATA = 32, D_CREATEOFFSCREEN = 36;
const TEX_GETLEVELDESC = 17, TEX_GETSURFACE = 18;
const S_LOCKRECT = 13, S_UNLOCKRECT = 14, R_REL = 2;
const D3DPOOL_SYSTEMMEM = 2, LOCK_RO = 0x10, TEXF_NONE = 0, MS_NONE = 0;

let rnm = 0; Interceptor.attach(m.base.add(RNM), { onEnter() { rnm++; } });
const pend = [];
function omt(fn) {
  return new Promise((res, rej) => {
    // No pump -> nothing drains this queue, so reject now instead of hanging forever.
    if (g_pumpError !== null) { rej(new Error('no main-thread pump: ' + g_pumpError)); return; }
    pend.push(() => { try { res(fn()); } catch (e) { rej(new Error(String(e))); } });
  });
}
let cap = false; const seen = {};

function grab(dev, tag) {
  const ppT = Memory.alloc(PSZ);
  if (vf(dev, D_GETTEXTURE, 'int', ['pointer', 'uint', 'pointer'])(dev, 0, ppT) !== 0) return;
  const t = ppT.readPointer(); if (t.isNull()) return;
  let src = null, rt = null, sys = null;
  try {
    const d = Memory.alloc(32);
    if (vf(t, TEX_GETLEVELDESC, 'int', ['pointer', 'uint', 'pointer'])(t, 0, d) !== 0) return;
    const fmt = d.readU32() >>> 0, w = d.add(24).readU32(), h = d.add(28).readU32();
    const key = tag + w + 'x' + h; if (seen[key]) return; seen[key] = true;
    const ppSrc = Memory.alloc(PSZ);
    if (vf(t, TEX_GETSURFACE, 'int', ['pointer', 'uint', 'pointer'])(t, 0, ppSrc) !== 0) return;
    src = ppSrc.readPointer();
    const ppRT = Memory.alloc(PSZ);
    let hr = vf(dev, D_CREATERT, 'int', ['pointer', 'uint', 'uint', 'uint', 'uint', 'uint', 'uint', 'pointer', 'pointer'])(dev, w, h, fmt, MS_NONE, 0, 0, ppRT, ptr(0));
    if (hr !== 0) { send({ type: 'texinfo', tag, w, h, note: 'CreateRenderTarget hr=0x' + (hr >>> 0).toString(16) }); return; }
    rt = ppRT.readPointer();
    hr = vf(dev, D_STRETCHRECT, 'int', ['pointer', 'pointer', 'pointer', 'pointer', 'pointer', 'uint'])(dev, src, ptr(0), rt, ptr(0), TEXF_NONE);
    if (hr !== 0) { send({ type: 'texinfo', tag, w, h, note: 'StretchRect hr=0x' + (hr >>> 0).toString(16) }); return; }
    const ppSys = Memory.alloc(PSZ);
    if (vf(dev, D_CREATEOFFSCREEN, 'int', ['pointer', 'uint', 'uint', 'uint', 'uint', 'pointer', 'pointer'])(dev, w, h, fmt, D3DPOOL_SYSTEMMEM, ppSys, ptr(0)) !== 0) return;
    sys = ppSys.readPointer();
    hr = vf(dev, D_GETRTDATA, 'int', ['pointer', 'pointer', 'pointer'])(dev, rt, sys);
    if (hr !== 0) { send({ type: 'texinfo', tag, w, h, note: 'GetRTData hr=0x' + (hr >>> 0).toString(16) }); return; }
    const lr = Memory.alloc(8);
    if (vf(sys, S_LOCKRECT, 'int', ['pointer', 'pointer', 'pointer', 'uint'])(sys, lr, ptr(0), LOCK_RO) === 0) {
      const pitch = lr.readInt(), bits = lr.add(4).readPointer();
      send({ type: 'tex', tag, w, h, pitch, fmt: '0x' + fmt.toString(16) }, bits.readByteArray(pitch * h));
      vf(sys, S_UNLOCKRECT, 'int', ['pointer'])(sys);
    }
  } catch (e) { send({ type: 'texerr', tag, e: String(e) }); }
  finally {
    try { if (sys) vf(sys, R_REL, 'uint', ['pointer'])(sys); } catch (e) {}
    try { if (rt) vf(rt, R_REL, 'uint', ['pointer'])(rt); } catch (e) {}
    try { if (src) vf(src, R_REL, 'uint', ['pointer'])(src); } catch (e) {}
    try { vf(t, R_REL, 'uint', ['pointer'])(t); } catch (e) {}
  }
}

let inst = false; let fO = null;

// EndScene resolution -- the shared, Decal-safe resolver. Never hardcode a d3d9.dll RVA;
// see _endscene.js for the rule, the ADR 0008 B0(a) Decal guard, and the incident that
// taught us both. It defines resolveEndScene(), getEndSceneAddr(), endSceneLooksSane()
// and endSceneRva().
//
// If a loader does not substitute this marker it stays a comment, resolveEndScene is
// undefined, and the try/catch below records the ReferenceError as g_pumpError: no hook
// installed, honest error, live client. Never "fix" that with a guessed address.
// #include _endscene.js

const cb = new NativeCallback(function (dev) {
  if (!inst) { inst = true; Interceptor.attach(vs(dev, D_DRAWIP), { onEnter(a) { if (cap && rnm === 0 && a[4].toUInt32() >= 100) { try { grab(dev, 'pc' + a[6].toUInt32()); } catch (e) {} } } }); send({ type: 'installed' }); }
  while (pend.length) { const j = pend.shift(); try { j(); } catch (e) {} }
  rnm = 0; return fO ? fO(dev) : 0;
}, 'int', ['pointer'], 'stdcall');
// null once the pump is live; otherwise why we refused to install it. On failure we
// install NO hook -- a guessed address is what killed the client.
let g_pumpError = 'EndScene not resolved';
let g_endScene = null;
try {
  // Resolves (with the retry CreateDevice needs over RDP) and sanity-checks, or throws.
  const addr = resolveEndScene();
  g_endScene = addr;
  fO = new NativeFunction(Interceptor.replaceFast(addr, cb), 'int', ['pointer'], 'stdcall');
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
  start() { cap = true; for (const k in seen) delete seen[k]; return true; },
  fireMarketplace() { return omt(() => !!fMkt()); },
  fireLifestone() { return omt(() => !!fLife()); },
};
