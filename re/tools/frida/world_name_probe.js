// world_name_probe.js -- WT-2 (#2199): prove the instance ACCWeenieObject::GetObjectName
// (RVA 0x18F510, thiscall char*(NameType, int)) names every hovered world object, before the
// bridge's v115 world-name query calls it.
//
// The bridge already calls it with (0, 0) for the selection and inventory names. Retail's world
// tooltip goes through the static ACCWeenieObject::GetObjectName (RVA 0x18F840) with
// NAME_APPROPRIATE (2); its argument count is disputed, so it is only DISASSEMBLED here (never
// called) to see what it forwards. The probe:
//   * records the first 16 prologue bytes of 0x18F510 (the bridge compares them before calling)
//     and its first-ret instruction (thiscall -> `ret 8` for two stack arguments);
//   * disassembles the static 0x18F840 up to its first ret;
//   * on the client's main thread (a one-shot Client::UseTime entry listener; attach-only),
//     looks each TARGET weenie up through CObjectMaint's weenie table (the bridge's WeenieLookup,
//     read-only) and calls the instance getter with (0,0), (1,0) and (2,0), copying each string.
//
// Set TARGETS below per run (run_frida_probe script_name=world_name_probe.js). One pass, no loop.
'use strict';

const B = Process.getModuleByName('acclient.exe').base;
const GET_OBJECT_NAME = 0x18F510;        // ACCWeenieObject::GetObjectName (instance)
const GET_OBJECT_NAME_STATIC = 0x18F840; // ACCWeenieObject::GetObjectName (static; never called)
const CLIENT_USETIME = 0x11FA0;          // Client::UseTime, main loop
const COBJECTMAINT = 0x442ADC;           // CObjectMaint* global
const PLAYER_OBJ = 0x444D68;             // CPhysicsObj* player (null out of world)
const WEENIE_TABLE = 180, WT_MASK = 4, WT_SHIFT = 8, WT_BUCKETS = 12;
const N_NEXT = 4, N_ID = 8;
const WEENIE_WCID = 0xA4, WEENIE_ITEMTYPE = 0xD0;

// Edit per run: {kind, iid}.
const TARGETS = [
  { kind: 'corpse', iid: 0x800001E6 },
  { kind: 'ground item', iid: 0x800008F4 },
  { kind: 'ground stack', iid: 0x800002D1 },
  { kind: 'chest', iid: 0x7A9B4013 },
  { kind: 'door', iid: 0x7A9B401F },
  { kind: 'player', iid: 0x50000016 },
  { kind: 'npc', iid: 0x7A9B4041 },
  { kind: 'bogus', iid: 0x8FFFFFF0 },
];

function hex(v) { return v === null ? null : '0x' + (v >>> 0).toString(16); }
function u32(p) { return p.readU32() >>> 0; }

function prologue(rva, n) {
  const bytes = new Uint8Array(B.add(rva).readByteArray(n));
  return Array.from(bytes).map(function (b) { return ('0' + b.toString(16)).slice(-2); }).join(' ');
}

function disasm(rva, limit) {
  let addr = B.add(rva);
  const out = [];
  for (let i = 0; i < limit; i++) {
    const insn = Instruction.parse(addr);
    out.push(hex(addr.sub(B).toUInt32()) + ' ' + insn.mnemonic + ' ' + insn.opStr);
    if (insn.mnemonic === 'ret' || insn.mnemonic === 'retn') break;
    addr = insn.next;
  }
  return out;
}

function lookupWeenie(iid) {
  const maint = B.add(COBJECTMAINT).readPointer();
  if (maint.isNull()) return null;
  const t = maint.add(WEENIE_TABLE);
  const mask = u32(t.add(WT_MASK)), shift = u32(t.add(WT_SHIFT));
  const buckets = t.add(WT_BUCKETS).readPointer();
  if (buckets.isNull() || mask === 0 || mask >= 65536 || ((mask + 1) & mask) !== 0) return null;
  const b = (((iid >>> (shift & 31)) ^ iid) & mask) >>> 0;
  let node = buckets.add(b * 4).readPointer();
  for (let guard = 0; !node.isNull() && guard < 2000; guard++) {
    if (u32(node.add(N_ID)) === (iid >>> 0)) return node;
    node = node.add(N_NEXT).readPointer();
  }
  return null;
}

send({
  type: 'prototype',
  instancePrologue: prologue(GET_OBJECT_NAME, 16),
  instanceHead: disasm(GET_OBJECT_NAME, 8),
  staticWrapper: disasm(GET_OBJECT_NAME_STATIC, 60),
  // The early-out above returns a cached string for the player; the general path starts at the
  // je target.
  staticGeneral: disasm(GET_OBJECT_NAME_STATIC + 0x42, 60),
});

const getName = new NativeFunction(B.add(GET_OBJECT_NAME), 'pointer', ['pointer', 'uint32', 'int32'], 'thiscall');

function callName(weenie, nameType) {
  try {
    const p = getName(weenie, nameType, 0);
    // No size: read to the NUL. The getter returns one shared static buffer (each call
    // overwrites it), so copy before the next call -- the bridge copies under SEH at once too.
    return p.isNull() ? { name: null } : { name: p.readCString() };
  } catch (e) {
    return { fault: String(e) };
  }
}

let done = false;
const listener = Interceptor.attach(B.add(CLIENT_USETIME), {
  onEnter() {
    if (done) return;
    done = true;
    const inWorld = !B.add(PLAYER_OBJ).readPointer().isNull();
    const results = TARGETS.map(function (t) {
      const r = { kind: t.kind, iid: hex(t.iid) };
      let weenie = null;
      try { weenie = lookupWeenie(t.iid); } catch (e) { r.lookupFault = String(e); }
      if (!weenie) { r.weenie = null; return r; }
      r.wcid = u32(weenie.add(WEENIE_WCID));
      r.itemType = hex(u32(weenie.add(WEENIE_ITEMTYPE)));
      r.n0 = callName(weenie, 0);
      r.n1 = callName(weenie, 1);
      r.n2 = callName(weenie, 2);
      return r;
    });
    send({ type: 'names', inWorld: inWorld, thread: Process.getCurrentThreadId(), results: results });
    setTimeout(function () { listener.detach(); }, 0);
  },
});
