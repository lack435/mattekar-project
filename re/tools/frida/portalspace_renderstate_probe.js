// portalspace_renderstate_probe.js -- HOW does acclient actually composite the tunnel?
//
// The puzzle: retail's tunnel shows a brightness gradient that ROTATES WITH THE MESH (confirmed in
// motion, 2026-07-17). Everything that could obviously cause it has been measured away:
//   - no lights at all: Render_add_static_light AND Render_add_dynamic_light hooked -> 0 calls
//   - sunlight set explicitly DISABLED at draw time (CreatureMode_Render useSunlightSet(...,0))
//   - vertex colour is WHITE with only two alphas (0xFFFFFFFF x256, 0xBFFFFFFF x96) -- no RGB gradient
//   - both UV sets are byte-identical -- no second mapping
//   - the outer swirl texture is uniform turbulence and tiles ~43x around, so it cannot make a
//     once-per-revolution gradient on its own
//   - geometry is a TORUS: radius 45.4..56.5 about Z, tube only +-5.56 thick
//
// What is left is HOW it is drawn. Two clues point the same way: the vertex data carries ALPHA (191 on
// 96 verts, 255 on 256), and CreatureMode_Render ends with D3DPolyRender_FlushAlphaList -- the tunnel is
// in the ALPHA list. If it is translucent, then wherever the view ray crosses MORE of the ring the
// layers accumulate and read brighter, with no light involved -- and that pattern is welded to the
// geometry, so it rotates with it. That matches the observation exactly. But it is a HYPOTHESIS, and
// this feature has punished every hypothesis that was not measured, so: read the state, do not guess it.
//
// Dumps, at the tunnel's DrawIndexedPrimitive (numVtx 352) while portal space is up (fr_rnm===0):
//   - the blend/z/cull/fog state that decides how layers accumulate
//   - LIGHTING + AMBIENT + the D3D material, to CONFIRM from the device (not just from Ghidra) that
//     fixed-function lighting really is off -- an independent check on the "no lights" result
//   - texture stage 0/1 colour+alpha ops and TEXCOORDINDEX -- how the two swirl layers combine, and
//     whether the second stage even uses the second UV set
//   - which textures are bound (GetTexture is vtable 64; 65 is SetTexture and calling it here would
//     corrupt state and crash the client -- documented trap in portal-space-render.md)
'use strict';
const m = Process.getModuleByName('acclient.exe');
const RENDER_NORMAL_MODE = 0x053B40;
const TELE_LIFESTONE = 0x2A29B0;
const fTeleLife = new NativeFunction(m.base.add(TELE_LIFESTONE), 'bool', [], 'mscdecl');
const PSZ = Process.pointerSize;
function vslot(o, i) { return o.readPointer().add(i * PSZ).readPointer(); }
function vfn(o, i, ret, args) { return new NativeFunction(vslot(o, i), ret, args, 'stdcall'); }
const D_DRAWIP = 82, D_GETRENDERSTATE = 58, D_GETTEXSTAGE = 66, D_GETTEXTURE = 64, D_GETMATERIAL = 50;

const RS = { ZENABLE:7, ZWRITEENABLE:14, ALPHATESTENABLE:15, SRCBLEND:19, DESTBLEND:20, CULLMODE:22,
             ALPHAREF:24, ALPHAFUNC:25, ALPHABLENDENABLE:27, FOGENABLE:28, SPECULARENABLE:29,
             FOGCOLOR:34, TEXTUREFACTOR:60, LIGHTING:137, AMBIENT:139, COLORVERTEX:141,
             SHADEMODE:9, BLENDOP:171 };
const BLEND = {1:'ZERO',2:'ONE',3:'SRCCOLOR',4:'INVSRCCOLOR',5:'SRCALPHA',6:'INVSRCALPHA',7:'DESTALPHA',
               8:'INVDESTALPHA',9:'DESTCOLOR',10:'INVDESTCOLOR',11:'SRCALPHASAT'};
const TOP = {1:'DISABLE',2:'SELECTARG1',3:'SELECTARG2',4:'MODULATE',5:'MODULATE2X',6:'MODULATE4X',
             7:'ADD',8:'ADDSIGNED',9:'ADDSIGNED2X',10:'SUBTRACT',11:'ADDSMOOTH',
             12:'BLENDDIFFUSEALPHA',13:'BLENDTEXTUREALPHA',14:'BLENDFACTORALPHA',
             15:'BLENDTEXTUREALPHAPM',16:'BLENDCURRENTALPHA',24:'DOTPRODUCT3'};
