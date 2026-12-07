// portalspace_light_probe.js -- what LIGHTS does acclient's portal space use?
//
// Found by eye (2026-07-17), not by RE: retail's tunnel is lit DIRECTIONALLY -- a light from the upper
// left falling on the lower right of the ring -- while our reproduction is a pure emissive swirl and so
// is uniform by construction. That is why brightness/saturation tuning would not converge: the mismatch
// is not a level, it is the absence of a light.
//
// CreatureMode_Render lights its scene from exactly two places:
//   1. creature_mode_lights   -> Render_add_static_light per entry
//   2. CObjCell_add_lights(creature_cell) -> the ENV CELL's own baked lights
// Path 1 is populated ONLY by UIElement_Viewport_SetLight, whose only callers are chargen, paperdoll and
// examination (all DISTANT_LIGHT, intensity 2.0, dir (0.3,1.9,0.65)) -- never portal space. So the
// portal's light should be coming from path 2, the 0x0D environment's baked lights, which ADR 0012
// dismissed as "optional detail ... not blocking, since the raw mesh + textures are already captured".
// The mesh and textures were captured; the lights were left in the dat. This probe measures them.
//
// Method: hook Render_add_static_light (0x54DFF0) and dump every LIGHTINFO added while portal space is up
// (RenderNormalMode not running -> fr_rnm===0). LIGHTINFO is 104/0x68, size-asserted against the PDB:
//   type@0x00  offset(Frame)@0x04  viewerspace_location@0x44  color(RGBColor)@0x50
//   intensity@0x5C  falloff@0x60  cone_angle@0x64
// The Frame at +0x04 is {qw,qx,qy,qz, origin{x,y,z}} -- for a DISTANT_LIGHT the direction lives in the
// frame's rotation, so dump the quaternion AND the origin and let the numbers say which carries it.
//
// CALLING CONVENTION IS UNVERIFIED. Ghidra types it `(void *self, LIGHTINFO*, uint, Frame*)` -- the
// leading `self` may mean it inferred a thiscall, but CObjCell_add_static_to_global_lights calls it with
// four real args (&global_offset, lightinfo, cellDID, &global_offset). So do NOT assume: probe ECX and
// stack slots 0..3 alike, score each as a candidate LIGHTINFO*, and report what actually validates. A
// wrong guess here would print plausible garbage, which is worse than nothing.
'use strict';
const m = Process.getModuleByName('acclient.exe');
const RENDER_NORMAL_MODE  = 0x053B40;
// BOTH light paths. CObjCell_add_lights (0x52C560) calls add_static_to_global_lights AND
// add_dynamic_to_global_lights -- hooking only the static one measured "0 lights" and would have
// "proved" the portal is unlit while the dynamic half went unwatched. Hook both or measure nothing.
const ADD_STATIC_LIGHT    = 0x54DFF0;
const ADD_DYNAMIC_LIGHT   = 0x54E030;
const TELE_LIFESTONE      = 0x2A29B0;
const fTeleLife = new NativeFunction(m.base.add(TELE_LIFESTONE), 'bool', [], 'mscdecl');

const r4 = (x) => Math.round(x * 1e4) / 1e4;
const t0 = Date.now();
let fr_rnm = 0;
Interceptor.attach(m.base.add(RENDER_NORMAL_MODE), { onEnter() { fr_rnm++; } });

// A real LIGHTINFO: small enum type, finite sane intensity, colour roughly in 0..1 (or 0..255).
function scoreLightInfo(p) {
  try {
    const type = p.add(0x00).readS32();
    const inten = p.add(0x5C).readFloat();
    const r = p.add(0x50).readFloat(), g = p.add(0x54).readFloat(), b = p.add(0x58).readFloat();
    let s = 0;
    if (type >= 0 && type <= 8) s++;
    if (isFinite(inten) && inten > 0 && inten < 1e4) s++;
    const okc = (v) => isFinite(v) && v >= -0.01 && v <= 255.5;
    if (okc(r) && okc(g) && okc(b)) s++;
    return s;
  } catch (e) { return -1; }
}

function dumpLightInfo(p, tag) {
  const q = [p.add(0x04).readFloat(), p.add(0x08).readFloat(), p.add(0x0C).readFloat(), p.add(0x10).readFloat()];
  const origin = [p.add(0x14).readFloat(), p.add(0x18).readFloat(), p.add(0x1C).readFloat()];
  return {
    via: tag,
    type: p.add(0x00).readS32(),
    quat: q.map(r4),                 // Frame rotation -- a DISTANT_LIGHT's direction should live here
    origin: origin.map(r4),          // Frame origin
    viewerspace: [p.add(0x44).readFloat(), p.add(0x48).readFloat(), p.add(0x4C).readFloat()].map(r4),
    color: [p.add(0x50).readFloat(), p.add(0x54).readFloat(), p.add(0x58).readFloat()].map(r4),
    intensity: r4(p.add(0x5C).readFloat()),
    falloff: r4(p.add(0x60).readFloat()),
    cone_angle: r4(p.add(0x64).readFloat()),
  };
}

let seen = 0, reportedConv = false;
function hookLight(rva, kind) {
Interceptor.attach(m.base.add(rva), {
  onEnter(args) {
    if (fr_rnm !== 0) return;          // world lights are not what we are after
    if (seen >= 24) return;
    try {
      // Candidates: ecx (if thiscall) and the first few stack args (if cdecl/stdcall).
      const cands = [['ecx', this.context.ecx], ['arg0', args[0]], ['arg1', args[1]],
                     ['arg2', args[2]], ['arg3', args[3]]];
      let best = null, bestScore = 0;
      for (const [tag, p] of cands) {
        if (p.isNull()) continue;
        const s = scoreLightInfo(p);
        if (s > bestScore) { bestScore = s; best = [tag, p]; }
      }
      if (!best || bestScore < 3) {
        if (!reportedConv) { reportedConv = true; send({ type: 'noconv', t: Date.now() - t0,
          note: 'no arg scored as a LIGHTINFO -- calling convention or layout wrong, do NOT trust a guess' }); }
        return;
      }
      seen++;
      const info = dumpLightInfo(best[1], best[0]);
      info.type_str = ({0:'INVALID_LIGHT',1:'AMBIENT_LIGHT',2:'POINT_LIGHT',3:'DISTANT_LIGHT',4:'SPOT_LIGHT'})[info.type] || ('?' + info.type);
      info.t = Date.now() - t0;
      info.n = seen;
      info.kind = kind;
      send(Object.assign({ type: 'light' }, info));
    } catch (e) { send({ type: 'err', e: String(e) }); }
  }
});
}
hookLight(ADD_STATIC_LIGHT, 'static');
hookLight(ADD_DYNAMIC_LIGHT, 'dynamic');

let installed = false, frame = 0, firedFrame = -1, lastInPortal = false;

// EndScene resolution -- the shared, Decal-safe resolver. Never hardcode a d3d9.dll RVA.
// #include _endscene.js

let fOrig = null;
const cb = new NativeCallback(function (dev) {
  if (!installed) { installed = true; send({ type: 'installed' }); }
  if (installed && firedFrame < 0 && frame === 10) {
    firedFrame = frame;
    try { const ok = !!fTeleLife(); send({ type: 'fired', dest: 'lifestone', ok }); } catch (e) { send({ type: 'fireerr', e: String(e) }); }
  }
  const inPortal = fr_rnm === 0;
  if (inPortal !== lastInPortal) { send({ type: 'state', t: Date.now() - t0, inPortal, lights: seen }); lastInPortal = inPortal; }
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
