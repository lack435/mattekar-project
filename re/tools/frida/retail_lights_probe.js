// Read-only: how the client's world draws are really lit. Groups EVERY draw by its lighting state
// (LIGHTING, FVF, vertex shader, material sources, stage 0 colour op, material emissive, enabled lights)
// and reports each group's draw and primitive counts, largest first, so the room shell can be told
// apart from small props. Entry listeners and Get* device calls only.
'use strict';
// #include _endscene.js
const PSZ = Process.pointerSize;
function vslot(o, i) { return o.readPointer().add(i * PSZ).readPointer(); }
function vfn(o, i, ret, args) { return new NativeFunction(vslot(o, i), ret, args, 'stdcall'); }
const D_GETMATERIAL = 50, D_GETLIGHT = 52, D_GETLIGHTENABLE = 54, D_GETRS = 58, D_GETTSS = 66;
const D_DRAWP = 81, D_DRAWIP = 82, D_DRAWPUP = 83, D_DRAWIPUP = 84, D_GETFVF = 90, D_GETVS = 93;
const RS = { lighting: 137, ambient: 139, colorvertex: 141, diffuseSrc: 145, ambientSrc: 147, emissiveSrc: 148 };
const TSS_COLOROP = 1;
const r3 = (x) => Math.round(x * 1e3) / 1e3;
const groups = {};
let draws = 0, installed = false;

function u32(fn) { const out = Memory.alloc(4); fn(out); return out.readU32(); }

function lightsKey(dev) {
  const flag = Memory.alloc(4), buf = Memory.alloc(0x68), list = [];
  const getEnable = vfn(dev, D_GETLIGHTENABLE, 'int', ['pointer', 'uint', 'pointer']);
  const getLight = vfn(dev, D_GETLIGHT, 'int', ['pointer', 'uint', 'pointer']);
  for (let i = 0; i < 16; i++) {
    if (getEnable(dev, i, flag) !== 0 || !flag.readU32()) continue;
    if (getLight(dev, i, buf) !== 0) continue;
    const f = (o) => r3(buf.add(o).readFloat());
    list.push([buf.readU32(), f(4), f(8), f(12), f(0x4C), f(0x54), f(0x58), f(0x5C), f(0x34), f(0x38), f(0x3C)]);
  }
  return list;
}

function sample(dev, prims, kind) {
  draws++;
  const getRs = vfn(dev, D_GETRS, 'int', ['pointer', 'uint', 'pointer']);
  const getTss = vfn(dev, D_GETTSS, 'int', ['pointer', 'uint', 'uint', 'pointer']);
  const getFvf = vfn(dev, D_GETFVF, 'int', ['pointer', 'pointer']);
  const getVs = vfn(dev, D_GETVS, 'int', ['pointer', 'pointer']);
  const mat = Memory.alloc(0x44);
  vfn(dev, D_GETMATERIAL, 'int', ['pointer', 'pointer'])(dev, mat);
  const m = (o) => r3(mat.add(o).readFloat());
  const vsOut = Memory.alloc(PSZ);
  getVs(dev, vsOut);
  const state = {
    kind,
    lighting: u32((o) => getRs(dev, RS.lighting, o)),
    ambient: u32((o) => getRs(dev, RS.ambient, o)).toString(16),
    colorvertex: u32((o) => getRs(dev, RS.colorvertex, o)),
    diffuseSrc: u32((o) => getRs(dev, RS.diffuseSrc, o)),
    ambientSrc: u32((o) => getRs(dev, RS.ambientSrc, o)),
    emissiveSrc: u32((o) => getRs(dev, RS.emissiveSrc, o)),
    colorop0: u32((o) => getTss(dev, 0, TSS_COLOROP, o)),
    fvf: u32((o) => getFvf(dev, o)).toString(16),
    vs: !vsOut.readPointer().isNull(),
    matD: [m(0), m(4), m(8)], matE: [m(48), m(52), m(56)],
    lights: lightsKey(dev),
  };
  const key = JSON.stringify(state);
  if (!groups[key]) groups[key] = { state, draws: 0, prims: 0 };
  groups[key].draws++;
  groups[key].prims += prims;
}

function report() {
  const all = Object.values(groups).sort((a, b) => b.prims - a.prims);
  // Totals by the part of the state that says how a surface is lit, then the heaviest groups in full.
  const byMode = {};
  for (const g of all) {
    const s = g.state;
    const k = `kind=${s.kind} lighting=${s.lighting} fvf=${s.fvf} vs=${s.vs} diffuseSrc=${s.diffuseSrc} colorvertex=${s.colorvertex} colorop0=${s.colorop0} lights=${s.lights.length}`;
    if (!byMode[k]) byMode[k] = { draws: 0, prims: 0 };
    byMode[k].draws += g.draws;
    byMode[k].prims += g.prims;
  }
  send({ type: 'modes', draws, groups: all.length, byMode });
  send({ type: 'heaviest', top: all.slice(0, 14) });
}

try {
  const addr = resolveEndScene();
  Interceptor.attach(addr, {
    onEnter(a) {
      if (installed) return;
      installed = true;
      const dev = a[0];
      const hook = (kind, primArg) => ({
        onEnter(args) {
          try { sample(args[0], args[primArg].toUInt32(), kind); } catch (e) { send({ type: 'err', e: String(e) }); }
        },
      });
      // Args: this, type, ... The primitive count is the last counted argument of each draw call.
      Interceptor.attach(vslot(dev, D_DRAWIP), hook('DIP', 6));
      Interceptor.attach(vslot(dev, D_DRAWP), hook('DP', 3));
      Interceptor.attach(vslot(dev, D_DRAWIPUP), hook('DIPUP', 4));
      Interceptor.attach(vslot(dev, D_DRAWPUP), hook('DPUP', 2));
      send({ type: 'installed' });
    },
  });
  send({ type: 'ready', endScene: addr.toString() });
} catch (e) {
  send({ type: 'failed', e: String(e && e.message ? e.message : e) });
}
setTimeout(report, 3000);
