// magic_cast_probe.js -- PASSIVE oracle for the magic-cast ground-truth lane.
//
// Companion to the existing cast.js DRIVER. cast.js owns EndScene (via
// Interceptor.replaceFast) and exposes the cast/set-mode/select calls; this probe
// is PURELY PASSIVE -- it never owns EndScene and never calls into the client
// except read-only memory reads. So the two load side by side in one session with
// no EndScene conflict, and because cast.js drives from a replaceFast drain (not an
// attach), the Interceptor.attach hooks here fire for the casts cast.js issues.
//
// It adds what cast.js does not:
//   - the caller/producer chain, recovered from an accurate backtrace at the send
//     funnel (Proto_UI::SendToWeenie / SendBlob) -- who actually packed the order;
//   - full bounded payload capture + opcode/len for 0x48 / 0x4A;
//   - passive enter-hooks on the whole magic producer chain
//     (HandleMagicAction, gmSpellcastingUI::Cast, RecvNotice_CastCurrentSpell,
//      CastSpell, FreeHandsAndCastSpell, CM_Magic_Event_Cast{Targeted,Untargeted});
//   - UI busy-counter balance (ClientUISystem::Increment/DecrementBusyCount) and
//     Proto_UI::UICounterFailedSend (send-rollback) call counts;
//   - a read-only mana read (server-accept signal) and a spell's base-mana cost.
//
// Every hooked code address is prologue-checked BEFORE its hook is installed.
//
// Addresses (acclient.exe base 0x400000, no ASLR; RVAs from re/chorizite/*.md,
// prologue-verified at run time):
//   Proto_UI::SendToWeenie                 0x1473D0  bool(blob,len) cdecl
//   Proto_UI::SendBlob                     0x147300  cdecl (deeper funnel)
//   Proto_UI::UICounterFailedSend          0x1473B0  cdecl (send rollback)
//   ClientMagicSystem::CastSpell           0x168DE0  void(spellID,bool) cdecl (static)
//   ClientMagicSystem::FreeHandsAndCastSpell 0x167C90 thiscall(this,spellID,targetID)
//   CM_Magic_Event_CastTargetedSpell       0x2A3E60  bool(targetID,spellID) cdecl
//   CM_Magic_Event_CastUntargetedSpell     0x2A3F70  bool(spellID) cdecl
//   ClientCombatSystem::HandleMagicAction  0x16B420  thiscall(this,InputEvent*)
//   gmSpellcastingUI::Cast                 0x0C6C40  thiscall(this)
//   gmSpellcastingUI::RecvNotice_CastCurrentSpell 0x0C6FF0 thiscall(this)
//   ClientUISystem::IncrementBusyCount     0x165610  thiscall(this)
//   ClientUISystem::DecrementBusyCount     0x165630  thiscall(this)
//   ClientUISystem::Handle_Item__UseDone   0x1656A0  thiscall(this, uint etype)
//     -- the REAL magic-cast busy DECREMENT: it does the `m_cBusy - 1` INLINE
//        (not via DecrementBusyCount), which is why a probe that only hooks
//        DecrementBusyCount sees zero decrements and mis-reads a leak.
//   CM_Item::DispatchUI_UseDone            0x2A9470  cdecl(UIQueueManager*,msg*,uint)
//     -- server UseDone GameEvent (msg id 0x1C7) dispatcher; msg[+4] = etype/result
//        (0 = clean). This is the server-response side of the cast lifecycle.
// Read-only globals / chains (DATA -- never prologue-checked):
//   selected-object iid global             0x471E54  uint32
//   ClientUISystem::s_pUISystem            0x471354  ClientUISystem** (deref once)
//     -- m_cBusy is field #4 at +0x14 (uint32); read the live value directly so
//        "balance" is the actual counter, not an inference from call counts.
//   ClientMagicSystem*                     0x47144C
//   player CPhysicsObj*                    0x444D68  ([+300]->weenie->+0x14C quals
//                                                     ->+0x60 attribCache->+0x24 mana
//                                                     SecondaryAttribute*->+0x10 current)
//   CSpellTable via MagicSystem+0x10; node data@+0x08; CSpellBase _base_mana @+0x1C
'use strict';

