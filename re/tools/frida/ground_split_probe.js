// ground_split_probe.js -- #2290: prove, before the bridge calls it on a ground stack, that
// ACCWeenieObject::UIAttemptSplitToContainer(container, place, amount) (RVA 0x18E600) takes part of
// a stack lying on the landblock into an owned pack. Retail reaches it from
// ItemHolder::AttemptToPlaceInContainer (RVA 0x188F70) whenever the split quantity global
// (RVA 0x41D7EC) is below the dragged stack's count (RVA 0x41D7F0), for any dragged weenie -- a
// ground stack included (static analysis; results: re/offsets/inventory-wield.md, "Taking part of a
// ground stack").
//
// #2300: the same call on a stack inside an open external container (a chest or a corpse; retail's
// drag out of the loot window with a split quantity goes through the same AttemptToPlaceInContainer).
// PLAN.from picks the source the probe insists on: 'ground' (no container, no wielder), 'container'
// (its container is PLAN.openContainer, the chest or corpse the player has open) or 'owned' (its
// container is the player or one of the player's packs; used to seed a chest with a stack).
//
// Ops (edit PLAN before each run via run_frida_probe script_name=ground_split_probe.js):
//   read   read-only: the entry bytes and first `ret` of the split, the source weenie's stack,
//          max stack, container and wielder, the split globals and readiness.
//   split  one call of UIAttemptSplitToContainer(source, container, place, amount) on the
//          client's main thread (the d3d9 EndScene entry), only when the prologue and `ret 0xc`
//          match and the source is where PLAN.from says, unwielded, with more than `amount` in it.
// Attach-only listeners on retail's own path (AttemptToPlaceInContainer, the split and its
// CM_Inventory event) record a retail drag if one happens while the probe is resident; Frida does
// not run listeners for calls made inside a listener, so the probe's own call is not echoed.
'use strict';

// #include _endscene.js

const PLAN = { op: 'read', from: 'container', iid: 0x80003263, container: 0x50000016, place: 0, amount: 5,
  openContainer: 0x8000326A, player: 0x50000016 };

const B = Process.getModuleByName('acclient.exe').base;
const RVA = {
  getWeenie: 0x1583F0, isReady: 0x18DE80, attemptSplit: 0x18E600, placeInContainer: 0x188F70,
  splitEvent: 0x2AD030, splitQuantity: 0x41D7EC, splitCount: 0x41D7F0,
};
// The split's entry as disassembled on disk (static analysis) and read live before any call.
// push esi; push 0; mov esi, ecx; call IsPlayerReadyToMakeInventoryRequest (rel32 -> RVA 0x18DE80).
const SPLIT_PROLOGUE = [0x56, 0x6A, 0x00, 0x8B, 0xF1, 0xE8, 0x76, 0xF8, 0xFF, 0xFF];
const W = { container: 0xB4, wielder: 0xB8, wcid: 0xA4, stack: 0xF8, maxStack: 0xFC, id: 0x08 };

function hex(v) { return '0x' + (v >>> 0).toString(16); }
function firstRet(rva) {
  let a = B.add(rva);
  for (let i = 0; i < 200; i++) {
    const n = Instruction.parse(a);
    if (n.mnemonic === 'ret' || n.mnemonic === 'retn') return (n.mnemonic + ' ' + n.opStr).trim();
    a = n.next;
  }
  return null;
}
function entryBytes(rva, count) {
  const out = [];
  for (let i = 0; i < count; i++) out.push(B.add(rva + i).readU8());
  return out;
}
function prologueMatches() {
  const bytes = entryBytes(RVA.attemptSplit, SPLIT_PROLOGUE.length);
  return SPLIT_PROLOGUE.every(function (b, i) { return bytes[i] === b; });
}

const getWeenie = new NativeFunction(B.add(RVA.getWeenie), 'pointer', ['uint32'], 'mscdecl');
const isReady = new NativeFunction(B.add(RVA.isReady), 'int32', ['int32'], 'mscdecl');
const attemptSplit = new NativeFunction(B.add(RVA.attemptSplit), 'void',
  ['pointer', 'uint32', 'int32', 'int32'], 'thiscall');

