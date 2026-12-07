// missile_wire_probe.js -- PASSIVE outbound-order oracle for the missile-wire lane.
//
// Purpose: prove the ACTUAL live path by which a missile (ranged) attack leaves
// the client, WITHOUT assuming any opcode or any candidate send-leaf is correct.
// The probe never calls into the client -- it only observes hooks the client
// triggers on its own, plus read-only memory of the selected-object global.
//
// Design premise (the funnel, not the leaf)
// -----------------------------------------
// Every weenie-directed game action the client emits is packed into an OrderHdr
// blob ([magic:u16 0xF7B1][UI-counter stamp:u32] = 8 bytes, then the message
// opcode) and handed to Proto_UI::SendToWeenie, which forwards it to
// Proto_UI::SendBlob. SendToWeenie is the single funnel to the game server, so a
// real missile order MUST traverse it regardless of which higher-level routine
// produced it. Earlier work hooked only the candidate leaf
// CM_Combat::Event_TargetedMissileAttack (0x2AACC0) and ClientCombatSystem::
// ExecuteAttack (0x16C8C0); neither fired across a confirmed missile kill, so the
// producer was never identified. Hooking the funnel and reading its accurate
// backtrace recovers the producer directly.
//
// What we capture per outbound order (SendToWeenie / SendBlob):
//   - wall timestamp (epoch ms) + monotonic sequence
//   - thread id
//   - order magic (u16 @ blob+0) and UI-counter stamp (u32 @ blob+4)
//   - message opcode (u32 @ blob+8) when magic == 0xF7B1
//   - total length (the len argument)
//   - a bounded copy of the head bytes (<= HEAD_CAP)
//   - the immediate caller (return address -> acclient RVA) = the PRODUCER
//   - the callsite bytes just before that return address (call-instruction proof)
//   - an accurate native backtrace (acclient RVAs), depth-bounded
//   - the selected-object iid at capture time (read-only global)
//
// Nothing here is opcode-specific: the Python correlator decides which opcode is
// unique to confirmed missile attacks from controlled comparison windows.
//
// Addresses (acclient.exe base 0x400000, no ASLR; RVA column from
// re/chorizite/ui.md + symbols/entrypoints.tsv, prologue-verified at run time):
//   Proto_UI::SendToWeenie                        0x1473D0  bool(blob, len)  cdecl
//   Proto_UI::SendBlob                            0x147300  cdecl (deeper funnel)
//   ClientCombatSystem::ExecuteAttack             0x16C8C0  thiscall(this, height, fromServer)
//   CM_Combat::Event_TargetedMissileAttack        0x2AACC0  (target, height, power)
//   CM_Combat::Event_TargetedMeleeAttack          0x2AAB70  (target, height, power)
// Read-only globals (DATA -- never prologue-checked):
//   selected-object iid global                    0x471E54  uint32
'use strict';

const m = Process.getModuleByName('acclient.exe');
const MOD_BASE = m.base;
const MOD_END = m.base.add(m.size);

// Code addresses -- prologue-checked before any hook is installed.
const FUNCS = {
  SendToWeenie: 0x1473D0,
  SendBlob: 0x147300,
  ExecuteAttack: 0x16C8C0,
  MissileEvent: 0x2AACC0,
  MeleeEvent: 0x2AAB70,
};
// Read-only DATA global -- a valid pointer/id legitimately begins with 0x00, so
// this is never run through the prologue sanity check.
const SELECTED_IID = 0x471E54;

const ORDER_MAGIC = 0xF7B1;     // OrderHdr magic (WOrderHdr/OrderHdr_Pack)
const ORDER_HDR_LEN = 8;        // magic(2)+pad(2)+stamp(4) -- Pack returns 8
const HEAD_CAP = 64;            // bounded payload copy per order
const BT_DEPTH = 24;            // accurate-backtrace frame cap
const RING_CAP = 16384;         // bounded event buffer (drops counted, never silent)

// ---------------------------------------------------------------------------
// Bounded event ring. Overflow increments g_dropped so truncation is reported,
// never silent (the correlator prints the drop count).
const g_events = [];
let g_seq = 0;
let g_dropped = 0;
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

// Accurate backtrace, symbolicated to acclient RVAs (depth-bounded).
function backtrace(context) {
  let frames;
  try { frames = Thread.backtrace(context, Backtracer.ACCURATE); }
  catch (e) { return { rvas: [], err: String(e) }; }
  const out = [];
  for (let i = 0; i < frames.length && i < BT_DEPTH; i++) out.push(rvaOf(frames[i]));
  return { rvas: out };
}

// The immediate caller (producer) and the bytes just before its return address.
// A direct call is `E8 rel32` (retaddr-5 == 0xE8); an indirect call is `FF /2`
// (retaddr-2 or retaddr-3 begins with 0xFF). We report the raw callsite bytes so
// the correlator can classify the call form instead of trusting a guess.
function producer(inv) {
  // The immediate caller's return address lives on the InvocationContext
  // (`this.returnAddress`), NOT on the CpuContext (`this.context`) -- reading it
  // off the CpuContext yields undefined and silently loses the producer.
  const ret = inv && inv.returnAddress ? inv.returnAddress : null;
  if (!ret) return { site: null, siteRva: null, callsite: null, form: 'unknown' };
  const siteRva = rvaOf(ret);
  let callsite = null;
  let form = 'unknown';
  try {
    callsite = hexBytes(ret.sub(6), 6);
    const b = new Uint8Array(ret.sub(6).readByteArray(6));
    if (b[1] === 0xE8) form = 'direct-e8';           // E8 rel32 at ret-5
    else if (b[4] === 0xFF) form = 'indirect-ff';    // FF /r at ret-2
    else if (b[3] === 0xFF) form = 'indirect-ff';    // FF /r modrm+sib at ret-3
  } catch (e) { /* unreadable callsite -- leave nulls */ }
  return { site: ret.toString(), siteRva, callsite, form };
}