const m = Process.getModuleByName('acclient.exe');
const MOD_BASE = m.base;
const MOD_END = m.base.add(m.size);

const FUNCS = {
  SendToWeenie: 0x1473D0,
  SendBlob: 0x147300,
  UICounterFailedSend: 0x1473B0,
  CastSpell: 0x168DE0,
  FreeHandsAndCast: 0x167C90,
  CastTargeted: 0x2A3E60,
  CastUntargeted: 0x2A3F70,
  HandleMagicAction: 0x16B420,
  UICast: 0x0C6C40,
  RecvNoticeCastCurrent: 0x0C6FF0,
  IncrementBusyCount: 0x165610,
  DecrementBusyCount: 0x165630,
  HandleItemUseDone: 0x1656A0,
  DispatchUseDone: 0x2A9470,
};
// Read-only DATA globals.
const G_SELECTED = 0x471E54;
const G_MAGICSYS = 0x47144C;
const G_PLAYEROBJ = 0x444D68;
const G_UISYSTEM = 0x471354;    // ClientUISystem** s_pUISystem (deref once)
const UISYS_BUSY = 0x14;        // ClientUISystem.m_cBusy (field #4, uint32)
const USEDONE_MSG_ID = 0x1C7;   // server GameEvent id checked by DispatchUI_UseDone

// Mana chain offsets (re/offsets/player-vitals.md).
const PLAYER_WEENIE = 300;      // CPhysicsObj + 300 -> ACCWeenieObject
const WEENIE_QUALS = 0x14C;     // -> CACQualities
const QUALS_ATTRIBCACHE = 0x60; // -> AttributeCache
const CACHE_MANA = 0x24;        // -> mana SecondaryAttribute*
const SECATTR_CURRENT = 0x10;   // -> _current_level (live mana)

// Spell table (re/tools/frida/cast.js, magic-combat.md).
const MS_SPELLTABLE = 0x10;
const ST_BUCKETS = 0x40;
const ST_TABLESIZE = 0x44;
const STNODE_DATA = 0x08;
const STNODE_NEXT = 0x98;
const SB_BITFIELD = 0x18;       // CSpellBase._bitfield
const SB_BASE_MANA = 0x1C;      // CSpellBase._base_mana (dword after _bitfield)
const SPELLBIT_SELF_TARGETED = 8;

const ORDER_MAGIC = 0xF7B1;
const ORDER_HDR_LEN = 8;
const OP_CAST_UNTARGETED = 0x48; // +12 spell            (len 16)
const OP_CAST_TARGETED = 0x4A;   // +12 target, +16 spell (len 20)
const HEAD_CAP = 64;
const BT_DEPTH = 24;
const RING_CAP = 16384;

const g_events = [];
let g_seq = 0;
let g_dropped = 0;
// Balance counters -- call counts, so no struct offset for m_cBusy is needed.
const g_counts = { inc: 0, dec: 0, failedSend: 0, useDone: 0 };
function emit(ev) {
  ev.seq = g_seq++;
  ev.t = Date.now();
  if (g_events.length >= RING_CAP) { g_dropped++; return; }
  g_events.push(ev);
}

function rvaOf(addr) {
  return addr.compare(MOD_BASE) >= 0 && addr.compare(MOD_END) < 0
    ? '0x' + addr.sub(MOD_BASE).toString(16)
    : addr.toString();
}

function hexBytes(ptr, n) {
  try {
    const b = new Uint8Array(ptr.readByteArray(n));
    return Array.from(b).map((x) => x.toString(16).padStart(2, '0')).join(' ');
  } catch (e) { return null; }
}

function backtrace(context) {
  let frames;
  try { frames = Thread.backtrace(context, Backtracer.ACCURATE); }
  catch (e) { return []; }
  const out = [];
  for (let i = 0; i < frames.length && i < BT_DEPTH; i++) out.push(rvaOf(frames[i]));
  return out;
}