function readWeenie(iid) {
  const w = getWeenie(iid >>> 0);
  if (w.isNull()) return null;
  return {
    id: hex(w.add(W.id).readU32()), wcid: w.add(W.wcid).readU32(),
    stack: w.add(W.stack).readU32(), maxStack: w.add(W.maxStack).readU32(),
    container: hex(w.add(W.container).readU32()), wielder: hex(w.add(W.wielder).readU32()),
  };
}

// The source's holder as PLAN.from expects it: the landblock, the open container, or the player's own.
function sourceIsWherePlanned(weenie) {
  if (PLAN.from === 'ground') return weenie.container === '0x0';
  if (PLAN.from === 'container') return PLAN.openContainer !== 0 && weenie.container === hex(PLAN.openContainer);
  if (PLAN.from === 'owned') {
    if (weenie.container === hex(PLAN.player)) return true;
    const holder = readWeenie(parseInt(weenie.container, 16));
    return holder !== null && holder.container === hex(PLAN.player);
  }
  return false;
}

// Checked before the listeners below attach: Interceptor.attach rewrites the split's entry.
const splitShapeOk = prologueMatches() && firstRet(RVA.attemptSplit) === 'ret 0xc';
send({
  type: 'prototype', plan: { op: PLAN.op, from: PLAN.from, iid: hex(PLAN.iid), container: hex(PLAN.container),
    place: PLAN.place, amount: PLAN.amount, openContainer: hex(PLAN.openContainer) },
  entry: entryBytes(RVA.attemptSplit, 16).map(function (b) { return hex(b); }),
  prologueMatches: prologueMatches(), firstRet: firstRet(RVA.attemptSplit),
  placeFirstBytes: entryBytes(RVA.placeInContainer, 8).map(function (b) { return hex(b); }),
});

Interceptor.attach(B.add(RVA.placeInContainer), {
  onEnter(args) {
    send({ type: 'retailPlaceInContainer', item: hex(args[0].toUInt32()), container: hex(args[1].toUInt32()),
      a3: hex(args[2].toUInt32()), a4: hex(args[3].toUInt32()), a5: args[4].toInt32(),
      splitQuantity: B.add(RVA.splitQuantity).readU32(), splitCount: B.add(RVA.splitCount).readU32() });
  },
});
Interceptor.attach(B.add(RVA.attemptSplit), {
  onEnter(args) {
    send({ type: 'retailAttemptSplit', self: this.context.ecx.toString(), container: hex(args[0].toUInt32()),
      place: args[1].toInt32(), amount: args[2].toInt32() });
  },
});
Interceptor.attach(B.add(RVA.splitEvent), {
  onEnter(args) {
    send({ type: 'splitEvent', item: hex(args[0].toUInt32()), container: hex(args[1].toUInt32()),
      place: args[2].toInt32(), amount: args[3].toInt32() });
  },
});

let done = false;
let endScene = null;
try { endScene = resolveEndScene(); } catch (e) { send({ type: 'refused', reason: String(e) }); done = true; }
if (endScene) {
  const listener = Interceptor.attach(endScene, {
    onEnter() {
      if (done) return;
      done = true;
      let result = null, err = null;
      try {
        const before = readWeenie(PLAN.iid);
        result = { before: before, ready: isReady(1), splitQuantity: B.add(RVA.splitQuantity).readU32(),
          splitCount: B.add(RVA.splitCount).readU32(), destination: readWeenie(PLAN.container),
          openContainer: PLAN.openContainer ? readWeenie(PLAN.openContainer) : null };
        if (PLAN.op === 'split') {
          if (!splitShapeOk) throw new Error('prologue or ret mismatch; not called');
          if (!before) throw new Error('no source weenie');
          if (before.wielder !== '0x0') throw new Error('source is wielded');
          if (!sourceIsWherePlanned(before)) throw new Error('source is not where PLAN.from says');
          if (before.maxStack <= 1 || !(PLAN.amount > 0 && PLAN.amount < before.stack)) throw new Error('amount out of range');
          const w = getWeenie(PLAN.iid >>> 0);
          attemptSplit(w, PLAN.container >>> 0, PLAN.place | 0, PLAN.amount | 0);
          result.called = true;
        }
      } catch (e) { err = String(e); }
      send({ type: 'call', op: PLAN.op, result: result, error: err, thread: Process.getCurrentThreadId(),
        pump: endSceneRva(endScene) });
      setTimeout(function () { listener.detach(); }, 0);
    },
  });
}
