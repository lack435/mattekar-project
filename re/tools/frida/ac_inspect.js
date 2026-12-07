// ac_inspect.js -- Frida harness to FIND and VERIFY the AC client singletons.
//
// Two jobs:
//   1) FIND: scan the client's writable module memory for the global pointer to
//      CObjectMaint (and CPlayerSystem) without symbols, by testing whether a
//      candidate pointer's +132 walks as a valid intrusive object hash.
//   2) VERIFY: given a base address, walk the table / read a CPhysicsObj using
//      the offsets in re/offsets/bridge-hot-path.md, to confirm they hold on the
//      live 2015 build.
//
// Usage (client must be running and a character in-world):
//   frida -p <pid> -l ac_inspect.js                   # then call rpc from REPL
//   (<pid>: `python ac_frida_target.py`, this checkout's client -- never -n by name)
//   python ac_drive.py                                # scripted driver
//
// All offsets below mirror re/offsets/bridge-hot-path.md. If the dynamic results
// disagree, the offsets (or the singleton) are wrong -- that's the point.

'use strict';

const MODULE = 'acclient.exe';
const PSZ = Process.pointerSize; // 4 (32-bit client)

// ---- offsets (from the 2013 PDB; verified against the 2015 build) ----
const OBJMAINT_TABLE      = 132; // CObjectMaint.object_table (LongHash @+0 == HashBase)
const HASHBASE_MASK       = 4;   // HashBase.table_mask (== table_size-1)
const HASHBASE_BUCKETS    = 12;  // HashBase.buckets (T**)
const HASHBASE_TABLESIZE  = 16;  // HashBase.table_size
const NODE_HASHNEXT       = 4;   // HashBaseData.hash_next
const NODE_ID             = 8;   // HashBaseData.id  (== CPhysicsObj+8)
const PHYS_CELL           = 76;  // CPhysicsObj cell id   (m_position.objcell_id)
const PHYS_QUAT           = 80;  // CPhysicsObj quaternion w,x,y,z
const PHYS_ORIGIN         = 132; // CPhysicsObj origin x,y,z
const PHYS_SCALE          = 276; // CPhysicsObj m_scale
const PHYS_WEENIE         = 300; // CPhysicsObj weenie_obj*
const PLAYERSYS_PLAYERID  = 488; // CPlayerSystem.playerID

// True only if all `n` bytes at p are mapped (readByteArray faults if any byte
// in the span is unmapped -- a single-byte check would miss page-straddle faults).
function readable(p, n) {
  try { return p.readByteArray(n || 4) !== null; } catch (e) { return false; }
}