function readSelected() {
  try { return MOD_BASE.add(SELECTED_IID).readU32() >>> 0; }
  catch (e) { return 0; }
}

// ---------------------------------------------------------------------------
// Prologue sanity: a real function entry never begins with 0x00/0xCC/0xFF, and
// the address must be inside the module. Returns {hex, ok} per name.
function prologue(rva) {
  const p = MOD_BASE.add(rva);
  const inMod = p.compare(MOD_BASE) >= 0 && p.compare(MOD_END) < 0;
  const hex = hexBytes(p, 8);
  const first = hex ? parseInt(hex.split(' ')[0], 16) : 0xFF;
  return { hex, ok: inMod && hex !== null && [0x00, 0xCC, 0xFF].indexOf(first) < 0 };
}

const g_installed = {};
// Pre-hook prologue bytes, captured the instant BEFORE Interceptor.attach installs
// its e9-jmp trampoline. Reading the prologue after attaching would only show
// frida's own hook, so the verification would be meaningless -- snapshot first.
const g_prologues = {};

// Order-funnel hook. `kind` distinguishes SendToWeenie from SendBlob; the raw
// argument layout is read straight off the cdecl stack, so no signature is
// assumed beyond (blob-ptr, length) which cast.js/magic already proved live.
function hookFunnel(name, kind) {
  const pro = prologue(FUNCS[name]);
  g_prologues[name] = pro;
  if (!pro.ok) { send({ type: 'install_skip', name, reason: 'bad prologue', hex: pro.hex }); return; }
  Interceptor.attach(MOD_BASE.add(FUNCS[name]), {
    onEnter(args) {
      const blob = args[0];
      const len = args[1].toUInt32();
      let magic = null, stamp = null, opcode = null;
      if (!blob.isNull()) {
        try {
          magic = blob.readU16();
          if (len >= ORDER_HDR_LEN) stamp = blob.add(4).readU32() >>> 0;
          if (magic === ORDER_MAGIC && len >= ORDER_HDR_LEN + 4)
            opcode = blob.add(ORDER_HDR_LEN).readU32() >>> 0;
        } catch (e) { /* torn/partial blob -- keep what we read */ }
      }
      const head = blob.isNull() ? null : hexBytes(blob, Math.min(len >>> 0, HEAD_CAP));
      const prod = producer(this);
      emit({
        type: 'order', kind, tid: this.threadId,
        magic, stamp, opcode, len,
        head, selected: readSelected(),
        producer: prod, bt: backtrace(this.context).rvas,
      });
    },
  });
  g_installed[name] = true;
}

// Passive producer-confirmation hook: log entry + args + immediate caller for a
// candidate combat send routine, so we can prove whether it fires during a shot.
function hookCandidate(name) {
  const pro = prologue(FUNCS[name]);
  g_prologues[name] = pro;
  if (!pro.ok) { send({ type: 'install_skip', name, reason: 'bad prologue', hex: pro.hex }); return; }
  Interceptor.attach(MOD_BASE.add(FUNCS[name]), {
    onEnter(args) {
      // These CM_Combat leaves are (target, height, power) with no `this`; the
      // stack view args[0..2] reads them directly. ExecuteAttack is a thiscall
      // (this in ECX) so args[0..1] are (height, fromServer). We record both raw
      // views and let the correlator interpret per-name; power is reinterpreted
      // as a float only for the leaves.
      const scratch = Memory.alloc(4);
      let a2f = null;
      try { scratch.writeU32(args[2].toUInt32()); a2f = scratch.readFloat(); } catch (e) {}
      emit({
        type: 'candidate', name, tid: this.threadId,
        ecx: this.context.ecx ? (this.context.ecx.toUInt32() >>> 0) : null,
        arg0: args[0].toUInt32() >>> 0,
        arg1: args[1].toInt32(),
        arg2: args[2].toUInt32() >>> 0,
        arg2_float: a2f,
        selected: readSelected(),
        producer: producer(this),
        bt: backtrace(this.context).rvas,
      });
    },
  });
  g_installed[name] = true;
}

hookFunnel('SendToWeenie', 'weenie');
hookFunnel('SendBlob', 'blob');
hookCandidate('ExecuteAttack');
hookCandidate('MissileEvent');
hookCandidate('MeleeEvent');

rpc.exports = {
  // Pre-hook hex prologues of every hooked code address (captured before the
  // e9-jmp trampoline was installed), for the Python side to re-verify.
  prologues() { return g_prologues; },
  meta() {
    return {
      base: MOD_BASE.toString(), size: m.size,
      funcs: FUNCS, selectedGlobal: '0x' + SELECTED_IID.toString(16),
      installed: g_installed, ringCap: RING_CAP, headCap: HEAD_CAP, btDepth: BT_DEPTH,
      startEpochMs: Date.now(),
    };
  },
  // Read-only passive read of the selected-object global.
  selected() { return readSelected(); },
  // Drain and clear the event buffer; returns { events, dropped }. `dropped` is
  // cumulative and reported so any truncation is explicit, never silent.
  drain() {
    const events = g_events.splice(0, g_events.length);
    const dropped = g_dropped;
    return { events, dropped };
  },
};

send({ type: 'ready', installed: g_installed, base: MOD_BASE.toString() });
