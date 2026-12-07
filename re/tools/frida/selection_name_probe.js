// selection_name_probe.js -- verify the ONE unverified leaf the ADR 0013 P1
// selection channel needs: ACCWeenieObject::GetObjectName (instance, RVA 0x18F510,
// thiscall char*(NameType, int)) resolves a selected world object's display name.
//
// Everything else the selection/UI channels need is already P0-verified (#267):
// the selected-iid global 0x471E54, Handle_Combat__QueryHealthResponse 0x16B2A0,
// the combat notification leaves, and SetAppraiseInfo. This probe closes the gap.
//
// Two views:
//   * PASSIVE hook on GetObjectName -- capture what the CLIENT itself passes
//     (this weenie iid @ this+8, NameType arg, int arg, returned char*). The most
//     authoritative source for the arg values the bridge should use.
//   * ACTIVE rpc.exports.nameOf(iid) -- resolve the weenie via CObjectMaint's
//     weenie table (the exact traversal object_walk_inventory.cpp::WeenieLookup uses) and
//     call GetObjectName with candidate (NameType,int) pairs, proving the bridge
//     can drive it read-only from a resolved weenie.
'use strict';

const m = Process.getModuleByName('acclient.exe');
const BASE = m.base;

const GET_OBJECT_NAME = 0x18F510;   // instance thiscall char*(NameType, int)
const G_SELECTED = 0x471E54;        // selected-object iid global (P0-verified)
const COBJECTMAINT = 0x442ADC;      // global CObjectMaint*
const OBJMAINT_WEENIE_TABLE = 180;  // LongHash<CWeenieObject>
const WT_MASK = 4, WT_SHIFT = 8, WT_BUCKETS = 12;
const N_NEXT = 4, N_ID = 8;

function rd(p) { try { return BASE.add(p).readU32(); } catch (e) { return 0; } }
function u32(p) { try { return ptr(p).readU32(); } catch (e) { return 0; } }

// Resolve a weenie node for `iid` in CObjectMaint's weenie_object_table.
function weenieOf(iid) {
  const objMaint = rd(COBJECTMAINT);
  if (!objMaint) return 0;
  const t = objMaint + OBJMAINT_WEENIE_TABLE;
  const mask = u32(t + WT_MASK);
  const shift = u32(t + WT_SHIFT) & 31;
  const buckets = u32(t + WT_BUCKETS);
  if (!buckets || mask === 0 || mask >= 65536 || ((mask + 1) & mask) !== 0) return 0;
  const b = (((iid >>> shift) ^ iid) & mask) >>> 0;
  let node = u32(buckets + b * 4);
  let guard = 0;
  while (node && guard++ < 2000) {
    if (u32(node + N_ID) === (iid >>> 0)) return node;
    node = u32(node + N_NEXT);
  }
  return 0;
}

const getObjectName = new NativeFunction(
  BASE.add(GET_OBJECT_NAME), 'pointer', ['pointer', 'uint32', 'int'], 'thiscall');

function callName(weenie, nt, i) {
  try {
    const r = getObjectName(ptr(weenie), nt, i);
    if (r.isNull()) return null;
    return r.readUtf8String();
  } catch (e) { return '<fault>'; }
}

rpc.exports = {
  selected() { return rd(G_SELECTED) >>> 0; },
  debug(iid) {
    const objMaint = rd(COBJECTMAINT);
    const t = objMaint + OBJMAINT_WEENIE_TABLE;
    const mask = u32(t + WT_MASK);
    const shift = u32(t + WT_SHIFT);
    const buckets = u32(t + WT_BUCKETS);
    let b = -1, node0 = 0, node0id = 0;
    if (buckets && mask && mask < 65536 && ((mask + 1) & mask) === 0) {
      b = (((iid >>> (shift & 31)) ^ iid) & mask) >>> 0;
      node0 = u32(buckets + b * 4);
      node0id = node0 ? u32(node0 + N_ID) : 0;
    }
    return {
      base: BASE.toString(),
      cobjectmaint_ptr: '0x' + (objMaint >>> 0).toString(16),
      table_at: '0x' + (t >>> 0).toString(16),
      mask: mask, shift: shift,
      buckets: '0x' + (buckets >>> 0).toString(16),
      bucket_index: b,
      node0: '0x' + (node0 >>> 0).toString(16),
      node0_id: '0x' + (node0id >>> 0).toString(16),
    };
  },
  // Resolve the weenie and sweep candidate (NameType,int) args so the driver can
  // pick the pair that yields the display name.
  nameof(iid) {
    const weenie = weenieOf(iid);
    if (!weenie) return { iid: iid >>> 0, weenie: 0, results: [] };
    const results = [];
    for (const nt of [0, 1, 2, 3]) {
      for (const i of [0, 1]) {
        results.push({ nt: nt, i: i, name: callName(weenie, nt, i) });
      }
    }
    return { iid: iid >>> 0, weenie: weenie >>> 0, results: results };
  },
};

// Passive: what the client itself passes. thiscall -> `this` in ECX, stack args
// are [NameType, int]. Rate-limit identical (weenie,nt,i) tuples so tooltips don't
// flood the log.
const seen = {};
Interceptor.attach(BASE.add(GET_OBJECT_NAME), {
  onEnter(args) {
    this.weenie = this.context.ecx;
    this.nt = args[0].toInt32();
    this.i = args[1].toInt32();
  },
  onLeave(ret) {
    let iid = 0;
    try { iid = this.weenie.add(N_ID).readU32(); } catch (e) {}
    const key = (iid >>> 0) + ':' + this.nt + ':' + this.i;
    if (seen[key]) return;
    seen[key] = true;
    let name = null;
    try { if (!ret.isNull()) name = ret.readUtf8String(); } catch (e) {}
    send({ type: 'client_call', iid: iid >>> 0, nt: this.nt, i: this.i, name: name });
  },
});

send({ type: 'ready', base: BASE.toString(), selected: rd(G_SELECTED) >>> 0 });
