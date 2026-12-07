// item_detail_probe.js -- ADR 0017 P9b0 spike: read the parts of AppraisalProfile the
// bridge does NOT capture today, so the v60 item-detail channel can be specified against
// live evidence instead of ACE vocabulary.
//
// Three questions, in descending order of risk:
//
//   1. The item spell list at AppraisalProfile+0x30 (PSmartArray_unsigned_long).
//      NOTHING in re/ covers this offset -- it is the genuine unknown of P9b0. The
//      PDB layout gives m_data at +0x04 and m_num at +0x0C inside the smart array.
//   2. The requirement ordinals (wield skill/difficulty, item level, heritage,
//      allegiance rank, item mana, spellcraft, arcane lore, tinker count, imbue).
//      These live in the generic property tables, NOT in dedicated fields. Rather than
//      guess an ordinal from ACE and risk reading a plausible integer out of a
//      different property, this sweeps the whole SType range through the client's own
//      typed accessors and reports every ordinal that actually answers.
//   3. The raw armor-mod tail order. This dumps the eight floats UNNORMALIZED so two
//      pieces whose tail values differ can be reconciled against the client's own
//      labelled examine panel. One sample cannot do it: a swap is invisible when the
//      two values happen to be equal.
//      OUTCOME (2026-08-05): it OVERTURNED the previously committed record. The
//      in-memory order is electric then nether, so the bridge's transposition was
//      publishing the two swapped relative to what the client displays; the bridge now
//      copies straight through. re/offsets/ui-semantic-events.md and
//      shared/include/ac_bridge_protocol.h have been amended. The order on the WIRE
//      remains open -- see the "open question" section of
//      re/offsets/item-detail-appraisal.md before re-running this for that purpose.
//
// WARNING: the bridge MinHooks SetAppraiseInfo (bridge/src/ui_events_hook.cpp). Stacking
// a Frida interceptor on its inline patch would corrupt the live client, so the load-time
// guard below detects the 0xE9 jmp and refuses. Launch the client WITHOUT the bridge for
// this spike (launch_client(bridge=false)).
'use strict';

const m = Process.getModuleByName('acclient.exe');
const B = m.base;

const SET_APPRAISE = 0x2B05B0;
const G_SELECTED = 0x471E54;
const GET_UISYSTEM = 0x164D30;   // cdecl -> ClientUISystem*
const EXAMINE_OBJECT = 0x1657B0; // thiscall(this, uint iid)

// AppraisalProfile field offsets (PDB layout, size 0x64).
const AP_SUCCESS = 0x04;
const AP_CREATURE = 0x08;
const AP_HOOK = 0x0C;
const AP_WEAPON = 0x10;
const AP_ARMOR = 0x14;
const AP_SPELLBOOK = 0x30;
// PSmartArray_unsigned_long, size 16: a 4-byte StreamPackObj vptr followed by
// SmartArray<T> {m_data, m_sizeAndDeallocate, m_num} (re/chorizite/containers.md).
//
// +0x08 is NOT a plain capacity. It is m_sizeAndDeallocate: the high bit is the
// ownership/deallocate flag and the remaining bits are the allocated capacity, proven
// live in re/offsets/radar.md -- an array of 29 entries read 0x80000020, i.e. capacity
// 32 with the flag set. Comparing m_num against the RAW word is vacuous: 0x80000020 is
// ~2.1 billion, so no count could ever exceed it and the check would silently pass on
// any garbage. Mask before comparing.
const SA_DATA = 0x04;
const SA_SIZE_AND_DEALLOC = 0x08;
const SA_NUM = 0x0C;
const SA_CAPACITY_MASK = 0x7fffffff;

// Typed property accessors: __thiscall(profile, stype, out*) -> nonzero when present.
const INQ = {
  int: 0x1B48E0,
  int64: 0x1B4910,
  bool: 0x1B4940,
  float: 0x1B4970,
  did: 0x1B49A0,
};
// The widest SType ordinal worth sweeping. re/chorizite/weenie-properties.md is explicit
// that its list is partial ("selected -- 390 members"), so sweep past it rather than
// trusting the documented tail.
const STYPE_MAX = 512;

const fInq = {};
for (const k of Object.keys(INQ)) {
  fInq[k] = new NativeFunction(
    B.add(INQ[k]), 'int', ['pointer', 'uint32', 'pointer'], 'thiscall');
}

