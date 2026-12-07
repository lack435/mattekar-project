// equip_swap_probe.js -- ADR 0046 P3-20a: prove, before the bridge calls them, the client paths behind
// the Inventory's equip mechanics against ACE (results: re/offsets/inventory-wield.md, "Paper-doll
// drop, swap and unequip"):
//   put   ACCWeenieObject::UIAttemptPutInContainer(container, place) (RVA 0x18E4B0) on a WORN item:
//         the server unequips it into that pack at that place (the MOVE_EXACT the Inventory sends
//         for a worn item dropped on a pack).
//   wield CPlayerSystem::AutoWield(iid, side, quiet, unblock, autosort, retry) (RVA 0x1617D0), the
//         retail paper doll's drop onto a weapon/jewellery/armour slot (gmPaperDollUI::AcceptDragObject
//         0x4A3E80 calls it with (id, side, 0, 1, 0, 0)): with unblock=1 an occupied slot is SWAPPED --
//         the blocker goes to the main pack (ItemHolder::AttemptToPlaceInContainer) and the wield is
//         retried on RecvNotice_ServerSaysMoveItem (0x164000). Side 1 (left) on a melee weapon puts
//         it on the shield slot (dual wield).
//   wear  CPlayerSystem::AutoWear(iid, int* out, quiet) (RVA 0x160F30), the doll's drop onto a
//         head/hands/feet/clothing/cloak slot: AutoWearIsLegal refuses an overlap naming the blocker.
//   legal read-only: readiness and AutoWearIsLegal with quiet=1 (why a wear would be refused).
// Prototypes: every function is checked for its first `ret` (thiscall stack bytes) before the call:
// AutoWield `ret 0x18` (six stack arguments), AutoWear `ret 0xc` (three), UIAttemptPutInContainer
// `ret 8` (two). The call runs once on the client's main thread (a Client::UseTime entry listener,
// which the bridge does not hook and which runs in every render mode). Attach-only listeners on
// AddTextToScroll (0x1649F0: what the client prints), RecvNotice_ServerSaysMoveItem and AutoWield
// (the retry) record what follows. Frida does not run listeners for calls made inside a listener,
// so they see only what happens after the call returns (the server's answers, the retries), not a
// message the call itself prints. The inventory result is read afterwards from the bridge's own
// snapshot (read_channels inventory). Edit PLAN before each run (run_frida_probe script_name=...);
// the default is the read-only op.
'use strict';

const PLAN = { op: 'legal', iid: 0x80004CC4, container: 0, place: 0, side: 0 };

const B = Process.getModuleByName('acclient.exe').base;
const RVA = {
  useTime: 0x11FA0, getWeenie: 0x1583F0, playerSystem: 0x47119C,
  attemptPut: 0x18E4B0, autoWield: 0x1617D0, autoWear: 0x160F30,
  addText: 0x1649F0, moveNotice: 0x164000, autoWearIsLegal: 0x15FCB0, displayNotice: 0x293500,
};
function hex(v) { return '0x' + (v >>> 0).toString(16); }
function firstRet(rva) {
  let a = B.add(rva);
  for (let i = 0; i < 400; i++) {
    const n = Instruction.parse(a);
    if (n.mnemonic === 'ret' || n.mnemonic === 'retn') return (n.mnemonic + ' ' + n.opStr).trim();
    a = n.next;
  }
  return null;
}
function wide(p) {
  // AddTextToScroll's text argument: a pointer whose first field points at the UTF-16 characters
  // (read live: the message starts at +0 of that buffer).
  try { const chars = p.readPointer(); return chars.isNull() ? null : chars.readUtf16String(256); } catch (e) { return null; }
}

const rets = { attemptPut: firstRet(RVA.attemptPut), autoWield: firstRet(RVA.autoWield), autoWear: firstRet(RVA.autoWear) };
send({ type: 'prototype', rets: rets, plan: { op: PLAN.op, iid: hex(PLAN.iid), container: hex(PLAN.container), place: PLAN.place, side: PLAN.side } });
const expected = { attemptPut: 'ret 8', autoWield: 'ret 0x18', autoWear: 'ret 0xc' };
const ok = Object.keys(expected).every(function (k) { return rets[k] === expected[k]; });

