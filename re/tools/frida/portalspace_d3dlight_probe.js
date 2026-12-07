// portalspace_d3dlight_probe.js -- ask the DEVICE which lights are on during the tunnel draw.
//
// portalspace_light_probe.js hooked Render_add_static_light + Render_add_dynamic_light and measured ZERO
// calls during portal space, and CreatureMode_Render leaves the sunlight set disabled -- from which I
// concluded "retail's portal space has no lights at all". That conclusion was WRONG, and
// portalspace_renderstate_probe.js caught it: at the tunnel's own DrawIndexedPrimitive the device reports
//   LIGHTING = TRUE, COLORVERTEX = TRUE, AMBIENT = 0xff4d4d4d, stage0 = MODULATE(TEXTURE, DIFFUSE)
// With lighting enabled, DIFFUSE is the LIT colour, computed from the vertex normals the VB carries. So
// the mesh IS being shaded -- which is what the user saw and I argued away.
//
// The error was measuring the WRAPPER instead of the STATE: "the portal adds no lights" does not mean
// "no lights are enabled". D3D light state is device-global and STICKY -- whatever the world render left
// enabled is still enabled unless something turns it off, and Render_reset_active_lights_state may well
// not. (Exactly the same mistake as hooking only the static light path and missing the dynamic one.)
//
// So: ask the device. GetLightEnable(i) for 0..MaxActiveLights, GetLight(i) for the enabled ones, plus
// the material -- read INSIDE the tunnel's draw call, because that is the only moment the state that
// actually shades the tunnel is bound.
//
// D3DLIGHT9 (packed, 4-byte aligned):
//   0x00 Type(u32: 1=POINT 2=SPOT 3=DIRECTIONAL)  0x04 Diffuse(4f)  0x14 Specular(4f)  0x24 Ambient(4f)
//   0x34 Position(3f)  0x40 Direction(3f)  0x4C Range  0x50 Falloff  0x54 Attenuation0/1/2  0x60 Theta
//   0x64 Phi   => 0x68 bytes
'use strict';
const m = Process.getModuleByName('acclient.exe');
const RENDER_NORMAL_MODE = 0x053B40;
const TELE_LIFESTONE = 0x2A29B0;
const fTeleLife = new NativeFunction(m.base.add(TELE_LIFESTONE), 'bool', [], 'mscdecl');
const PSZ = Process.pointerSize;
function vslot(o, i) { return o.readPointer().add(i * PSZ).readPointer(); }
function vfn(o, i, ret, args) { return new NativeFunction(vslot(o, i), ret, args, 'stdcall'); }
const D_DRAWIP = 82, D_GETLIGHT = 52, D_GETLIGHTENABLE = 54, D_GETMATERIAL = 50, D_GETTRANSFORM = 45;
const TS_VIEW = 2, TS_WORLD = 256;
const LTYPE = { 1: 'POINT', 2: 'SPOT', 3: 'DIRECTIONAL' };

const r4 = (x) => Math.round(x * 1e4) / 1e4;
let fr_rnm = 0;
Interceptor.attach(m.base.add(RENDER_NORMAL_MODE), { onEnter() { fr_rnm++; } });
const t0 = Date.now();
let dumped = false, frame = 0, firedFrame = -1, installed = false, lastInPortal = false;

function readLight(dev, i) {
  const buf = Memory.alloc(0x68);
  if (vfn(dev, D_GETLIGHT, 'int', ['pointer', 'uint', 'pointer'])(dev, i, buf) !== 0) return null;
  const f = (o) => buf.add(o).readFloat();
  const t = buf.readU32();
  return {
    index: i, type: LTYPE[t] || t,
    diffuse: [f(0x04), f(0x08), f(0x0C), f(0x10)].map(r4),
    ambient: [f(0x24), f(0x28), f(0x2C), f(0x30)].map(r4),
    position: [f(0x34), f(0x38), f(0x3C)].map(r4),
    direction: [f(0x40), f(0x44), f(0x48)].map(r4),
    range: r4(f(0x4C)), atten: [f(0x54), f(0x58), f(0x5C)].map(r4),
  };
}

