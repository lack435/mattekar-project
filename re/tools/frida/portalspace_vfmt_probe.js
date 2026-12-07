// portalspace_vfmt_probe.js -- what IS the tunnel's vertex format, actually?
//
// The 44-byte stride was decoded by INFERENCE: pos(0) normal(12) diffuse(24) uv0(28) uv1(36). The
// diffuse and UVs verified independently (2 sane D3DCOLORs; UV ranges matching the ~43x/7x tiling), and
// all 352 "normals" are unit length -- which is why the guess looked safe.
//
// It is not safe. Adding a lambert off those "normals" produced hard flat strips that the user can see
// and that vanish the instant the lambert is flattened, and the vectors themselves are incoherent for a
// tube: eight verts within ~1 unit of each other carry normals pointing in opposite directions
// ((0.537,0.844,-0.006) vs (0.495,-0.339,-0.800) vs (-0.504,0.326,-0.800)). Unit length is necessary,
// not sufficient -- a tangent, a binormal, or a packed direction is unit too.
//
// So ask the device instead of the byte offsets (indices below; do NOT retype them from memory):
//   GetFVF                -> nonzero if the draw uses a fixed FVF; the bits ARE the layout
//   GetVertexDeclaration  -> the declaration object; decl->GetDeclaration names every element
// Either answers it outright: whether D3DFVF_NORMAL / D3DDECLUSAGE_NORMAL is even present, and at what
// offset. If there is NO normal element, then LIGHTING=TRUE + COLORVERTEX=TRUE means acclient's shading
// comes from somewhere else entirely and our lambert is built on a fiction.
//
// D3DVERTEXELEMENT9 = {u16 Stream, u16 Offset, u8 Type, u8 Method, u8 Usage, u8 UsageIndex} = 8 bytes,
// terminated by D3DDECL_END: Stream=0xFF, Type=17(UNUSED).
'use strict';
const m = Process.getModuleByName('acclient.exe');
const RENDER_NORMAL_MODE = 0x053B40;
const TELE_LIFESTONE = 0x2A29B0;
const fTeleLife = new NativeFunction(m.base.add(TELE_LIFESTONE), 'bool', [], 'mscdecl');
const PSZ = Process.pointerSize;
function vslot(o, i) { return o.readPointer().add(i * PSZ).readPointer(); }
function vfn(o, i, ret, args) { return new NativeFunction(vslot(o, i), ret, args, 'stdcall'); }
// Vtable indices, transcribed from Windows Kits/10/Include/*/shared/d3d9.h. GETTERS ONLY.
//   IDirect3DDevice9:              82 DrawIndexedPrimitive  88 GetVertexDeclaration  90 GetFVF
//                                 101 GetStreamSource
//   IDirect3DVertexDeclaration9:    3 GetDevice   4 GetDeclaration   <-- 3 is NOT GetDeclaration
//
// INCIDENT (2026-07-18), twice, in this one file. Read this before touching an index.
//  a) A first revision guessed 71/89 for GetFVF/GetVertexDeclaration and got a plausible "fvf = 0x0"
//     back -- from unrelated functions. The "fix" then INVENTED an off-by-one rule ("this client's table
//     runs 1 lower from GetTexture on") out of two anchors -- GetTexture 64, GetStreamSource 101 -- that
//     are simply the CORRECT standard indices. (portal-space-render.md's "GetTexture is vtable 64, not
//     65" corrects a common misreading; it does not describe a client quirk.) Shifting by -1 turned both
//     reads into WRITES: 89 = SetFVF, 87 = SetVertexDeclaration, called with a garbage pointer mid-draw.
//     DEAD CLIENT.
//  b) The same revision called decl vtable 3 believing it was GetDeclaration. It is GetDevice. It
//     returned S_OK and wrote a device POINTER into the element buffer, which the walk then decoded as
//     D3DVERTEXELEMENT9[] -- yielding "stream: 35200" (the low half of that pointer) and 64 zero-filled
//     "POSITION FLOAT1" elements. That fabrication was believed, and written into the RE doc as a claim
//     about how D3D behaves when an FVF is bound. It was our bug, not D3D.
//
// Three rules, all learned the hard way:
//   1. A wrong vtable index does not fault -- it ANSWERS. A success return proves nothing about which
//      function ran. Never accept a value whose function you have not confirmed against the header.
//   2. The neighbours of a getter are its SETTER and other getters. Off-by-one is a coin flip between
//      "wrong answer" and "silently corrupt the device". Never "adjust" an index from anchors.
//   3. When a read returns something incoherent, suspect the READ before you conclude anything about the
//      subject -- and never promote incoherent output to a documented fact.
const D_DRAWIP = 82, D_GETFVF = 90, D_GETVDECL = 88, D_GETSTREAMSOURCE = 101;
const DECL_GETDECLARATION = 4;

