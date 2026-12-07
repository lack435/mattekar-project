// portalspace_motion_probe.js -- settle whether the portal wormhole MOVES.
// The prior RE dumped only the VB (found static) and captured the draw transform ONCE. Motion +
// rotation of a static mesh live in the per-frame WORLD/VIEW matrices, not the VB. This probe hooks
// DrawIndexedPrimitive during portal space (RenderNormalMode NOT running -> fr_rnm===0), and for the
// tunnel-sized draws streams GetTransform(WORLD/VIEW/PROJECTION) every frame + a VB checksum, tagged
// with a frame index + time. Self-driving: fires a lifestone recall on the main thread after install.
'use strict';
const m = Process.getModuleByName('acclient.exe');
const RENDER_NORMAL_MODE = 0x053B40;
const TELE_LIFESTONE = 0x2A29B0, TELE_MARKETPLACE = 0x2A2A40;
const fTeleLife = new NativeFunction(m.base.add(TELE_LIFESTONE), 'bool', [], 'mscdecl');
const fTeleMkt = new NativeFunction(m.base.add(TELE_MARKETPLACE), 'bool', [], 'mscdecl');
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
// No pump means nothing will ever drain this queue, so throw rather than silently
// swallow the job forever.
function onMainThread(fn) {
  if (g_pumpError !== null) throw new Error('no main-thread pump: ' + g_pumpError);
  g_pending.push(fn);
}

let frame = 0;                 // EndScene frame counter
let firedFrame = -1;
let capturedFrames = 0;
const MAX_CAP = 220;           // stream at most this many portal captures
const FIRE_FRAME = 10;         // fire recall almost immediately; ~12s wind-up precedes portal space
const t0 = Date.now();

function readMtx(dev, ts) {
  const buf = Memory.alloc(64);
  if (vfn(dev, D_GETTRANSFORM, 'int', ['pointer', 'uint', 'pointer'])(dev, ts, buf) !== 0) return null;
  const out = [];
  for (let i = 0; i < 16; i++) out.push(Math.round(buf.add(i * 4).readFloat() * 1e4) / 1e4);
  return out;
}

// cheap VB checksum (first 64 verts * stride) to confirm geometry static vs animated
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

let framePicks = 0;
let lastCapMs = 0;             // throttle clock for spacing captures across the gap
let lastInPortal = false;      // assume in-world at start (RNM runs -> fr_rnm>0)
function onDIP(dev, a) {
  const numVtx = a[4].toUInt32();
  const primCount = a[6].toUInt32();
  // tunnel band is ~352 verts (2 subsets). Capture any sizable indexed draw during portal space and
  // report its primCount so we can identify the tunnel by what actually appears. Up to 2 per frame.
  if (numVtx < 200 || numVtx > 600) return;
  if (framePicks >= 1 || capturedFrames >= MAX_CAP) return; // one (base) tunnel draw per frame
  // throttle to ~30ms/sample so ~200 caps span the whole ~6s gap end-to-end
  const now = Date.now();
  if (framePicks === 0 && (now - lastCapMs) < 30) return;
  if (framePicks === 0) lastCapMs = now;
  framePicks++;
  capturedFrames++;
  send({
    type: 'mtx', frame, t: Date.now() - t0, numVtx, primCount,
    world: readMtx(dev, TS_WORLD), view: readMtx(dev, TS_VIEW), proj: readMtx(dev, TS_PROJ),
    vb: vbChecksum(dev),
  });
}

let installed = false;

// EndScene resolution -- the shared, Decal-safe resolver. Never hardcode a d3d9.dll RVA;
// see _endscene.js for the rule, the ADR 0008 B0(a) Decal guard, and the incident that
// taught us both. It defines resolveEndScene(), getEndSceneAddr(), endSceneLooksSane()
// and endSceneRva().
//
// If a loader does not substitute this marker it stays a comment, resolveEndScene is
// undefined, and the try/catch below records the ReferenceError as g_pumpError: no hook
// installed, no 'ready', live client. Never "fix" that with a guessed address.
// #include _endscene.js

let fOrig = null;
const cb = new NativeCallback(function (dev) {
  if (!installed) {
    installed = true;
    Interceptor.attach(vslot(dev, D_DRAWIP), { onEnter(a) { if (fr_rnm === 0) { try { onDIP(a[0], a); } catch (e) {} } } });
    send({ type: 'installed' });
  }
  // pump main-thread jobs
  while (g_pending.length) { const j = g_pending.shift(); try { j(); } catch (e) {} }
  // fire the recall almost immediately; a ~12s cast animation precedes portal space
  if (installed && firedFrame < 0 && frame === FIRE_FRAME) {
    firedFrame = frame;
    try { const ok = !!fTeleMkt(); send({ type: 'fired', dest: 'marketplace', ok, frame }); } catch (e) { send({ type: 'fireerr', e: String(e) }); }
  }
  // heartbeat on portal-state transition (rnm 0 <-> nonzero), plus a slow keepalive every 120 frames
  const inPortal = fr_rnm === 0;
  if (inPortal !== lastInPortal) { send({ type: 'state', frame, inPortal, rnm: fr_rnm, t: Date.now() - t0 }); lastInPortal = inPortal; }
  else if (frame % 1000 === 0) { send({ type: 'alive', frame, rnm: fr_rnm, t: Date.now() - t0 }); }
  frame++;
  fr_rnm = 0;
  framePicks = 0;
  return fOrig ? fOrig(dev) : 0;
}, 'int', ['pointer'], 'stdcall');
// This probe IS the EndScene hook (it also self-fires the recall from inside cb), so a
// failed resolve means no probe -- but we install NO hook rather than guess an address,
// and say so. 'ready' is only sent when we really are hooked.
let g_pumpError = 'EndScene not resolved';
try {
  // Resolves (with the retry CreateDevice needs over RDP) and sanity-checks, or throws.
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
