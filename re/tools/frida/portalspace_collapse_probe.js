// portalspace_collapse_probe.js -- find WHERE acclient's portal collapse STARTS.
//
// Why this exists: ADR 0012 P2 syncs UE's exit to SmartBox.creature_mode's falling edge (CM_OFF),
// on the belief that CM_OFF is when "the client's exit warp plays". A frame-by-frame video A/B
// (2026-07-16) says otherwise: CM_OFF is the MIDPOINT of the client's exit, not its start --
// acclient's portal has ALREADY finished collapsing by then, and CM_OFF begins its ~984 ms world
// reveal (the ~990 ms FOV ramp portalspace_exit_probe.js measured). So the collapse happens EARLIER,
// inside portal space, and we have no signal for its start edge. This probe measures that edge.
//
// Method: portal space is exactly `RenderNormalMode not running` (fr_rnm===0), during which the tunnel
// is drawn by CreatureMode_Render. Per the RE reference, the tunnel's camera is only bound TRANSIENTLY
// during that draw -- an EndScene-time matrix read returns a stale constant and looks like a fixed
// camera (a documented trap). So sample GetTransform INSIDE the tunnel's DrawIndexedPrimitive.
//
// Output is deliberately COMPACT (a fixed numeric tuple per sample, not three raw matrices): the
// question is "when does a ramp START", which needs a dense time series, and dumping 16 floats x3 x220
// buries the signal. Fields chosen to expose any collapse however it is implemented:
//   ws0/ws1/ws2 - WORLD basis lengths -> a mesh that SCALES away
//   wt*         - WORLD translation   -> a mesh that RECEDES
//   vt*         - VIEW translation    -> a camera that pulls back / dollies
//   p00/p11     - PROJECTION cot terms -> an in-portal FOV ramp (the world-side analogue of the exit)
// Whichever column ramps in the last ~1 s before the portal->world transition IS the collapse, and its
// first moving sample is the start edge we need. Flat across every column = the collapse is not in the
// draw transform at all (e.g. it is in the VB, a material, or the tunnel is swapped) -> vb catches the
// VB case, and that null result is itself informative rather than a silent nothing.
//
// Self-driving: fires a LIFESTONE recall (matching the same-landblock case the mismatch was seen in --
// NOT marketplace, which is the cold cross-landblock path and a different beast).
'use strict';
const m = Process.getModuleByName('acclient.exe');
const RENDER_NORMAL_MODE = 0x053B40;
const TELE_LIFESTONE = 0x2A29B0;
const fTeleLife = new NativeFunction(m.base.add(TELE_LIFESTONE), 'bool', [], 'mscdecl');
const PSZ = Process.pointerSize;
function vslot(o, i) { return o.readPointer().add(i * PSZ).readPointer(); }
function vfn(o, i, ret, args) { return new NativeFunction(vslot(o, i), ret, args, 'stdcall'); }
const D_GETSTREAMSOURCE = 101, D_DRAWIP = 82, D_GETTRANSFORM = 45;
const R_RELEASE = 2, BUF_LOCK = 11, BUF_UNLOCK = 12;
const D3DLOCK_READONLY = 0x10;
const TS_VIEW = 2, TS_PROJ = 3, TS_WORLD = 256;

let fr_rnm = 0;
Interceptor.attach(m.base.add(RENDER_NORMAL_MODE), { onEnter() { fr_rnm++; } });

const g_pending = [];
function onMainThread(fn) {
  if (g_pumpError !== null) throw new Error('no main-thread pump: ' + g_pumpError);
  g_pending.push(fn);
}

let frame = 0;
let firedFrame = -1;
let capturedFrames = 0;
const MAX_CAP = 400;      // ~25 ms spacing over a ~6 s portal window, with headroom
const FIRE_FRAME = 10;
const t0 = Date.now();

function readMtx(dev, ts) {
  const buf = Memory.alloc(64);
  if (vfn(dev, D_GETTRANSFORM, 'int', ['pointer', 'uint', 'pointer'])(dev, ts, buf) !== 0) return null;
  const out = [];
  for (let i = 0; i < 16; i++) out.push(buf.add(i * 4).readFloat());
  return out;
}

function vbChecksum(dev) {
  try {
    const ppVB = Memory.alloc(PSZ), pOff = Memory.alloc(4), pStr = Memory.alloc(4);
    if (vfn(dev, D_GETSTREAMSOURCE, 'int', ['pointer', 'uint', 'pointer', 'pointer', 'pointer'])(dev, 0, ppVB, pOff, pStr) !== 0) return null;
    const vb = ppVB.readPointer(); if (vb.isNull()) return null;
    const stride = pStr.readU32();
    const pp = Memory.alloc(PSZ);
    let sum = 0;
    if (vfn(vb, BUF_LOCK, 'int', ['pointer', 'uint', 'uint', 'pointer', 'uint'])(vb, 0, 0, pp, D3DLOCK_READONLY) === 0) {
      const base = pp.readPointer();
      const n = Math.min(64 * stride, 4096);
      for (let i = 0; i < n; i += 4) sum = (sum + base.add(i).readU32()) >>> 0;
      vfn(vb, BUF_UNLOCK, 'int', ['pointer'])(vb);
    }
    vfn(vb, R_RELEASE, 'uint', ['pointer'])(vb);
    return sum >>> 0;
  } catch (e) { return null; }
}