// Immediate caller + the call-instruction bytes before its return address.
// this.returnAddress (InvocationContext) is the producer -- NOT this.context
// (CpuContext), which has no returnAddress.
function producer(inv) {
  const ret = inv && inv.returnAddress ? inv.returnAddress : null;
  if (!ret) return { siteRva: null, callsite: null, form: 'unknown' };
  let callsite = null, form = 'unknown';
  try {
    const b = new Uint8Array(ret.sub(6).readByteArray(6));
    callsite = Array.from(b).map((x) => x.toString(16).padStart(2, '0')).join(' ');
    if (b[1] === 0xE8) form = 'direct-e8';                  // E8 rel32 at ret-5
    else if (b[0] === 0xFF) form = 'indirect-ff';           // FF 15 disp32 at ret-6
    else if (b[4] === 0xFF || b[3] === 0xFF) form = 'indirect-ff';
  } catch (e) { /* unreadable */ }
  return { siteRva: rvaOf(ret), callsite, form };
}

function readSelected() {
  try { return MOD_BASE.add(G_SELECTED).readU32() >>> 0; } catch (e) { return 0; }
}

// Read the live m_cBusy value directly (s_pUISystem is a ClientUISystem**). Returns
// null on any torn read / null singleton. This is the ground truth for balance: the
// call-count hooks below can miss the inline decrement in Handle_Item__UseDone, but
// the value itself cannot lie.
function readBusy() {
  try {
    const ui = MOD_BASE.add(G_UISYSTEM).readPointer();
    if (ui.isNull()) return null;
    return ui.add(UISYS_BUSY).readU32() >>> 0;
  } catch (e) { return null; }
}

// Read-only walk to the live mana current value. Returns null on any torn read.
function readMana() {
  try {
    const player = MOD_BASE.add(G_PLAYEROBJ).readPointer();
    if (player.isNull()) return null;
    const weenie = player.add(PLAYER_WEENIE).readPointer();
    if (weenie.isNull()) return null;
    const quals = weenie.add(WEENIE_QUALS).readPointer();
    if (quals.isNull()) return null;
    const cache = quals.add(QUALS_ATTRIBCACHE).readPointer();
    if (cache.isNull()) return null;
    const manaSec = cache.add(CACHE_MANA).readPointer();
    if (manaSec.isNull()) return null;
    return manaSec.add(SECATTR_CURRENT).readS32();
  } catch (e) { return null; }
}

// Look up a spell's base-mana cost + self-targeted bit from the client spell table.
function readSpellInfo(spellId) {
  try {
    const ms = MOD_BASE.add(G_MAGICSYS).readPointer();
    if (ms.isNull()) return null;
    const table = ms.add(MS_SPELLTABLE).readPointer();
    if (table.isNull()) return null;
    const buckets = table.add(ST_BUCKETS).readPointer();
    const size = table.add(ST_TABLESIZE).readU32();
    if (buckets.isNull() || size === 0 || size > 0x10000) return null;
    for (let i = 0; i < size; i++) {
      let node = buckets.add(i * 4).readPointer();
      let guard = 0;
      while (!node.isNull() && guard++ < 4096) {
        if ((node.readU32() >>> 0) === (spellId >>> 0)) {
          const base = node.add(STNODE_DATA);
          const bitfield = base.add(SB_BITFIELD).readU32() >>> 0;
          return {
            spell: spellId >>> 0,
            baseMana: base.add(SB_BASE_MANA).readS32(),
            bitfield,
            selfTargeted: (bitfield & SPELLBIT_SELF_TARGETED) !== 0,
          };
        }
        node = node.add(STNODE_NEXT).readPointer();
      }
    }
  } catch (e) { /* torn */ }
  return null;
}

function prologue(rva) {
  const p = MOD_BASE.add(rva);
  const inMod = p.compare(MOD_BASE) >= 0 && p.compare(MOD_END) < 0;
  const hex = hexBytes(p, 8);
  const first = hex ? parseInt(hex.split(' ')[0], 16) : 0xFF;
  // Reject only null padding (0x00) and int3 padding (0xCC). A leading 0xFF is a
  // legitimate entry: DecrementBusyCount starts `ff 49 14` (dec [ecx+0x14]) and
  // UICounterFailedSend starts `ff 0d ..` (dec [eventCounter_]).
  return { hex, ok: inMod && hex !== null && [0x00, 0xCC].indexOf(first) < 0 };
}