// Walk an intrusive LongHash<CPhysicsObj> living at objMaint+OBJMAINT_TABLE.
// Returns array of {id, node} or null if it doesn't look like a valid table.
function walkTable(objMaint, limit) {
  limit = limit || 200000;
  const hb = objMaint.add(OBJMAINT_TABLE);
  if (!readable(hb.add(HASHBASE_TABLESIZE))) return null;
  const table_size = hb.add(HASHBASE_TABLESIZE).readU32() >>> 0;
  // Strong, cheap discriminators: a real AC bucket count is a modest power of
  // two, and table_mask is exactly table_size-1. Random data almost never
  // satisfies both, so false candidates are rejected before any chain walk.
  if (table_size === 0 || table_size > 65536) return null;
  if ((table_size & (table_size - 1)) !== 0) return null;        // power of two
  if (!readable(hb.add(HASHBASE_MASK))) return null;
  if ((hb.add(HASHBASE_MASK).readU32() >>> 0) !== (table_size - 1) >>> 0) return null;
  const buckets = hb.add(HASHBASE_BUCKETS).readPointer();
  if (buckets.isNull() || !readable(buckets)) return null;
  const out = [];
  for (let i = 0; i < table_size; i++) {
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

// Heuristic: do these ids look like AC object GUIDs? (most are >= 0x10000000)
function looksLikeGuids(objs) {
  if (objs.length < 4) return false;
  let good = 0;
  for (const o of objs) if (o.id >= 0x10000000 && o.id !== 0xffffffff) good++;
  return good >= objs.length * 0.6;
}

// FIND CObjectMaint: scan writable module memory for a pointer whose +132 walks
// as a valid, GUID-populated object table. Returns candidate descriptors.
function findObjectMaint() {
  const m = Process.getModuleByName(MODULE);
  const hits = [];
  m.enumerateRanges('rw-').forEach((r) => {
    const end = r.size - PSZ;
    for (let off = 0; off <= end; off += PSZ) {
      let p;
      try { p = r.base.add(off).readPointer(); } catch (e) { continue; }
      if (p.isNull()) continue;
      let objs;
      try { objs = walkTable(p, 2000); } catch (e) { continue; }
      if (objs && objs.length >= 4 && looksLikeGuids(objs)) {
        hits.push({
          global_rva: r.base.add(off).sub(m.base).toString(),
          global_addr: r.base.add(off).toString(),
          objmaint: p.toString(),
          count: objs.length,
        });
      }
    }
  });
  return hits;
}

// Read a CPhysicsObj's transform using the verified offsets. Returns null if any
// field is unmapped (the live object was freed/torn mid-read). Phase 2's writer
// models its per-object read on this -- fail safe, don't publish garbage.
function readPhys(addrStr) {
  const a = ptr(addrStr);
  if (!readable(a.add(PHYS_WEENIE), 4)) return null; // highest field touched
  try {
    return {
      id:    a.add(NODE_ID).readU32() >>> 0,
      cell:  a.add(PHYS_CELL).readU32() >>> 0,
      origin: { x: a.add(PHYS_ORIGIN).readFloat(),
                y: a.add(PHYS_ORIGIN + 4).readFloat(),
                z: a.add(PHYS_ORIGIN + 8).readFloat() },
      quat:  { w: a.add(PHYS_QUAT).readFloat(), x: a.add(PHYS_QUAT + 4).readFloat(),
               y: a.add(PHYS_QUAT + 8).readFloat(), z: a.add(PHYS_QUAT + 12).readFloat() },
      scale: a.add(PHYS_SCALE).readFloat(),
      weenie: a.add(PHYS_WEENIE).readPointer().toString(),
    };
  } catch (e) { return null; }
}

// Dump a sample of the table found at a given CObjectMaint*. Walks the full table
// for an accurate total, then reads up to n objects.
function sample(objMaintStr, n) {
  n = n || 10;
  const objs = walkTable(ptr(objMaintStr), 200000);
  if (!objs) return { error: 'not a valid table' };
  const out = [];
  for (const o of objs.slice(0, n)) {
    const r = readPhys(o.node.toString());
    if (r) out.push(r);
  }
  return { total: objs.length, sample: out };
}

// Read a specific object's transform by GUID, walking the table at objMaintStr.
// Returns the readPhys() result for the node whose id matches, or null.
function readById(objMaintStr, id) {
  const want = id >>> 0;
  const objs = walkTable(ptr(objMaintStr), 200000);
  if (!objs) return null;
  for (const o of objs) if (o.id === want) return readPhys(o.node.toString());
  return null;
}

// Return the live CPhysicsObj* (table node address) for a GUID, as a string.
function nodeAddr(objMaintStr, id) {
  const want = id >>> 0;
  const objs = walkTable(ptr(objMaintStr), 200000);
  if (!objs) return null;
  for (const o of objs) if (o.id === want) return o.node.toString();
  return null;
}

// FIND CPlayerSystem: scan for a pointer to a struct whose +488 == a known
// player object id (pass the id you believe is the local player).
function findPlayerSystem(playerId) {
  const target = playerId >>> 0;
  const m = Process.getModuleByName(MODULE);
  const hits = [];
  m.enumerateRanges('rw-').forEach((r) => {
    const end = r.size - PSZ;
    for (let off = 0; off <= end; off += PSZ) {
      let p;
      try { p = r.base.add(off).readPointer(); } catch (e) { continue; }
      if (p.isNull() || !readable(p.add(PLAYERSYS_PLAYERID))) continue;
      let id;
      try { id = p.add(PLAYERSYS_PLAYERID).readU32() >>> 0; } catch (e) { continue; }
      if (id === target) {
        hits.push({ global_rva: r.base.add(off).sub(m.base).toString(),
                    playersys: p.toString() });
      }
    }
  });
  return hits;
}

// CameraManager offsets (from struct-layouts.md).
const CAM_PIVOT_ID  = 16;  // pivot_object_id
const CAM_TARGET_ID = 36;  // target_object_id
const CAM_STIFFNESS = 88;  // m_rCameraStiffness (float, sane range)
const CAM_ENABLED   = 184; // m_bEnabled (0/1)

// FIND CameraManager: the camera pivots on / targets the player, so scan for a
// struct whose pivot_object_id@16 or target_object_id@36 == the player id, with
// a plausible stiffness float and 0/1 enabled flag to cut false positives.
function findCameraManager(playerId) {
  const target = playerId >>> 0;
  const m = Process.getModuleByName(MODULE);
  const hits = [];
  m.enumerateRanges('rw-').forEach((r) => {
    const end = r.size - PSZ;
    for (let off = 0; off <= end; off += PSZ) {
      let p;
      try { p = r.base.add(off).readPointer(); } catch (e) { continue; }
      if (p.isNull() || !readable(p.add(CAM_ENABLED))) continue;
      try {
        const pivot = p.add(CAM_PIVOT_ID).readU32() >>> 0;
        const tgt = p.add(CAM_TARGET_ID).readU32() >>> 0;
        if (pivot !== target && tgt !== target) continue;
        const stiff = p.add(CAM_STIFFNESS).readFloat();
        const enabled = p.add(CAM_ENABLED).readU8();
        if (enabled > 1 || !(stiff >= 0 && stiff < 10000)) continue;
        hits.push({ global_rva: r.base.add(off).sub(m.base).toString(),
                    camera: p.toString(), pivot: pivot, target: tgt,
                    stiffness: stiff, enabled: enabled });
      } catch (e) { continue; }
    }
  });
  return hits;
}

// Robust in-world check for the autonomous launcher. Walks the object table by
// RAW ids only (no readPhys, so a transient per-object read fault can't drop the
// player) and returns whether a player-range GUID (0x5xxxxxxx) is present.
// Caches the CObjectMaint global address so repeated polls don't full-rescan.
let _cachedGlobal = null;
function playerPresent() {
  // Fast path: re-read the cached global pointer and walk it.
  if (_cachedGlobal !== null) {
    try {
      const objs = walkTable(_cachedGlobal.readPointer(), 200000);
      if (objs) return summarize(objs);
    } catch (e) { /* fall through to rescan */ }
    _cachedGlobal = null;
  }
  const hits = findObjectMaint();
  if (!hits.length) return { inWorld: false, count: 0 };
  let best = hits[0];
  for (const h of hits) if (h.count > best.count) best = h;
  _cachedGlobal = ptr(best.global_addr);
  const objs = walkTable(ptr(best.objmaint), 200000);
  return objs ? summarize(objs, best.global_rva) : { inWorld: false, count: 0 };
}
function summarize(objs, rva) {
  let player = 0;
  for (const o of objs) if (o.id >= 0x50000000 && o.id < 0x60000000) { player = o.id; break; }
  return { inWorld: player !== 0, player: player >>> 0, count: objs.length, rva: rva || null };
}

rpc.exports = {
  base: () => Process.getModuleByName(MODULE).base.toString(),
  findObjectMaint: findObjectMaint,
  findPlayerSystem: findPlayerSystem,
  findCameraManager: findCameraManager,
  playerPresent: playerPresent,
  sample: sample,
  readPhys: readPhys,
  readById: readById,
  nodeAddr: nodeAddr,
};

console.log('[ac_inspect] loaded; ' + MODULE + ' base = ' +
            Process.getModuleByName(MODULE).base);
