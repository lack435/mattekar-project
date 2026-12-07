// portal_series.js -- capture the WHOLE portal-space gap as a backbuffer time-series, and
// count blit-style compositing (StretchRect/UpdateSurface/ColorFill) + Draw calls per frame.
// Catches a wormhole that renders via blit (no DrawPrimitive) or only at a specific sub-phase.
'use strict';
const m = Process.getModuleByName('acclient.exe');
const RENDER_NORMAL_MODE = 0x053B40;
const TELE_LIFESTONE = 0x2A29B0, TELE_MARKETPLACE = 0x2A2A40;
const fTeleLife = new NativeFunction(m.base.add(TELE_LIFESTONE), 'bool', [], 'mscdecl');
const fTeleMkt = new NativeFunction(m.base.add(TELE_MARKETPLACE), 'bool', [], 'mscdecl');

const PSZ = Process.pointerSize;
function vslot(obj, i) { return obj.readPointer().add(i * PSZ).readPointer(); }
function vfn(obj, i, ret, args) { return new NativeFunction(vslot(obj, i), ret, args, 'stdcall'); }
const DEV_GETBACKBUFFER = 18, DEV_GETRTDATA = 32, DEV_CREATEOFFSCREEN = 36;
const DEV_UPDATESURFACE = 30, DEV_STRETCHRECT = 34, DEV_COLORFILL = 35;
const DEV_DRAWPRIM = 81, DEV_DRAWIP = 82, DEV_DRAWPRIMUP = 83, DEV_DRAWIPUP = 84;
const S_RELEASE = 2, S_GETDESC = 12, S_LOCKRECT = 13, S_UNLOCKRECT = 14;
const D3DPOOL_SYSTEMMEM = 2, D3DLOCK_READONLY = 0x10;

let fr_rnm = 0, fr_draw = 0, fr_stretch = 0, fr_updsurf = 0, fr_colorfill = 0;
Interceptor.attach(m.base.add(RENDER_NORMAL_MODE), { onEnter() { fr_rnm++; } });

const g_pending = [];
function onMainThread(fn) {
  return new Promise((res, rej) => {
    // No pump -> nothing drains this queue, so reject now instead of hanging forever.
    if (g_pumpError !== null) { rej(new Error('no main-thread pump: ' + g_pumpError)); return; }
    g_pending.push(() => { try { res(fn()); } catch (e) { rej(new Error(String(e))); } });
  });
}

let hooksInstalled = false;
function installHooks(dev) {
  if (hooksInstalled) return; hooksInstalled = true;
  for (const s of [DEV_DRAWPRIM, DEV_DRAWIP, DEV_DRAWPRIMUP, DEV_DRAWIPUP])
    Interceptor.attach(vslot(dev, s), { onEnter() { fr_draw++; } });
  Interceptor.attach(vslot(dev, DEV_STRETCHRECT), { onEnter() { fr_stretch++; } });
  Interceptor.attach(vslot(dev, DEV_UPDATESURFACE), { onEnter() { fr_updsurf++; } });
  Interceptor.attach(vslot(dev, DEV_COLORFILL), { onEnter() { fr_colorfill++; } });
  send({ type: 'hooks_installed' });
}