Interceptor.attach(B.add(RVA.addText), {
  onEnter(args) { send({ type: 'text', text: wide(args[0]), chatType: args[1].toInt32() }); },
});
Interceptor.attach(B.add(RVA.moveNotice), {
  onEnter(args) { send({ type: 'serverSaysMoveItem', item: hex(args[0].toUInt32()), container: hex(args[1].toUInt32()), a3: hex(args[2].toUInt32()), a4: hex(args[3].toUInt32()), a5: hex(args[4].toUInt32()) }); },
});
Interceptor.attach(B.add(RVA.autoWearIsLegal), {
  onEnter(args) { this.out = args[1]; },
  onLeave(ret) { send({ type: 'autoWearIsLegal', value: ret.toInt32() & 0xff, alreadyWorn: this.out.readU32() }); },
});
Interceptor.attach(B.add(RVA.displayNotice), {
  // ECM_UI::SendNotice_DisplayStringInfo(kind, StringInfo*): the client's own message (AutoWear's refusal).
  onEnter(args) { send({ type: 'displayNotice', kind: args[0].toInt32() }); },
});
Interceptor.attach(B.add(RVA.autoWield), {
  onEnter(args) { send({ type: 'autoWield', iid: hex(args[0].toUInt32()), side: args[1].toInt32(), quiet: args[2].toInt32(), unblock: args[3].toInt32(), autosort: args[4].toInt32(), retry: args[5].toInt32() }); },
  onLeave(ret) { send({ type: 'autoWieldReturn', value: ret.toInt32() & 0xff }); },
});

const getWeenie = new NativeFunction(B.add(RVA.getWeenie), 'pointer', ['uint32'], 'mscdecl');
const attemptPut = new NativeFunction(B.add(RVA.attemptPut), 'void', ['pointer', 'uint32', 'int32'], 'thiscall');
const autoWield = new NativeFunction(B.add(RVA.autoWield), 'uint8', ['pointer', 'uint32', 'int32', 'int32', 'int32', 'int32', 'int32'], 'thiscall');
const isReady = new NativeFunction(B.add(0x18DE80), 'int32', ['int32'], 'mscdecl');
const autoWearIsLegal = new NativeFunction(B.add(RVA.autoWearIsLegal), 'uint8', ['pointer', 'uint32', 'pointer', 'int32'], 'thiscall');
const autoWear = new NativeFunction(B.add(RVA.autoWear), 'uint8', ['pointer', 'uint32', 'pointer', 'int32'], 'thiscall');

let done = !ok;
if (!ok) send({ type: 'refused', reason: 'a prototype did not match; nothing was called' });
const listener = Interceptor.attach(B.add(RVA.useTime), {
  onEnter() {
    if (done) return;
    done = true;
    let result = null, err = null;
    try {
      const ps = B.add(RVA.playerSystem).readPointer();
      if (PLAN.op === 'put') {
        const w = getWeenie(PLAN.iid >>> 0);
        if (w.isNull()) throw new Error('no weenie');
        attemptPut(w, PLAN.container >>> 0, PLAN.place | 0);
        result = 'called';
      } else if (PLAN.op === 'wield') {
        result = autoWield(ps, PLAN.iid >>> 0, PLAN.side | 0, 0, 1, 0, 0);
      } else if (PLAN.op === 'legal') {
        // Read-only: readiness and AutoWearIsLegal with quiet=1 (no message), which says whether a
        // refusal is the overlap (out=0: another worn item covers it; out=1: this item is worn).
        const out = Memory.alloc(4);
        out.writeU32(0);
        const ready = isReady(1);
        result = { ready: ready, legal: autoWearIsLegal(ps, PLAN.iid >>> 0, out, 1), out: out.readU32() };
      } else if (PLAN.op === 'wear') {
        const out = Memory.alloc(4);
        out.writeU32(0);
        result = autoWear(ps, PLAN.iid >>> 0, out, 0);
        result = { returned: result, out: out.readU32() };
      }
    } catch (e) { err = String(e); }
    send({ type: 'call', op: PLAN.op, result: result, error: err, thread: Process.getCurrentThreadId() });
    setTimeout(function () { listener.detach(); }, 0);
  },
});
