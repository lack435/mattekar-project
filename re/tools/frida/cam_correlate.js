// cam_correlate.js -- read the camera (D3D9 VIEW) and the player (object table)
// at the SAME instant, to pin the camera's coordinate space relative to the
// player. Builds on cam_probe.js (view matrix) + ac_inspect.js (object walk).
//
// Usage: py re/tools/frida/ac_correlate.py   (client in-world; move/turn during)
'use strict';

const PSZ = Process.pointerSize;

// --- D3D vtable indices ---
const V_GETTRANSFORM = 45;
const D3DTS_VIEW = 2, D3DTS_PROJECTION = 3;

// --- object-table offsets (from ac_inspect.js / bridge-hot-path.md) ---
const OBJMAINT_TABLE = 132, HB_MASK = 4, HB_BUCKETS = 12, HB_TABLESIZE = 16;
const NODE_HASHNEXT = 4, NODE_ID = 8;
const PHYS_QUAT = 80, PHYS_ORIGIN = 132, PHYS_CELL = 76, PHYS_VELOCITY = 224, PHYS_WEENIE = 300;

function vfn(obj, idx, ret, args) {
  return new NativeFunction(obj.readPointer().add(idx * PSZ).readPointer(), ret, args, 'stdcall');
}
function readable(p, n) { try { return p.readByteArray(n || 4) !== null; } catch (e) { return false; } }

// ---- object table walk (trimmed from ac_inspect.js) ----
function walkTable(objMaint, limit) {
  limit = limit || 200000;
  const hb = objMaint.add(OBJMAINT_TABLE);
  if (!readable(hb.add(HB_TABLESIZE))) return null;
  const size = hb.add(HB_TABLESIZE).readU32() >>> 0;
  if (size === 0 || size > 65536 || (size & (size - 1)) !== 0) return null;
  if (!readable(hb.add(HB_MASK)) || (hb.add(HB_MASK).readU32() >>> 0) !== ((size - 1) >>> 0)) return null;
  const buckets = hb.add(HB_BUCKETS).readPointer();
  if (buckets.isNull() || !readable(buckets)) return null;
  const out = [];
  for (let i = 0; i < size; i++) {
    let node;
    try { node = buckets.add(i * PSZ).readPointer(); } catch (e) { return null; }
    let guard = 0;
    while (!node.isNull() && guard++ < 2000) {
      if (!readable(node.add(NODE_ID))) return null;
      out.push({ id: node.add(NODE_ID).readU32() >>> 0, node: node });
      if (out.length > limit) return out;
      try { node = node.add(NODE_HASHNEXT).readPointer(); } catch (e) { break; }
    }
  }
  return out;
}
function looksLikeGuids(objs) {
  if (objs.length < 4) return false;
  let good = 0;
  for (const o of objs) if (o.id >= 0x10000000 && o.id !== 0xffffffff) good++;
  return good >= objs.length * 0.6;
}
function findObjMaintGlobal() {
  const m = Process.getModuleByName('acclient.exe');
  let best = null;
  m.enumerateRanges('rw-').forEach((r) => {
    const end = r.size - PSZ;
    for (let off = 0; off <= end; off += PSZ) {
      let p;
      try { p = r.base.add(off).readPointer(); } catch (e) { continue; }
      if (p.isNull()) continue;
      let objs;
      try { objs = walkTable(p, 2000); } catch (e) { continue; }
      if (objs && objs.length >= 4 && looksLikeGuids(objs)) {
        if (!best || objs.length > best.count) best = { addr: r.base.add(off), count: objs.length };
      }
    }
  });
  return best ? best.addr : null;
}
function readPlayer(objMaint) {
  const objs = walkTable(objMaint, 200000);
  if (!objs) return null;
  for (const o of objs) {
    if (o.id >= 0x50000000 && o.id < 0x60000000) {
      const a = o.node;
      if (!readable(a.add(PHYS_WEENIE), 4)) return null;
      return {
        id: o.id,
        cell: a.add(PHYS_CELL).readU32() >>> 0,
        origin: { x: a.add(PHYS_ORIGIN).readFloat(), y: a.add(PHYS_ORIGIN + 4).readFloat(), z: a.add(PHYS_ORIGIN + 8).readFloat() },
        quat: { w: a.add(PHYS_QUAT).readFloat(), x: a.add(PHYS_QUAT + 4).readFloat(), y: a.add(PHYS_QUAT + 8).readFloat(), z: a.add(PHYS_QUAT + 12).readFloat() },
        vel: { x: a.add(PHYS_VELOCITY).readFloat(), y: a.add(PHYS_VELOCITY + 4).readFloat(), z: a.add(PHYS_VELOCITY + 8).readFloat() },
      };
    }
  }
  return null;
}

// ---- EndScene address ----
//
// NEVER hardcode a d3d9.dll RVA here -- resolve it at run time. That rule, the Decal
// guard that comes with it (ADR 0008 B0(a)), and the incident that taught us both now
// live in ONE place: _endscene.js, which the line below pulls in. It defines
// resolveEndScene(), getEndSceneAddr(), endSceneLooksSane() and endSceneRva().
//
// This probe used to carry its own resolver with a FALLBACK_ENDSCENE_RVA of 0x666d0.
// That address is now MID-function (Windows Update moved d3d9.dll), so the fallback is
// gone entirely: there is no guessed address to fall back to. The local copy also
// predated the Decal guard, so it created a throwaway device even when Decal was loaded
// -- which blanks Virindi's overlay. The shared resolver goes device-free under Decal.
//
// If a loader does not substitute this marker, the line stays a comment, resolveEndScene
// is undefined, and main()'s try/catch below reports a `pump` failure -- no hook
// installed, client alive. Never "fix" that by attaching to a guessed address.
// #include _endscene.js

const mat = Memory.alloc(64);
function readMat(GetTransform, dev, state) {
  if (GetTransform(dev, state, mat) !== 0) return null;
  const m = []; for (let i = 0; i < 16; i++) m.push(mat.add(i * 4).readFloat());
  return m;
}

let lastDump = 0;
let cachedGlobal = null;

function main() {
  let endScene = null;
  try {
    // Resolves (with the retry CreateDevice needs over RDP) and sanity-checks, or throws.
    endScene = resolveEndScene();
  } catch (e) {
    // No fallback RVA: attaching to a guessed address would correlate the player against
    // garbage read from the middle of some other d3d9 function. Install nothing.
    send({ type: 'pump', ok: false, error: String(e && e.message ? e.message : e) });
    return;
  }

  cachedGlobal = findObjMaintGlobal();
  send({ type: 'info', endScene: endScene.toString(), rva: endSceneRva(endScene),
         objMaintGlobal: cachedGlobal ? cachedGlobal.toString() : null });

  Interceptor.attach(endScene, {
    onEnter(args) {
      const now = Date.now();
      if (now - lastDump < 120) return;
      lastDump = now;
      const dev = args[0];
      try {
        const GetTransform = vfn(dev, V_GETTRANSFORM, 'int', ['pointer', 'uint', 'pointer']);
        const view = readMat(GetTransform, dev, D3DTS_VIEW);
        const proj = readMat(GetTransform, dev, D3DTS_PROJECTION);
        let player = null;
        if (cachedGlobal) { try { player = readPlayer(cachedGlobal.readPointer()); } catch (e) {} }
        send({ type: 'frame', view, proj, player });
      } catch (e) { send({ type: 'error', msg: '' + e }); }
    }
  });
}

try { main(); } catch (e) { send({ type: 'fatal', msg: '' + e }); }