const r4 = (x) => Math.round(x * 1e4) / 1e4;
const basisLen = (m4, r) => r4(Math.hypot(m4[r * 4], m4[r * 4 + 1], m4[r * 4 + 2]));

let framePicks = 0;
let lastCapMs = 0;
let lastInPortal = false;
function onDIP(dev, a) {
  const numVtx = a[4].toUInt32();
  if (numVtx < 200 || numVtx > 600) return;   // the tunnel band is ~352 verts (2 subsets)
  if (framePicks >= 1 || capturedFrames >= MAX_CAP) return;
  const now = Date.now();
  if (framePicks === 0 && (now - lastCapMs) < 25) return;
  if (framePicks === 0) lastCapMs = now;
  framePicks++;
  capturedFrames++;
  const w = readMtx(dev, TS_WORLD), v = readMtx(dev, TS_VIEW), p = readMtx(dev, TS_PROJ);
  if (!w || !v || !p) return;
  send({
    type: 's', t: Date.now() - t0, frame, numVtx,
    ws0: basisLen(w, 0), ws1: basisLen(w, 1), ws2: basisLen(w, 2),
    wt: [r4(w[12]), r4(w[13]), r4(w[14])],
    vt: [r4(v[12]), r4(v[13]), r4(v[14])],
    p00: r4(p[0]), p11: r4(p[5]),
    vb: vbChecksum(dev),
  });
}

let installed = false;

// EndScene resolution -- the shared, Decal-safe resolver. Never hardcode a d3d9.dll RVA;
// see _endscene.js for the rule, the ADR 0008 B0(a) Decal guard, and the incident that taught us both.
// #include _endscene.js

let fOrig = null;
const cb = new NativeCallback(function (dev) {
  if (!installed) {
    installed = true;
    Interceptor.attach(vslot(dev, D_DRAWIP), { onEnter(a) { if (fr_rnm === 0) { try { onDIP(a[0], a); } catch (e) {} } } });
    send({ type: 'installed' });
  }
  while (g_pending.length) { const j = g_pending.shift(); try { j(); } catch (e) {} }
  // Same PROJECTION, read at ENDSCENE instead of inside the tunnel draw. The bridge polls at EndScene,
  // so whether the collapse is visible from HERE decides whether it can publish the client's live FOV at
  // all. The RE reference says PROJECTION (unlike VIEW) is stable at EndScene -- but that was established
  // on the WORLD side of the handoff, so it is an assumption in portal space until this says otherwise.
  // Emitted as its own event so the two read sites can be diffed frame-by-frame from one recall.
  if (fr_rnm === 0) {
    try {
      const p = readMtx(dev, TS_PROJ);
      if (p) send({ type: 'es', t: Date.now() - t0, frame, p00: r4(p[0]), p11: r4(p[5]) });
    } catch (e) {}
  }
  if (installed && firedFrame < 0 && frame === FIRE_FRAME) {
    firedFrame = frame;
    try { const ok = !!fTeleLife(); send({ type: 'fired', dest: 'lifestone', ok, frame }); } catch (e) { send({ type: 'fireerr', e: String(e) }); }
  }
  // The portal->world transition IS acclient's CM_OFF (RenderNormalMode resuming == SetNormalMode
  // clearing creature_mode). Stamping it here means this probe needs no second log to correlate
  // against: every sample's `t` is directly comparable to this event's `t`.
  const inPortal = fr_rnm === 0;
  if (inPortal !== lastInPortal) { send({ type: 'state', frame, inPortal, t: Date.now() - t0, caps: capturedFrames }); lastInPortal = inPortal; }
  frame++;
  fr_rnm = 0;
  framePicks = 0;
  return fOrig ? fOrig(dev) : 0;
}, 'int', ['pointer'], 'stdcall');

let g_pumpError = 'EndScene not resolved';
try {
  const addr = resolveEndScene();
  const orig = Interceptor.replaceFast(addr, cb);
  fOrig = new NativeFunction(orig, 'int', ['pointer'], 'stdcall');
  g_pumpError = null;
  send({ type: 'pump', ok: true, endScene: addr.toString(), rva: endSceneRva(addr) });
  send({ type: 'ready' });
} catch (e) {
  g_pumpError = String(e && e.message ? e.message : e);
  send({ type: 'pump', ok: false, error: g_pumpError });
}