const TSS = { COLOROP:1, COLORARG1:2, COLORARG2:3, ALPHAOP:4, ALPHAARG1:5, ALPHAARG2:6, TEXCOORDINDEX:11 };
const ARG = {0:'DIFFUSE',1:'CURRENT',2:'TEXTURE',3:'TFACTOR',4:'SPECULAR',5:'TEMP'};
const argName = (v) => (ARG[v & 0xF] || ('?' + (v & 0xF))) + ((v & 0x10) ? '|COMPLEMENT' : '') + ((v & 0x20) ? '|ALPHAREPLICATE' : '');

let fr_rnm = 0;
Interceptor.attach(m.base.add(RENDER_NORMAL_MODE), { onEnter() { fr_rnm++; } });

const t0 = Date.now();
let dumped = false, frame = 0, firedFrame = -1, installed = false, lastInPortal = false;

function getRS(dev, v) {
  const p = Memory.alloc(4);
  if (vfn(dev, D_GETRENDERSTATE, 'int', ['pointer', 'uint', 'pointer'])(dev, v, p) !== 0) return null;
  return p.readU32();
}
function getTSS(dev, stage, v) {
  const p = Memory.alloc(4);
  if (vfn(dev, D_GETTEXSTAGE, 'int', ['pointer', 'uint', 'uint', 'pointer'])(dev, stage, v, p) !== 0) return null;
  return p.readU32();
}
function getTex(dev, stage) {
  const pp = Memory.alloc(PSZ);
  if (vfn(dev, D_GETTEXTURE, 'int', ['pointer', 'uint', 'pointer'])(dev, stage, pp) !== 0) return null;
  const t = pp.readPointer();
  if (t.isNull()) return null;
  try { vfn(t, 2, 'uint', ['pointer'])(t); } catch (e) {}   // GetTexture AddRefs; release it
  return t.toString();
}

function onDIP(dev, a) {
  const numVtx = a[4].toUInt32();
  if (numVtx !== 352 || dumped) return;
  dumped = true;
  try {
    const rs = {};
    for (const k of Object.keys(RS)) rs[k] = getRS(dev, RS[k]);
    const out = {
      type: 'state', t: Date.now() - t0, numVtx, primCount: a[6].toUInt32(),
      blend: {
        alphaBlendEnable: !!rs.ALPHABLENDENABLE,
        src: BLEND[rs.SRCBLEND] || rs.SRCBLEND,
        dest: BLEND[rs.DESTBLEND] || rs.DESTBLEND,
        blendOp: rs.BLENDOP,
        alphaTestEnable: !!rs.ALPHATESTENABLE, alphaFunc: rs.ALPHAFUNC, alphaRef: rs.ALPHAREF,
      },
      depth: { zEnable: rs.ZENABLE, zWriteEnable: !!rs.ZWRITEENABLE, cullMode: rs.CULLMODE },
      // The independent check on "no lights": if LIGHTING is FALSE the device is not lighting this at
      // all, and the vertex normals in the VB are decoration -- which would settle it from the D3D side.
      lighting: {
        enabled: !!rs.LIGHTING,
        ambient: rs.AMBIENT === null ? null : '0x' + rs.AMBIENT.toString(16).padStart(8, '0'),
        colorVertex: !!rs.COLORVERTEX, specular: !!rs.SPECULARENABLE, shadeMode: rs.SHADEMODE,
      },
      fog: { enabled: !!rs.FOGENABLE, color: rs.FOGCOLOR === null ? null : '0x' + rs.FOGCOLOR.toString(16) },
      textureFactor: rs.TEXTUREFACTOR === null ? null : '0x' + rs.TEXTUREFACTOR.toString(16).padStart(8, '0'),
      stages: [],
    };
    for (let s = 0; s < 3; s++) {
      const colorOp = getTSS(dev, s, TSS.COLOROP);
      if (colorOp === 1 || colorOp === null) { out.stages.push({ stage: s, colorOp: 'DISABLE' }); break; }
      out.stages.push({
        stage: s,
        colorOp: TOP[colorOp] || colorOp,
        colorArg1: argName(getTSS(dev, s, TSS.COLORARG1)),
        colorArg2: argName(getTSS(dev, s, TSS.COLORARG2)),
        alphaOp: TOP[getTSS(dev, s, TSS.ALPHAOP)] || getTSS(dev, s, TSS.ALPHAOP),
        alphaArg1: argName(getTSS(dev, s, TSS.ALPHAARG1)),
        alphaArg2: argName(getTSS(dev, s, TSS.ALPHAARG2)),
        texCoordIndex: getTSS(dev, s, TSS.TEXCOORDINDEX),
        texture: getTex(dev, s),
      });
    }
    send(out);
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