function capture(dev, tag, meta) {
  const ppBB = Memory.alloc(PSZ);
  if (vfn(dev, DEV_GETBACKBUFFER, 'int', ['pointer', 'uint', 'uint', 'uint', 'pointer'])(dev, 0, 0, 0, ppBB) !== 0) return;
  const bb = ppBB.readPointer();
  const desc = Memory.alloc(32);
  if (vfn(bb, S_GETDESC, 'int', ['pointer', 'pointer'])(bb, desc) !== 0) { vfn(bb, S_RELEASE, 'uint', ['pointer'])(bb); return; }
  const fmt = desc.readU32(), w = desc.add(24).readU32(), h = desc.add(28).readU32();
  const ppSys = Memory.alloc(PSZ);
  if (vfn(dev, DEV_CREATEOFFSCREEN, 'int', ['pointer', 'uint', 'uint', 'uint', 'uint', 'pointer', 'pointer'])(dev, w, h, fmt, D3DPOOL_SYSTEMMEM, ppSys, ptr(0)) !== 0) { vfn(bb, S_RELEASE, 'uint', ['pointer'])(bb); return; }
  const sys = ppSys.readPointer();
  if (vfn(dev, DEV_GETRTDATA, 'int', ['pointer', 'pointer', 'pointer'])(dev, bb, sys) !== 0) { vfn(sys, S_RELEASE, 'uint', ['pointer'])(sys); vfn(bb, S_RELEASE, 'uint', ['pointer'])(bb); return; }
  const lr = Memory.alloc(8);
  if (vfn(sys, S_LOCKRECT, 'int', ['pointer', 'pointer', 'pointer', 'uint'])(sys, lr, ptr(0), D3DLOCK_READONLY) !== 0) { vfn(sys, S_RELEASE, 'uint', ['pointer'])(sys); vfn(bb, S_RELEASE, 'uint', ['pointer'])(bb); return; }
  const pitch = lr.readInt(), pBits = lr.add(4).readPointer();
  send({ type: 'frame', tag, w, h, pitch, fmt: '0x' + (fmt >>> 0).toString(16), meta }, pBits.readByteArray(pitch * h));
  vfn(sys, S_UNLOCKRECT, 'int', ['pointer'])(sys);
  vfn(sys, S_RELEASE, 'uint', ['pointer'])(sys);
  vfn(bb, S_RELEASE, 'uint', ['pointer'])(bb);
}

// EndScene resolution -- the shared, Decal-safe resolver. NEVER hardcode a d3d9.dll RVA;
// see _endscene.js for the rule, the ADR 0008 B0(a) Decal guard, and the incident that
// taught us both. (The vslot/vfn/PSZ above are this probe's OWN d3d9 device work -- the
// capture path -- and are unrelated to resolving EndScene.)
//
// If a loader does not substitute this marker it stays a comment, resolveEndScene is
// undefined, and the try/catch below records the ReferenceError as g_pumpError: no hook
// installed, main-thread exports reject with a reason, client alive.
// #include _endscene.js

let fOrig = null;
let capturing = false, t0 = 0, lastCap = 0, capCount = 0, idx = 0;
const CAP_INTERVAL_MS = 150, CAP_MAX = 45;
const timeline = [];

const cb = new NativeCallback(function (dev) {
  try {
    if (!hooksInstalled) installHooks(dev);
    while (g_pending.length) { const j = g_pending.shift(); try { j(); } catch (e) {} }
    if (capturing) {
      const now = Date.now(); if (t0 === 0) t0 = now;
      const rnm = fr_rnm, draw = fr_draw, st = fr_stretch, us = fr_updsurf, cf = fr_colorfill;
      timeline.push({ i: idx++, t: now - t0, rnm, draw, st, us, cf });
      // capture during the gap (world skipped) at intervals; also grab the first few gap frames
      const inGap = rnm === 0;
      if (inGap && capCount < CAP_MAX && (now - lastCap) >= CAP_INTERVAL_MS) {
        lastCap = now;
        capture(dev, 'gap' + String(capCount).padStart(2, '0'), { t: now - t0, rnm, draw, st, us, cf });
        capCount++;
      }
    }
  } catch (e) { send({ type: 'js_err', err: String(e) }); }
  fr_rnm = 0; fr_draw = 0; fr_stretch = 0; fr_updsurf = 0; fr_colorfill = 0;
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
  start() { capturing = true; t0 = 0; lastCap = 0; capCount = 0; idx = 0; timeline.length = 0; return true; },
  fireLifestone() { return onMainThread(() => !!fTeleLife()); },
  fireMarketplace() { return onMainThread(() => !!fTeleMkt()); },
  stats() { return { capCount, frames: timeline.length }; },
  timeline() {
    // compress: only report gap frames + blit activity
    const gap = timeline.filter((f) => f.rnm === 0);
    const blitFrames = timeline.filter((f) => f.st || f.us || f.cf);
    return { totalFrames: timeline.length, gapFrames: gap.length,
      gapDrawMin: gap.length ? Math.min(...gap.map((f) => f.draw)) : null,
      gapDrawMax: gap.length ? Math.max(...gap.map((f) => f.draw)) : null,
      gapStretchTotal: gap.reduce((a, f) => a + f.st, 0),
      gapUpdSurfTotal: gap.reduce((a, f) => a + f.us, 0),
      gapColorFillTotal: gap.reduce((a, f) => a + f.cf, 0),
      blitFrameSample: blitFrames.slice(0, 20) };
  },
};