function rd(off) { try { return B.add(off).readU32() >>> 0; } catch (e) { return 0; } }

// #include _endscene.js

const g_pending = [];
let g_pumpError = 'EndScene not resolved';
try {
  const es = resolveEndScene();
  Interceptor.attach(es, {
    onEnter() { while (g_pending.length) { const j = g_pending.shift(); try { j(); } catch (e) {} } },
  });
  g_pumpError = null;
  send({ type: 'pump', ok: true, endScene: es.toString(), rva: endSceneRva(es) });
} catch (e) {
  g_pumpError = String(e && e.message ? e.message : e);
  send({ type: 'pump', ok: false, error: g_pumpError });
}
function onMain(fn) {
  return new Promise((res, rej) => {
    if (g_pumpError !== null) { rej(new Error('no main-thread pump: ' + g_pumpError)); return; }
    g_pending.push(() => res(fn()));
  });
}

const g_alreadyHooked = (function () {
  try { return B.add(SET_APPRAISE).readU8() === 0xE9; } catch (e) { return false; }
})();

/** Read the item spell list.
 *
 *  `ok` is the ONLY field a caller may treat as evidence. A partial read, an implausible
 *  count, or an unsuccessful appraisal all yield ok=false, because each of those looks
 *  exactly like "this item has no spells" if you only check that the array is empty --
 *  and reporting an unread item as known-empty is the failure ADR 0017 invariant 6 is
 *  about.
 *
 *  `success` is the AppraisalProfile success flag. A NULL spellbook on a FAILED appraisal
 *  says nothing about the item; only on a successful one does it mean "no spells". */
function readSpellbook(profile, success) {
  const out = { ok: false, ptr: null, data: null, num: null, spells: [], note: null };
  let sa;
  try { sa = profile.add(AP_SPELLBOOK).readPointer(); } catch (e) { out.note = 'unreadable'; return out; }
  out.ptr = sa.toString();
  if (!success) { out.note = 'appraisal did not succeed -- spell state is UNKNOWN, not empty'; return out; }
  if (sa.isNull()) {
    out.ok = true;
    out.note = 'null smart array on a successful appraisal -- item genuinely has no spells';
    out.num = 0;
    return out;
  }
  try {
    const data = sa.add(SA_DATA).readPointer();
    const num = sa.add(SA_NUM).readU32() >>> 0;
    const rawSize = sa.add(SA_SIZE_AND_DEALLOC).readU32() >>> 0;
    const cap = rawSize & SA_CAPACITY_MASK;
    out.data = data.toString();
    out.num = num;
    out.cap = cap;
    out.rawSize = '0x' + rawSize.toString(16).padStart(8, '0');
    // A plausible spell list is small. Anything wild means the layout is wrong and the
    // run must be treated as evidence AGAINST the offset, not as a spell list.
    if (num > 64) { out.note = 'count implausible (>64) -- layout suspect'; return out; }
    // m_num must fit inside the allocated capacity. A count beyond it means we are not
    // looking at a PSmartArray at all. No cap===0 exemption: once the ownership bit is
    // masked off, a decoded capacity of zero is a real statement that nothing is
    // allocated, so num>0 against it is precisely the malformed case to reject. The
    // exemption would have let a raw word of 0x80000000 with num=1 read arbitrary
    // memory and return ok=true. num=0, cap=0 is still valid and falls through.
    if (num > cap) { out.note = 'count exceeds capacity ' + cap + ' -- layout suspect'; return out; }
    if (num > 0 && data.isNull()) { out.note = 'null data with nonzero count -- layout suspect'; return out; }
    // All-or-nothing: build into a local and only publish once every element read.
    const spells = [];
    for (let i = 0; i < num; i++) {
      spells.push('0x' + (data.add(i * 4).readU32() >>> 0).toString(16).padStart(8, '0'));
    }
    out.spells = spells;
    out.ok = true;
  } catch (e) { out.note = 'deref failed: ' + e; }
  return out;
}

/** Sweep every SType ordinal through the client's own accessor and record the hits.
 *  This is what makes the ordinals evidence rather than a guess.
 *
 *  Returns TWO maps per kind, and they must never be merged. `found` holds ordinals
 *  whose value was fully read; `failed` holds ordinals the accessor claimed to answer
 *  but whose out-parameter could not be decoded (a fault, or a non-finite float).
 *  Writing a `<read failed>` sentinel into `found` -- as this used to -- puts a
 *  non-value in the same map a caller iterates for evidence, so an ordinal that was
 *  never actually read renders as an answered property. Same failure as reporting an
 *  unread spellbook as empty, one level down. */
