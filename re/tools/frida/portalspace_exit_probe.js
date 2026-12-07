// portalspace_exit_probe.js -- does the FOV/projection warp at the portal->world handoff?
// PROJ was fixed DURING the gap; the exit "high FOV" warp (if any) would show as the projection
// matrix animating over the frames right after RenderNormalMode resumes (rnm 0->1). Each EndScene,
// read PROJ+VIEW off the device and emit only when PROJ changes (>1e-3) or the portal state flips.
'use strict';
const m = Process.getModuleByName('acclient.exe');
const RENDER_NORMAL_MODE = 0x053B40;
const TELE_MARKETPLACE = 0x2A2A40;
const fTeleMkt = new NativeFunction(m.base.add(TELE_MARKETPLACE), 'bool', [], 'mscdecl');
const PSZ = Process.pointerSize;
function vslot(o, i) { return o.readPointer().add(i * PSZ).readPointer(); }
function vfn(o, i, ret, args) { return new NativeFunction(vslot(o, i), ret, args, 'stdcall'); }
const D_GETTRANSFORM = 45, TS_VIEW = 2, TS_PROJ = 3;

let fr_rnm = 0;
Interceptor.attach(m.base.add(RENDER_NORMAL_MODE), { onEnter() { fr_rnm++; } });

function readMtx(dev, ts) {
  const buf = Memory.alloc(64);
  if (vfn(dev, D_GETTRANSFORM, 'int', ['pointer', 'uint', 'pointer'])(dev, ts, buf) !== 0) return null;
  const out = []; for (let i = 0; i < 16; i++) out.push(Math.round(buf.add(i * 4).readFloat() * 1e5) / 1e5);
  return out;
}
function diff(a, b) { if (!a || !b) return true; for (let i = 0; i < 16; i++) if (Math.abs(a[i] - b[i]) > 1e-3) return true; return false; }

let frame = 0, firedFrame = -1, lastInPortal = false, lastProj = null, exitFrame = -1, postExit = 0;
const t0 = Date.now();
let installed = false;
// EndScene resolution -- the shared, Decal-safe resolver. NEVER hardcode a d3d9.dll RVA;
// see _endscene.js for the rule, the ADR 0008 B0(a) Decal guard, and the incident that
// taught us both. (The vslot/vfn/PSZ above are this probe's OWN d3d9 work -- reading the
// device transforms -- and are unrelated to resolving EndScene.)
//
// If a loader does not substitute this marker it stays a comment, resolveEndScene is
// undefined, and the try/catch below records the ReferenceError as g_pumpError: no hook
// installed, no 'ready', client alive.
// #include _endscene.js

let fOrig = null;
const cb = new NativeCallback(function (dev) {
  if (!installed) { installed = true; send({ type: 'installed' }); }
  if (installed && firedFrame < 0 && frame === 10) {
    firedFrame = frame;
    try { send({ type: 'fired', ok: !!fTeleMkt(), frame }); } catch (e) { send({ type: 'fireerr', e: String(e) }); }
  }
  const inPortal = fr_rnm === 0;
  const proj = readMtx(dev, TS_PROJ);
  if (inPortal !== lastInPortal) {
    send({ type: 'state', frame, t: Date.now() - t0, inPortal, proj, view: readMtx(dev, TS_VIEW) });
    if (lastInPortal && !inPortal) { exitFrame = frame; postExit = 0; }  // just exited portal
    lastInPortal = inPortal;
  }
  // emit projection whenever it changes, and for ~40 frames right after exit regardless
  const nearExit = exitFrame >= 0 && postExit < 40;
  if (diff(proj, lastProj) || nearExit) {
    send({ type: 'proj', frame, t: Date.now() - t0, rnm: fr_rnm, proj });
    lastProj = proj;
  }
  if (exitFrame >= 0 && postExit < 40) postExit++;
  frame++;
  fr_rnm = 0;
  return fOrig ? fOrig(dev) : 0;
}, 'int', ['pointer'], 'stdcall');
// This probe IS the EndScene hook, so a failed resolve means no probe -- but we install
// NO hook rather than guess an address, and say so. 'ready' is only sent when we really
// are hooked, so a driver waiting on it fails loudly instead of watching a dead script.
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
