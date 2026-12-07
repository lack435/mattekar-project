// decal_composite_probe.js -- how does Virindi composite its overlay? (ADR 0008 B0(c)/B1)
//
// Now that the bridge + Decal co-render, characterize Virindi's overlay draw so we
// know WHAT to capture for B1: does it render views to its own offscreen textures
// then blit to the backbuffer, and what call does the blit (StretchRect vs textured
// DrawPrimitive)? That tells us where to intercept.
//
// DEVICE-FREE (critical): creating a throwaway D3D device retargets Decal's renderer
// and blanks the very overlay we're studying (the co-render bug). So instead of a
// throwaway device we grab the REAL device pointer from Decal's BeginScene hook --
// resolved device-free via `Inject.dll!BeginSceneO` (the real d3d9!BeginScene, which
// the bridge does NOT hook) -- then read its vtable for the draw/RT method code
// addresses (shared d3d9 code, identical across devices) and Interceptor.attach them.
'use strict';

const PSZ = Process.pointerSize;
// IDirect3DDevice9 vtable slots.
const V_STRETCHRECT = 34, V_SETRT = 37, V_GETRT = 38, V_GETBACKBUFFER = 18,
      V_DRAWPRIM = 81, V_DRAWIP = 82, V_SETTEXTURE = 65, V_CREATETEX = 23;

function modOf(p) {
  try { const m = Process.findModuleByAddress(p); return m ? m.name : ('?@' + p); }
  catch (e) { return '??'; }
}
const _cm = {};
function caller(ret) { const k = ret.toString(); let v = _cm[k]; if (v === undefined) { v = modOf(ret); _cm[k] = v; } return v; }
function vslot(dev, i) { return dev.readPointer().add(i * PSZ).readPointer(); }

const srt = {}, draws = {}, stretch = {}, settex = {};
function bump(o, k) { o[k] = (o[k] || 0) + 1; }
let bb = null, installed = false, frames = 0;

function installDrawHooks(dev) {
  const GetBackBuffer = new NativeFunction(vslot(dev, V_GETBACKBUFFER), 'int',
    ['pointer', 'uint', 'uint', 'uint', 'pointer'], 'stdcall');
  const ppSurf = Memory.alloc(PSZ);
  try { if (GetBackBuffer(dev, 0, 0, 0, ppSurf) === 0) { bb = ppSurf.readPointer(); new NativeFunction(vslot(bb, 2), 'uint', ['pointer'], 'stdcall')(bb); } } catch (e) {}

  Interceptor.attach(vslot(dev, V_SETRT), {   // SetRenderTarget(this, idx, pSurface)
    onEnter(args) {
      const tgt = args[2];
      const isBB = (bb && !bb.isNull() && !tgt.isNull() && tgt.equals(bb));
      bump(srt, caller(this.returnAddress) + ' -> ' + (isBB ? 'BACKBUFFER' : (tgt.isNull() ? 'null' : 'offscreen')));
    }
  });
  // IDirect3DSurface9::GetDesc is vtbl[12]; D3DSURFACE_DESC = Format,Type,Usage,Pool,
  // MSType,MSQual,Width,Height (8 uints). Read a surface's desc once for measurement.
  const descBuf = Memory.alloc(32);
  function surfDesc(surf) {
    try { const gd = new NativeFunction(vslot(surf, 12), 'int', ['pointer', 'pointer'], 'stdcall');
      if (gd(surf, descBuf) !== 0) return null;
      return { fmt: descBuf.readU32(), pool: descBuf.add(12).readU32(), w: descBuf.add(24).readU32(), h: descBuf.add(28).readU32() };
    } catch (e) { return null; }
  }
  function rect(p) { try { return p.isNull() ? null : [p.readS32(), p.add(4).readS32(), p.add(8).readS32(), p.add(12).readS32()]; } catch (e) { return 'err'; } }
  let descShown = 0;
  Interceptor.attach(vslot(dev, V_STRETCHRECT), { // StretchRect(this,src,srcR,dst,dstR,filter)
    onEnter(args) {
      const toBB = bb && args[3].equals(bb);
      bump(stretch, caller(this.returnAddress) + ' (dst ' + (toBB ? 'BACKBUFFER' : 'other') + ')');
      if (toBB && descShown < 3) {   // measure the overlay->backbuffer composite source
        descShown++;
        send({ type: 'composite', caller: caller(this.returnAddress),
               src: surfDesc(args[1]), srcRect: rect(args[2]), dstRect: rect(args[4]) });
      }
    }
  });
  // IDirect3DTexture9::GetLevelDesc is vtbl[17] (same D3DSURFACE_DESC layout).
  let texShown = 0;
  Interceptor.attach(vslot(dev, V_SETTEXTURE), { // SetTexture(this, stage, pTexture)
    onEnter(args) {
      const c = caller(this.returnAddress);
      bump(settex, c);
      // Capture the texture the d3dx sprite pass binds (the candidate overlay texture).
      if (c === 'd3dx9_30.dll' && texShown < 3 && !args[2].isNull()) {
        texShown++;
        try {
          const gld = new NativeFunction(vslot(args[2], 17), 'int', ['pointer', 'uint', 'pointer'], 'stdcall');
          if (gld(args[2], 0, descBuf) === 0)
            send({ type: 'spritetex', tex: args[2].toString(),
                   fmt: descBuf.readU32(), pool: descBuf.add(12).readU32(),
                   w: descBuf.add(24).readU32(), h: descBuf.add(28).readU32() });
        } catch (e) { send({ type: 'error', msg: 'spritetex ' + e }); }
      }
    }
  });
  const drawCb = { onEnter(args) { bump(draws, caller(this.returnAddress)); } };
  Interceptor.attach(vslot(dev, V_DRAWPRIM), drawCb);
  Interceptor.attach(vslot(dev, V_DRAWIP), drawCb);
  installed = true;
  send({ type: 'installed', dev: dev.toString(), backbuffer: bb ? bb.toString() : null });
}

function main() {
  const inj = Process.getModuleByName('Inject.dll');           // Decal
  const beginSceneO = inj.getExportByName('BeginSceneO').readPointer(); // real d3d9!BeginScene
  send({ type: 'info', beginScene: beginSceneO.toString(), mod: modOf(beginSceneO) });

  // Grab the real device from the first BeginScene, install draw hooks once.
  Interceptor.attach(beginSceneO, {
    onEnter(args) { frames++; if (!installed) { try { installDrawHooks(args[0]); } catch (e) { send({ type: 'error', msg: '' + e }); } } }
  });

  rpc.exports = { dump() { return { frames, srt, stretch, settex, draws }; } };
}
try { main(); } catch (e) { send({ type: 'fatal', msg: '' + e }); }
