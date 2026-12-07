// d3dservice_geom_probe.js -- ADR 0008 B2d: identify how D3DService submits marker GEOMETRY.
//
// B2c renders markers with engine basic-shape stand-ins (arrow -> cone). To match Decal we
// need D3DService's REAL shape meshes. This RECON probe answers the questions that pick the
// capture method, WITHOUT dumping yet:
//   - Which draw call does D3DService use for a marker shape? DrawIndexedPrimitive/DrawPrimitive
//     (VB/IB-backed) vs the *UP variants (vertex data inline in the args -> trivial to read).
//   - The FVF: XYZRHW (0x4, pre-transformed => a 2D SCREEN-SPACE marker) vs XYZ (0x2, real 3D).
//   - Vertex/primitive counts (how big the mesh is).
//   - For VB-backed draws: the VB's Usage flags -- D3DUSAGE_WRITEONLY (0x8) means we CANNOT
//     Lock-read it back, so the dump must hook the VB's fill at creation or use the *UP path.
//
// DEVICE-FREE (critical): creating a throwaway D3D device retargets Decal's renderer onto it and
// crashes/blanks the client when the bridge is also injected (ADR 0008 B0(a); a throwaway-device
// version of this probe DID crash acclient). So grab the REAL device pointer from Decal's
// BeginScene hook -- resolved device-free via Inject.dll!BeginSceneO (the real d3d9!BeginScene) --
// then read its vtable for the shared d3d9 method-code addresses and Interceptor.attach them.
// Recon does read-only device calls (GetStreamSource/GetDesc); it never Locks a buffer.
'use strict';

const PSZ = Process.pointerSize;
const V_RELEASE = 2, V_GETTRANSFORM = 45, V_GETFVF = 90,
      V_DRAWPRIM = 81, V_DRAWIP = 82, V_DRAWPRIMUP = 83, V_DRAWIPUP = 84,
      V_GETSTREAMSOURCE = 101, V_GETINDICES = 105;
const VB_GETDESC = 13, IB_GETDESC = 13;

function vslot(obj, i) { return obj.readPointer().add(i * PSZ).readPointer(); }
function vfn(obj, idx, ret, args) { return new NativeFunction(vslot(obj, idx), ret, args, 'stdcall'); }

const _cm = {};
function callerMod(ret) {
  const k = ret.toString(); let v = _cm[k];
  if (v !== undefined) return v;
  const m = Process.findModuleByAddress(ret); v = m ? m.name : '??'; _cm[k] = v; return v;
}
function isMarkerCaller(mod) { return /^d3dservice\.dll$/i.test(mod) || /^d3dx9/i.test(mod); }

const seen = {};
const records = [];
let matched = 0, total = 0, installed = false;

function vbDesc(vb) {
  const d = Memory.alloc(24);
  if (vfn(vb, VB_GETDESC, 'int', ['pointer', 'pointer'])(vb, d) !== 0) return null;
  return { format: d.readU32(), usage: d.add(8).readU32(), pool: d.add(12).readU32(), size: d.add(16).readU32(), fvf: d.add(20).readU32() };
}
function ibDesc(ib) {
  const d = Memory.alloc(20);
  if (vfn(ib, IB_GETDESC, 'int', ['pointer', 'pointer'])(ib, d) !== 0) return null;
  return { format: d.readU32(), usage: d.add(8).readU32(), pool: d.add(12).readU32(), size: d.add(16).readU32() };
}

let GetFVF, GetStreamSource, GetIndices;

