// motiontable_harvest.js -- read each live object's setup_id + motion_table_id by direct
// memory walk, so we can build the setup_id -> motion_table_id map the client DAT does NOT
// store (the server assigns each object's table at spawn). Pure reads; safe live.
//
// Chain (offsets from bridge/src/object_walk.cpp + re/chorizite/physics-objects.md):
//   CObjectMaint* @ module+0x442adc; object_table (HashBase) @ +132
//     HashBase: mask@+4, buckets@+12, size@+16;  node: next@+4, id@+8
//   node(CPhysicsObj): part_array@+16
//     CPartArray: motion_table_manager@+80, setup@+84
//       CSetup.m_DID @ +40  (== setup_id)
//       MotionTableManager: physics_obj@+0 (== node, validation), table(CMotionTable*)@+4
//         CMotionTable.m_DID @ +40 (same DBObj base as CSetup -- VERIFY via player == 0x09000001)
'use strict';
const m = Process.getModuleByName('acclient.exe');
const OBJMAINT_PP = m.base.add(0x442adc);
const OBJMAINT_TABLE = 132, HB_MASK = 4, HB_BUCKETS = 12, HB_SIZE = 16;
const N_NEXT = 4, N_ID = 8;
const P_PARTARRAY = 16, PA_MTABLEMGR = 80, PA_SETUP = 84;
const SETUP_DID = 40, MTM_PHYSOBJ = 0, MTM_TABLE = 4, MTABLE_DID = 40;

function u32(ptr) { try { return ptr.readU32(); } catch (e) { return 0; } }
function rp(ptr) { try { const p = ptr.readPointer(); return p.isNull() ? null : p; } catch (e) { return null; } }

// Resolve (setup_id, motion_table_id) for one object node. Returns {setup, mtable, valid}.
function readObj(node) {
  const pa = rp(node.add(P_PARTARRAY));
  if (!pa) return { setup: 0, mtable: 0, valid: false };
  const setupObj = rp(pa.add(PA_SETUP));
  const setup = setupObj ? u32(setupObj.add(SETUP_DID)) : 0;
  let mtable = 0, valid = false;
  const mtm = rp(pa.add(PA_MTABLEMGR));
  if (mtm) {
    const back = rp(mtm.add(MTM_PHYSOBJ));        // physics_obj back-pointer == node
    if (back && back.equals(node)) {
      valid = true;
      const table = rp(mtm.add(MTM_TABLE));
      if (table) mtable = u32(table.add(MTABLE_DID));
    }
  }
  return { setup: setup >>> 0, mtable: mtable >>> 0, valid: valid };
}

function walk() {
  const objMaint = rp(OBJMAINT_PP);
  if (!objMaint) return null;
  const hb = objMaint.add(OBJMAINT_TABLE);
  const size = u32(hb.add(HB_SIZE));
  if (size === 0 || size > 65536 || (size & (size - 1)) !== 0) return null;
  if (u32(hb.add(HB_MASK)) !== size - 1) return null;
  const buckets = rp(hb.add(HB_BUCKETS));
  if (!buckets) return null;

  const out = [];
  for (let i = 0; i < size; i++) {
    let node = rp(buckets.add(i * 4));
    let guard = 0;
    while (node && guard++ < 4000) {
      const id = u32(node.add(N_ID));
      const r = readObj(node);
      out.push({ id: id >>> 0, setup: r.setup, mtable: r.mtable });
      node = rp(node.add(N_NEXT));
    }
  }
  return out;
}

// For a node, scan the table object for dwords in the MotionTable DID range (0x09xxxxxx),
// reporting the byte offsets -- pinpoints CMotionTable.m_DID empirically (expect +40).
function scanTable(node) {
  const pa = rp(node.add(P_PARTARRAY));
  if (!pa) return null;
  const mtm = rp(pa.add(PA_MTABLEMGR));
  if (!mtm) return { note: 'no motion_table_manager' };
  const back = rp(mtm.add(MTM_PHYSOBJ));
  const table = rp(mtm.add(MTM_TABLE));
  if (!table) return { mtm: mtm.toString(), backOk: back ? back.equals(node) : false, table: null };
  const hits = [];
  for (let off = 0; off <= 128; off += 4) {
    const v = u32(table.add(off));
    if ((v >>> 24) === 0x09) hits.push({ off: off, val: '0x' + (v >>> 0).toString(16) });
  }
  return { mtm: mtm.toString(), backOk: back ? back.equals(node) : false,
           table: table.toString(), didAt40: '0x' + u32(table.add(40)).toString(16), hits: hits };
}

rpc.exports = {
  harvest: () => {
    const objs = walk();
    if (!objs) return { err: 'object table walk failed (in-world?)' };
    return { count: objs.length, objs: objs };
  },
  // Offset-validation probe: walk to find a player node, scan its table object.
  probe: () => {
    const objMaint = rp(OBJMAINT_PP);
    if (!objMaint) return { err: 'no objMaint' };
    const hb = objMaint.add(OBJMAINT_TABLE);
    const size = u32(hb.add(HB_SIZE));
    const buckets = rp(hb.add(HB_BUCKETS));
    if (!buckets || !size) return { err: 'no buckets' };
    const results = [];
    for (let i = 0; i < size && results.length < 3; i++) {
      let node = rp(buckets.add(i * 4));
      let guard = 0;
      while (node && guard++ < 4000 && results.length < 3) {
        const id = u32(node.add(N_ID)) >>> 0;
        if (id >= 0x50000000 && id < 0x60000000) {       // a player -> table should be 0x09000001
          results.push({ id: '0x' + id.toString(16), scan: scanTable(node) });
        }
        node = rp(node.add(N_NEXT));
      }
    }
    return { players: results };
  },
};
send({ type: 'ready' });