const g_installed = {};
const g_prologues = {};

function checked(name) {
  const pro = prologue(FUNCS[name]);
  g_prologues[name] = pro;
  if (!pro.ok) { send({ type: 'install_skip', name, reason: 'bad prologue', hex: pro.hex }); return null; }
  g_installed[name] = true;
  return MOD_BASE.add(FUNCS[name]);
}

// Order funnel: decode the magic cast opcodes and record producer + backtrace.
function hookFunnel(name, kind) {
  const addr = checked(name);
  if (!addr) return;
  Interceptor.attach(addr, {
    onEnter(args) {
      const blob = args[0];
      const len = args[1].toUInt32();
      let magic = null, stamp = null, opcode = null, spell = null, target = null;
      if (!blob.isNull()) {
        try {
          magic = blob.readU16();
          if (len >= ORDER_HDR_LEN) stamp = blob.add(4).readU32() >>> 0;
          if (magic === ORDER_MAGIC && len >= ORDER_HDR_LEN + 4) {
            opcode = blob.add(ORDER_HDR_LEN).readU32() >>> 0;
            if (opcode === OP_CAST_UNTARGETED && len >= 16) {
              spell = blob.add(12).readU32() >>> 0;
            } else if (opcode === OP_CAST_TARGETED && len >= 20) {
              target = blob.add(12).readU32() >>> 0;
              spell = blob.add(16).readU32() >>> 0;
            }
          }
        } catch (e) { /* torn */ }
      }
      emit({
        type: 'order', kind, tid: this.threadId,
        magic, stamp, opcode, spell, target, len,
        head: blob.isNull() ? null : hexBytes(blob, Math.min(len >>> 0, HEAD_CAP)),
        selected: readSelected(),
        producer: producer(this), bt: backtrace(this.context),
      });
    },
  });
}

// Passive enter-hook on a producer-chain routine.
function hookChain(name, argfn) {
  const addr = checked(name);
  if (!addr) return;
  Interceptor.attach(addr, {
    onEnter(args) {
      const ev = { type: 'chain', name, tid: this.threadId,
                   selected: readSelected(),
                   producer: producer(this), bt: backtrace(this.context) };
      if (argfn) { try { argfn(ev, args, this); } catch (e) {} }
      emit(ev);
    },
  });
}

// Busy-counter + send-rollback: count calls (balance needs no struct offset) and
// emit a bounded event with the caller + backtrace so the increment/decrement/
// rollback site is identifiable (who moves the counter).
function hookCounter(name, key) {
  const addr = checked(name);
  if (!addr) return;
  Interceptor.attach(addr, {
    onEnter() {
      g_counts[key]++;
      // Hold the event by reference (like hookUseDone) so onLeave writes busyAfter
      // to THIS call's event, not whatever happens to be last in the ring (which a
      // full-ring drop or a nested emit could make wrong).
      this.ev = { type: 'counter', name, key, tid: this.threadId, busyBefore: readBusy(),
                  producer: producer(this), bt: backtrace(this.context) };
      emit(this.ev);
    },
    onLeave() {
      // Witness the +1/-1 on the actual field, not just from the function name.
      if (this.ev) this.ev.busyAfter = readBusy();
    },
  });
}

// Handle_Item__UseDone is the magic-cast (and item-use) balancing DECREMENT: it does
// `m_cBusy - 1` INLINE. Witness the busy value straddling it and record etype (0 = a
// clean server-side completion). This is the decrement the DecrementBusyCount hook
// above cannot see for magic.
function hookUseDone() {
  const addr = checked('HandleItemUseDone');
  if (!addr) return;
  Interceptor.attach(addr, {
    onEnter(args) {
      this.etype = args[0].toUInt32() >>> 0;   // thiscall(this, uint etype): stack arg0
      this.busyBefore = readBusy();
      this.prod = producer(this);
      this.bt = backtrace(this.context);
    },
    onLeave() {
      g_counts.useDone++;
      emit({ type: 'usedone', name: 'HandleItemUseDone', tid: this.threadId,
             etype: this.etype, busyBefore: this.busyBefore, busyAfter: readBusy(),
             producer: this.prod, bt: this.bt });
    },
  });
}

