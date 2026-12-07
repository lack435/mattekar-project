// Read the live acclient D3D9 depth configuration.
//
// Question this answers: retail draws adjacent EnvCells' shared wall quads
// twice (coplanar, opposite triangulations) and does NOT z-fight, while the UE
// mirror does. Static analysis shows CULLMODE_NONE set once and never
// changed, DEPTHTEST_LESSEQUAL with writes, and depth bias pinned at 0 --
// so the tie must be collapsed by the depth buffer's own quantization.
// RenderDeviceD3D_SelectBufferFormats was not recovered statically, so the
// actual D3DFORMAT has to come from the live device.
//
// Read-only: queries the device, releases everything it acquires, mutates nothing.
'use strict';

const PSZ = Process.pointerSize;

// IDirect3DDevice9 vtable slots
const DEV_GETSWAPCHAIN = 14;
const DEV_GETDEPTHSTENCILSURFACE = 40;
const DEV_GETTRANSFORM = 45;
const DEV_GETVIEWPORT = 48;
const DEV_GETRENDERSTATE = 58;
// IDirect3DSwapChain9
const SC_GETPRESENTPARAMETERS = 9;
// IDirect3DSurface9 / IUnknown
const S_RELEASE = 2;
const S_GETDESC = 12;

const D3DTS_PROJECTION = 3;

const FORMATS = {
  70: 'D3DFMT_D16_LOCKABLE', 71: 'D3DFMT_D32', 73: 'D3DFMT_D15S1',
  75: 'D3DFMT_D24S8', 77: 'D3DFMT_D24X8', 79: 'D3DFMT_D24X4S4',
  80: 'D3DFMT_D16', 82: 'D3DFMT_D32F_LOCKABLE', 83: 'D3DFMT_D24FS8',
};
const CULL = {1: 'D3DCULL_NONE', 2: 'D3DCULL_CW', 3: 'D3DCULL_CCW'};
const CMP = {1: 'NEVER', 2: 'LESS', 3: 'EQUAL', 4: 'LESSEQUAL',
             5: 'GREATER', 6: 'NOTEQUAL', 7: 'GREATEREQUAL', 8: 'ALWAYS'};

function vslot(obj, index) { return obj.readPointer().add(index * PSZ).readPointer(); }
function vfn(obj, index, ret, args) {
  return new NativeFunction(vslot(obj, index), ret, args, 'stdcall');
}
function release(p) {
  if (p && !p.isNull()) vfn(p, S_RELEASE, 'uint', ['pointer'])(p);
}

function depthStencil(device, out) {
  const pp = Memory.alloc(PSZ);
  const hr = vfn(device, DEV_GETDEPTHSTENCILSURFACE, 'int',
    ['pointer', 'pointer'])(device, pp);
  if (hr !== 0) { out.depthStencilError = 'GetDepthStencilSurface hr=0x' + (hr >>> 0).toString(16); return; }
  const surface = pp.readPointer();
  try {
    const desc = Memory.alloc(32);
    if (vfn(surface, S_GETDESC, 'int', ['pointer', 'pointer'])(surface, desc) !== 0) {
      out.depthStencilError = 'GetDesc failed'; return;
    }
    const fmt = desc.readU32();
    out.depthStencil = {
      format: fmt, formatName: FORMATS[fmt] || ('unknown(' + fmt + ')'),
      multiSampleType: desc.add(16).readU32(),
      width: desc.add(24).readU32(), height: desc.add(28).readU32(),
    };
  } finally { release(surface); }
}

function presentParams(device, out) {
  const pp = Memory.alloc(PSZ);
  if (vfn(device, DEV_GETSWAPCHAIN, 'int',
      ['pointer', 'uint', 'pointer'])(device, 0, pp) !== 0) {
    out.presentError = 'GetSwapChain failed'; return;
  }
  const sc = pp.readPointer();
  try {
    const d = Memory.alloc(56);
    if (vfn(sc, SC_GETPRESENTPARAMETERS, 'int', ['pointer', 'pointer'])(sc, d) !== 0) {
      out.presentError = 'GetPresentParameters failed'; return;
    }
    const auto = d.add(40).readU32();
    out.present = {
      backBufferWidth: d.readU32(), backBufferHeight: d.add(4).readU32(),
      enableAutoDepthStencil: d.add(36).readU32(),
      autoDepthStencilFormat: auto,
      autoDepthStencilFormatName: FORMATS[auto] || ('unknown(' + auto + ')'),
      windowed: d.add(32).readU32(),
    };
  } finally { release(sc); }
}

function depthStates(device, out) {
  const get = vfn(device, DEV_GETRENDERSTATE, 'int', ['pointer', 'uint', 'pointer']);
  const v = Memory.alloc(4);
  function rs(state) { return get(device, state, v) === 0 ? v.readU32() : null; }
  const cull = rs(22), zfunc = rs(23);
  out.renderStates = {
    ZENABLE: rs(7), ZWRITEENABLE: rs(14),
    ZFUNC: zfunc, ZFUNC_name: CMP[zfunc] || zfunc,
    CULLMODE: cull, CULLMODE_name: CULL[cull] || cull,
    DEPTHBIAS_raw: rs(195), SLOPESCALEDEPTHBIAS_raw: rs(175),
  };
}

function viewportAndProjection(device, out) {
  const vp = Memory.alloc(24);
  if (vfn(device, DEV_GETVIEWPORT, 'int', ['pointer', 'pointer'])(device, vp) === 0) {
    out.viewport = {
      x: vp.readU32(), y: vp.add(4).readU32(),
      width: vp.add(8).readU32(), height: vp.add(12).readU32(),
      minZ: vp.add(16).readFloat(), maxZ: vp.add(20).readFloat(),
    };
  }
  const m = Memory.alloc(64);
  if (vfn(device, DEV_GETTRANSFORM, 'int',
      ['pointer', 'uint', 'pointer'])(device, D3DTS_PROJECTION, m) === 0) {
    const f = [];
    for (let i = 0; i < 16; i++) f.push(m.add(i * 4).readFloat());
    out.projection = f;
    // Standard D3D perspective: m22 = zf/(zf-zn), m32 = -zn*zf/(zf-zn)
    const m22 = f[10], m32 = f[14];
    if (m22 !== 0 && m22 !== 1) {
      const zn = -m32 / m22;
      out.derivedNearFar = {near: zn, far: (m22 * zn) / (m22 - 1)};
    }
  }
}

// #include _endscene.js

let done = false;
try {
  const addr = resolveEndScene();
  Interceptor.attach(addr, {
    onEnter(args) {
      if (done) return;
      done = true;
      const out = {type: 'depth_probe', endSceneRva: endSceneRva(addr)};
      const device = args[0];
      for (const step of [depthStencil, presentParams, depthStates, viewportAndProjection]) {
        try { step(device, out); }
        catch (e) { out[step.name + 'Error'] = String(e); }
      }
      send(out);
    }
  });
  send({type: 'armed', ok: true, endScene: addr.toString(), rva: endSceneRva(addr)});
} catch (e) {
  send({type: 'armed', ok: false, error: String(e && e.message ? e.message : e)});
}
