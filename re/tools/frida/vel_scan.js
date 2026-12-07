// vel_scan.js -- dump a swath of the player's CPhysicsObj floats each frame, to
// find which field holds horizontal walk velocity (m_velocityVector@224 reads 0
// while walking). Reuses the object-table walk from cam_correlate.js.
'use strict';
const PSZ = Process.pointerSize;
const OBJMAINT_TABLE = 132, HB_MASK = 4, HB_BUCKETS = 12, HB_TABLESIZE = 16, NODE_HASHNEXT = 4, NODE_ID = 8;
const SCAN_FROM = 160, SCAN_TO = 300;   // covers state@168/172, mvmt_mgr@196, vel@224, scale@276

function readable(p, n) { try { return p.readByteArray(n || 4) !== null; } catch (e) { return false; } }
function walkTable(objMaint) {
  const hb = objMaint.add(OBJMAINT_TABLE);
  if (!readable(hb.add(HB_TABLESIZE))) return null;
  const size = hb.add(HB_TABLESIZE).readU32() >>> 0;
  if (size === 0 || size > 65536 || (size & (size - 1)) !== 0) return null;
  if (!readable(hb.add(HB_MASK)) || (hb.add(HB_MASK).readU32() >>> 0) !== ((size - 1) >>> 0)) return null;
  const buckets = hb.add(HB_BUCKETS).readPointer();
  if (buckets.isNull() || !readable(buckets)) return null;
  const out = [];
  for (let i = 0; i < size; i++) {
    let node; try { node = buckets.add(i * PSZ).readPointer(); } catch (e) { return null; }
    let g = 0;
    while (!node.isNull() && g++ < 2000) {
      if (!readable(node.add(NODE_ID))) return null;   // fail-safe (parity with cam_correlate.js)
      out.push({ id: node.add(NODE_ID).readU32() >>> 0, node: node });
      try { node = node.add(NODE_HASHNEXT).readPointer(); } catch (e) { break; }
    }
  }
  return out;
}
function findGlobal() {
  const m = Process.getModuleByName('acclient.exe');
  let best = null;
  m.enumerateRanges('rw-').forEach((r) => {
    for (let off = 0; off <= r.size - PSZ; off += PSZ) {
      let p; try { p = r.base.add(off).readPointer(); } catch (e) { continue; }
      if (p.isNull()) continue;
      let objs; try { objs = walkTable(p); } catch (e) { continue; }
      if (objs && objs.length >= 4) {
        let good = 0; for (const o of objs) if (o.id >= 0x10000000 && o.id !== 0xffffffff) good++;
        if (good >= objs.length * 0.6 && (!best || objs.length > best.c)) best = { addr: r.base.add(off), c: objs.length };
      }
    }
  });
  return best ? best.addr : null;
}
function playerNode(objMaint) {
  const objs = walkTable(objMaint);
  if (!objs) return null;
  for (const o of objs) if (o.id >= 0x50000000 && o.id < 0x60000000) return o.node;
  return null;
}

// EndScene resolution -- the shared, Decal-safe resolver. Never hardcode a d3d9.dll RVA;
// see _endscene.js for the rule, the ADR 0008 B0(a) Decal guard this file never had, and
// the incident that taught us both. (This file used to hardcode 0x666d0; that RVA drifted
// and the per-frame sampler below silently never fired.)
//
// If a loader does not substitute this marker it stays a comment, resolveEndScene is
// undefined, and the try/catch below records the ReferenceError: no hook, honest error,
// live client.
// #include _endscene.js

const g = findGlobal();
send({ type: 'info', global: g ? g.toString() : null, from: SCAN_FROM, to: SCAN_TO });
let last = 0;
try {
  // Resolves (with the retry CreateDevice needs over RDP) and sanity-checks, or throws.
  const endscene = resolveEndScene();
  Interceptor.attach(endscene, {
    onEnter() {
      const now = Date.now();
      if (now - last < 100) return;
      last = now;
      try {
        const node = playerNode(g.readPointer());
        if (!node) return;
        const vals = [];
        for (let o = SCAN_FROM; o < SCAN_TO; o += 4) vals.push(node.add(o).readFloat());
        send({ type: 'row', vals: vals });
      } catch (e) {}
    }
  });
  send({ type: 'pump', ok: true, endScene: endscene.toString(), rva: endSceneRva(endscene) });
} catch (e) {
  // No fallback RVA on purpose: a guessed address is what broke this in the first place.
  // With no sampler installed the driver reports rows=0 -- and now says why.
  send({ type: 'pump', ok: false, error: String(e && e.message ? e.message : e) });
}