function record(variant, dev, ret, extra) {
  const mod = callerMod(ret);
  if (!isMarkerCaller(mod)) return;
  matched++;
  let fvf = 0; try { const p = Memory.alloc(4); if (GetFVF(dev, p) === 0) fvf = p.readU32(); } catch (e) {}
  let vb = null, ib = null;
  if (variant === 'DrawIndexedPrimitive' || variant === 'DrawPrimitive') {
    try {
      const ppVB = Memory.alloc(PSZ), pOff = Memory.alloc(4), pStr = Memory.alloc(4);
      if (GetStreamSource(dev, 0, ppVB, pOff, pStr) === 0) {
        const vbp = ppVB.readPointer();
        if (!vbp.isNull()) { vb = vbDesc(vbp); if (vb) { vb.stride = pStr.readU32(); vb.offset = pOff.readU32(); } vfn(vbp, V_RELEASE, 'uint', ['pointer'])(vbp); }
      }
    } catch (e) {}
    if (variant === 'DrawIndexedPrimitive') {
      try { const ppIB = Memory.alloc(PSZ); if (GetIndices(dev, ppIB) === 0) { const ibp = ppIB.readPointer(); if (!ibp.isNull()) { ib = ibDesc(ibp); vfn(ibp, V_RELEASE, 'uint', ['pointer'])(ibp); } } } catch (e) {}
    }
  }
  const key = variant + '|' + mod + '|' + fvf + '|' + JSON.stringify(extra) + '|' + (vb ? vb.usage + ',' + vb.size + ',' + vb.stride : 'up');
  if (seen[key]) return; seen[key] = true;
  const rec = { variant, caller: mod, fvf: '0x' + (fvf >>> 0).toString(16), extra, vb, ib };
  records.push(rec); send({ type: 'geom', rec });
}

function installDrawHooks(dev) {
  if (installed) return; installed = true;
  GetFVF = vfn(dev, V_GETFVF, 'int', ['pointer', 'pointer']);
  GetStreamSource = vfn(dev, V_GETSTREAMSOURCE, 'int', ['pointer', 'uint', 'pointer', 'pointer', 'pointer']);
  GetIndices = vfn(dev, V_GETINDICES, 'int', ['pointer', 'pointer']);
  // DrawIndexedPrimitive(this, PrimType, BaseVertexIndex, MinVertexIndex, NumVertices, StartIndex, PrimitiveCount)
  Interceptor.attach(vslot(dev, V_DRAWIP), { onEnter(a) { total++; record('DrawIndexedPrimitive', a[0], this.returnAddress,
    { prim: a[1].toInt32(), baseVtx: a[2].toInt32(), minVtx: a[3].toUInt32(), numVtx: a[4].toUInt32(), startIdx: a[5].toUInt32(), primCount: a[6].toUInt32() }); } });
  // DrawPrimitive(this, PrimType, StartVertex, PrimitiveCount)
  Interceptor.attach(vslot(dev, V_DRAWPRIM), { onEnter(a) { total++; record('DrawPrimitive', a[0], this.returnAddress,
    { prim: a[1].toInt32(), startVtx: a[2].toUInt32(), primCount: a[3].toUInt32() }); } });
  // DrawIndexedPrimitiveUP(this, PrimType, MinVertexIndex, NumVertices, PrimitiveCount, pIndexData, IndexDataFormat, pVertexStreamZeroData, VertexStreamZeroStride)
  Interceptor.attach(vslot(dev, V_DRAWIPUP), { onEnter(a) { total++; record('DrawIndexedPrimitiveUP', a[0], this.returnAddress,
    { prim: a[1].toInt32(), numVtx: a[3].toUInt32(), primCount: a[4].toUInt32(), idxFmt: a[6].toInt32(), stride: a[8].toUInt32() }); } });
  // DrawPrimitiveUP(this, PrimType, PrimitiveCount, pVertexStreamZeroData, VertexStreamZeroStride)
  Interceptor.attach(vslot(dev, V_DRAWPRIMUP), { onEnter(a) { total++; record('DrawPrimitiveUP', a[0], this.returnAddress,
    { prim: a[1].toInt32(), primCount: a[2].toUInt32(), stride: a[4].toUInt32() }); } });
  send({ type: 'ready', dev: dev.toString() });
}

function main() {
  const inj = Process.getModuleByName('Inject.dll');                    // Decal
  const beginSceneO = inj.getExportByName('BeginSceneO').readPointer(); // real d3d9!BeginScene
  send({ type: 'info', beginScene: beginSceneO.toString() });
  Interceptor.attach(beginSceneO, { onEnter(a) { if (!installed) { try { installDrawHooks(a[0]); } catch (e) { send({ type: 'fatal', msg: '' + e }); } } } });
  rpc.exports = { stats() { return { total, matched, records }; } };
}
try { main(); } catch (e) { send({ type: 'fatal', msg: '' + e }); }