// CM_Item::DispatchUI_UseDone is the server-response entry: it only forwards to
// Handle_Item__UseDone when the message id is 0x1C7. Read that id + the etype field
// so a UseDone arriving from the server is observable on the wire-in side too.
function hookDispatchUseDone() {
  const addr = checked('DispatchUseDone');
  if (!addr) return;
  Interceptor.attach(addr, {
    onEnter(args) {
      // cdecl(UIQueueManager* mgr, void* msg, uint): msg[+0]=id, msg[+4]=etype.
      let msgId = null, etype = null;
      const msg = args[1];
      if (!msg.isNull()) {
        try { msgId = msg.readU32() >>> 0; etype = msg.add(4).readU32() >>> 0; }
        catch (e) { /* torn */ }
      }
      emit({ type: 'dispatch_usedone', name: 'DispatchUseDone', tid: this.threadId,
             msgId, etype, isUseDone: msgId === USEDONE_MSG_ID, busy: readBusy(),
             producer: producer(this), bt: backtrace(this.context) });
    },
  });
}

hookFunnel('SendToWeenie', 'weenie');
hookFunnel('SendBlob', 'blob');
// CastSpell is cdecl(spellID, bool): stack args at args[0..1], no real `this`.
hookChain('CastSpell', (ev, a, ctx) => {
  ev.arg0 = a[0].toUInt32() >>> 0; ev.arg1 = a[1].toUInt32() >>> 0;
  ev.arg2 = a[2].toUInt32() >>> 0;
  ev.ecx = ctx.context.ecx ? (ctx.context.ecx.toUInt32() >>> 0) : null;
});
// FreeHandsAndCastSpell thiscall(this, spellID, targetID): stack args at args[0..1].
hookChain('FreeHandsAndCast', (ev, a) => {
  ev.spell = a[0].toUInt32() >>> 0; ev.target = a[1].toUInt32() >>> 0;
});
hookChain('CastTargeted', (ev, a) => {
  ev.target = a[0].toUInt32() >>> 0; ev.spell = a[1].toUInt32() >>> 0;
});
hookChain('CastUntargeted', (ev, a) => { ev.spell = a[0].toUInt32() >>> 0; });
hookChain('HandleMagicAction', null);
hookChain('UICast', null);
hookChain('RecvNoticeCastCurrent', null);
hookCounter('IncrementBusyCount', 'inc');
hookCounter('DecrementBusyCount', 'dec');
hookCounter('UICounterFailedSend', 'failedSend');
hookUseDone();
hookDispatchUseDone();

rpc.exports = {
  prologues() { return g_prologues; },
  meta() {
    return { base: MOD_BASE.toString(), size: m.size, funcs: FUNCS,
             installed: g_installed, ringCap: RING_CAP, headCap: HEAD_CAP,
             btDepth: BT_DEPTH, startEpochMs: Date.now() };
  },
  selected() { return readSelected(); },
  mana() { return readMana(); },
  spellInfo(spellId) { return readSpellInfo(spellId >>> 0); },
  // The live m_cBusy value -- the ground truth for whether the cast lifecycle balances.
  busyValue() { return readBusy(); },
  // Snapshot the balance counters (cumulative). The orchestrator diffs across a
  // scenario to get per-scenario inc/dec/failedSend/useDone deltas. useDone is the
  // magic-cast balancing decrement (inline in Handle_Item__UseDone) that the
  // DecrementBusyCount counter never sees.
  counts() { return { inc: g_counts.inc, dec: g_counts.dec,
                      failedSend: g_counts.failedSend, useDone: g_counts.useDone }; },
  drain() {
    const events = g_events.splice(0, g_events.length);
    return { events, dropped: g_dropped };
  },
};

send({ type: 'ready', installed: g_installed, base: MOD_BASE.toString() });