function sweepProperties(profile) {
  const found = { int: {}, int64: {}, bool: {}, float: {}, did: {} };
  const failed = { int: {}, int64: {}, bool: {}, float: {}, did: {} };
  const scratch = Memory.alloc(16);
  for (let stype = 0; stype < STYPE_MAX; stype++) {
    for (const kind of ['int', 'int64', 'bool', 'float', 'did']) {
      let ok = 0;
      try {
        scratch.writeByteArray([0, 0, 0, 0, 0, 0, 0, 0]);
        ok = fInq[kind](profile, stype, scratch);
      } catch (e) { continue; }
      if (!ok) { continue; }
      try {
        if (kind === 'float') {
          const d = scratch.readDouble();
          // A non-finite double is not a property value. Recording it would put
          // NaN/Infinity into the evidence map, where it reads as an observation.
          if (!isFinite(d)) { failed[kind][stype] = 'non-finite'; continue; }
          found[kind][stype] = d;
        } else if (kind === 'int64') { found[kind][stype] = scratch.readS64().toString(); }
        else if (kind === 'did') { found[kind][stype] = '0x' + (scratch.readU32() >>> 0).toString(16).padStart(8, '0'); }
        else { found[kind][stype] = scratch.readS32(); }
      } catch (e) { failed[kind][stype] = 'read failed: ' + e; }
    }
  }
  return { found: found, failed: failed };
}

/** The eight armor mods exactly as the client stores them -- NO normalization. The whole
 *  point is to see the raw tail order for ourselves.
 *
 *  ALL-OR-NOTHING, and every value must be finite. Reading each float in its own try
 *  meant one failed tail read could still be reported as "raw[6] differs from raw[7],
 *  usable evidence" -- which is precisely the comparison the armor-order claim rests on.
 *  A NaN would do the same, since NaN != NaN. */
function readArmorMods(armor) {
  const raw = [];
  try {
    for (let i = 0; i < 8; i++) {
      const v = armor.add(0x04 + i * 4).readFloat();
      if (!isFinite(v)) { return null; }
      raw.push(v);
    }
  } catch (e) { return null; }
  return raw;
}

if (!g_alreadyHooked) {
Interceptor.attach(B.add(SET_APPRAISE), {
  onEnter(args) {
    const iid = args[0].toUInt32() >>> 0;
    const profile = args[1];
    const rec = { type: 'detail', iid: '0x' + iid.toString(16).padStart(8, '0') };
    try {
      rec.success = profile.add(AP_SUCCESS).readU32() >>> 0;
      rec.creature = profile.add(AP_CREATURE).readPointer().toString();
      rec.hook = profile.add(AP_HOOK).readPointer().toString();
      const weapon = profile.add(AP_WEAPON).readPointer();
      const armor = profile.add(AP_ARMOR).readPointer();
      rec.weapon = weapon.toString();
      rec.armor = armor.toString();
      rec.armorModsRaw = armor.isNull() ? null : readArmorMods(armor);
      rec.spellbook = readSpellbook(profile, rec.success !== 0);
      const sweep = sweepProperties(profile);
      rec.props = sweep.found;
      rec.propsFailed = sweep.failed;
    } catch (e) {
      rec.error = String(e);
    }
    send(rec);
  },
});
}

rpc.exports = {
  selected() { return rd(G_SELECTED); },
  examine(iid) {
    return onMain(() => {
      const ui = new NativeFunction(B.add(GET_UISYSTEM), 'pointer', [], 'mscdecl')();
      if (ui.isNull()) { return 'no-uisystem'; }
      new NativeFunction(B.add(EXAMINE_OBJECT), 'void', ['pointer', 'uint32'], 'thiscall')(
        ui, iid >>> 0);
      return 'ok';
    });
  },
};

if (g_alreadyHooked) {
  send({ type: 'warn', msg: 'SetAppraiseInfo is already inline-hooked (the bridge is attached) '
    + '-- capture SKIPPED. Relaunch with launch_client(bridge=false) for this spike.' });
}
send({ type: 'ready', selected: rd(G_SELECTED), alreadyHooked: g_alreadyHooked });