function onDIP(dev, a) {
  if (a[4].toUInt32() !== 352 || dumped) return;
  dumped = true;
  try {
    const enabled = [], lights = [];
    const pb = Memory.alloc(4);
    for (let i = 0; i < 16; i++) {
      if (vfn(dev, D_GETLIGHTENABLE, 'int', ['pointer', 'uint', 'pointer'])(dev, i, pb) !== 0) continue;
      if (pb.readU32()) { enabled.push(i); const L = readLight(dev, i); if (L) lights.push(L); }
    }
    // The material decides how DIFFUSE/AMBIENT are weighted; without it the light numbers mean little.
    const mat = Memory.alloc(0x44);
    let material = null;
    if (vfn(dev, D_GETMATERIAL, 'int', ['pointer', 'pointer'])(dev, mat) === 0) {
      const f = (o) => r4(mat.add(o).readFloat());
      material = { diffuse: [f(0), f(4), f(8), f(12)], ambient: [f(16), f(20), f(24), f(28)],
                   emissive: [f(48), f(52), f(56), f(60)], power: f(64) };
    }
    // A DIRECTIONAL light's Direction is in WORLD space; the tunnel's WORLD matrix says how the mesh is
    // oriented at this instant. Both together decide whether the lit side is welded to the mesh (rotates
    // with it) or fixed in space -- which is the whole question.
    const wbuf = Memory.alloc(64), vbuf = Memory.alloc(64);
    vfn(dev, D_GETTRANSFORM, 'int', ['pointer', 'uint', 'pointer'])(dev, TS_WORLD, wbuf);
    vfn(dev, D_GETTRANSFORM, 'int', ['pointer', 'uint', 'pointer'])(dev, TS_VIEW, vbuf);
    const mtx = (b) => { const o = []; for (let i = 0; i < 16; i++) o.push(r4(b.add(i * 4).readFloat())); return o; };
    send({ type: 'lights', t: Date.now() - t0, enabledIndices: enabled, count: lights.length,
           lights, material, world: mtx(wbuf), view: mtx(vbuf) });
  } catch (e) { send({ type: 'err', e: String(e) }); }
}

// EndScene resolution -- the shared, Decal-safe resolver. Never hardcode a d3d9.dll RVA.
// #include _endscene.js

let fOrig = null;
const cb = new NativeCallback(function (dev) {
  if (!installed) {
    installed = true;
    Interceptor.attach(vslot(dev, D_DRAWIP), { onEnter(a) { if (fr_rnm === 0) { try { onDIP(a[0], a); } catch (e) {} } } });
    send({ type: 'installed' });
  }
  if (installed && firedFrame < 0 && frame === 10) {
    firedFrame = frame;
    try { const ok = !!fTeleLife(); send({ type: 'fired', dest: 'lifestone', ok }); } catch (e) { send({ type: 'fireerr', e: String(e) }); }
  }
  const inPortal = fr_rnm === 0;
  if (inPortal !== lastInPortal) { send({ type: 'portal', t: Date.now() - t0, inPortal, dumped }); lastInPortal = inPortal; }
  frame++; fr_rnm = 0;
  return fOrig ? fOrig(dev) : 0;
}, 'int', ['pointer'], 'stdcall');

let g_pumpError = 'EndScene not resolved';
try {
  const addr = resolveEndScene();
  const orig = Interceptor.replaceFast(addr, cb);
  fOrig = new NativeFunction(orig, 'int', ['pointer'], 'stdcall');
  g_pumpError = null;
  send({ type: 'pump', ok: true, endScene: addr.toString() });
  send({ type: 'ready' });
} catch (e) {
  g_pumpError = String(e && e.message ? e.message : e);
  send({ type: 'pump', ok: false, error: g_pumpError });
}