const DECLTYPE = {0:'FLOAT1',1:'FLOAT2',2:'FLOAT3',3:'FLOAT4',4:'D3DCOLOR',5:'UBYTE4',6:'SHORT2',
                  7:'SHORT4',8:'UBYTE4N',9:'SHORT2N',10:'SHORT4N',11:'USHORT2N',12:'USHORT4N',
                  13:'UDEC3',14:'DEC3N',15:'FLOAT16_2',16:'FLOAT16_4',17:'UNUSED'};
const DECLUSAGE = {0:'POSITION',1:'BLENDWEIGHT',2:'BLENDINDICES',3:'NORMAL',4:'PSIZE',5:'TEXCOORD',
                   6:'TANGENT',7:'BINORMAL',8:'TESSFACTOR',9:'POSITIONT',10:'COLOR',11:'FOG',
                   12:'DEPTH',13:'SAMPLE'};
// D3DFVF position/format bits, so a raw FVF is reported in English rather than as a hex blob.
function fvfBits(f) {
  const out = [];
  const pos = f & 0x00E;
  out.push({2:'XYZ',4:'XYZRHW',6:'XYZB1',8:'XYZB2',10:'XYZB3',12:'XYZB4',14:'XYZB5'}[pos] || ('POS?' + pos));
  if (f & 0x010) out.push('NORMAL');
  if (f & 0x020) out.push('PSIZE');
  if (f & 0x040) out.push('DIFFUSE');
  if (f & 0x080) out.push('SPECULAR');
  const tex = (f >> 8) & 0xF;
  out.push('TEX' + tex);
  return out;
}

let fr_rnm = 0;
Interceptor.attach(m.base.add(RENDER_NORMAL_MODE), { onEnter() { fr_rnm++; } });
const t0 = Date.now();
let dumped = false, frame = 0, firedFrame = -1, installed = false, lastInPortal = false;

function onDIP(dev, a) {
  if (a[4].toUInt32() !== 352 || dumped) return;
  dumped = true;
  try {
    const out = { type: 'vfmt', t: Date.now() - t0, numVtx: 352 };

    // Each read stands alone. A previous run threw inside the declaration walk and the exception ate the
    // whole send -- so the FVF, which had already been read successfully, was never reported. Independent
    // try/catch per read: a probe that returns partial truth beats one that returns nothing.
    try {
      const pf = Memory.alloc(4);
      if (vfn(dev, D_GETFVF, 'int', ['pointer', 'pointer'])(dev, pf) === 0) {
        const f = pf.readU32();
        out.fvf = '0x' + f.toString(16);
        out.fvfDecoded = f ? fvfBits(f) : '(0 -- using a vertex DECLARATION, not an FVF)';
        out.fvfHasNormal = !!(f & 0x010);
      }
    } catch (e) { out.fvfErr = String(e); }

    // The declaration is authoritative when FVF is 0. Allocate a generous fixed buffer rather than the
    // GetDeclaration(NULL, &count) sizing call -- passing NULL is what threw the access violation.
    try {
      const ppd = Memory.alloc(PSZ);
      if (vfn(dev, D_GETVDECL, 'int', ['pointer', 'pointer'])(dev, ppd) === 0) {
        const decl = ppd.readPointer();
        if (decl.isNull()) {
          out.declaration = '(none -- device has no vertex declaration bound)';
        } else {
          const MAXEL = 64;
          const pn = Memory.alloc(4); pn.writeU32(MAXEL);
          const buf = Memory.alloc(8 * (MAXEL + 1));
          if (vfn(decl, DECL_GETDECLARATION, 'int', ['pointer', 'pointer', 'pointer'])(decl, buf, pn) === 0) {
            const els = [];
            const n = Math.min(pn.readU32(), MAXEL);   // trust the returned count, not just D3DDECL_END
            for (let i = 0; i < n; i++) {
              const o = buf.add(i * 8);
              const stream = o.readU16();
              if (stream === 0xFF) break;   // D3DDECL_END
              els.push({
                stream, offset: o.add(2).readU16(),
                type: DECLTYPE[o.add(4).readU8()] || o.add(4).readU8(),
                usage: DECLUSAGE[o.add(6).readU8()] || o.add(6).readU8(),
                usageIndex: o.add(7).readU8(),
              });
            }
            out.declElementCount = pn.readU32();
            out.declaration = els;
            out.declHasNormal = els.some((e) => e.usage === 'NORMAL');
          }
          try { vfn(decl, 2, 'uint', ['pointer'])(decl); } catch (e) {}  // GetVertexDeclaration AddRefs
        }
      }
    } catch (e) { out.declErr = String(e); }

    // The stride the device actually reads with -- confirms (or refutes) the 44 the dump assumed.
    const ppVB = Memory.alloc(PSZ), pOff = Memory.alloc(4), pStr = Memory.alloc(4);
    if (vfn(dev, D_GETSTREAMSOURCE, 'int', ['pointer', 'uint', 'pointer', 'pointer', 'pointer'])(dev, 0, ppVB, pOff, pStr) === 0) {
      out.streamStride = pStr.readU32();
      out.streamOffset = pOff.readU32();
      const vb = ppVB.readPointer();
      if (!vb.isNull()) { try { vfn(vb, 2, 'uint', ['pointer'])(vb); } catch (e) {} }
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
