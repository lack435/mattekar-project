// appraise_probe.js -- the PRE-BRIDGE arity spike that pinned CM_Examine::SendNotice_SetAppraiseInfo
// (RVA 0x2B05B0) for the ADR 0013 appraisal producer. P0 (#267) confirmed the identity + arg0 = the
// appraised iid but LEFT the arity open -- a pass-through hook on an unknown-arity leaf risks stack
// corruption. This spike closed that (result: __cdecl, 2 args (iid, info); re/offsets/ui-semantic-events.md):
//   * arity(): linear-disassemble from the entry to the terminating ret (+ the caller's `add esp, N`).
//   * body(): dump the prologue to show ecx is scratch, not an implicit this.
//   * a passive hook capturing ecx + stack slots + guarded derefs so an examine reveals the payload.
//   * an examine() driver (main-thread EndScene queue) -> ClientUISystem::ExamineObject.
//
// WARNING: the BRIDGE now MinHooks SetAppraiseInfo (bridge/src/ui_events_hook.cpp). Stacking this
// probe's Frida hook on top of the bridge's inline patch at 0x2B05B0 would corrupt the live client.
// The load-time guard below DETECTS the bridge's inline hook (0xE9 jmp at the entry) and SKIPS the
// passive hook -- so arity()/body()/examine() stay usable, but never run this expecting the passive
// capture while the bridge is attached. It is a pre-bridge spike; the bridge owns this leaf now.
'use strict';

const m = Process.getModuleByName('acclient.exe');
const B = m.base;

const SET_APPRAISE = 0x2B05B0;
const G_SELECTED = 0x471E54;
const GET_UISYSTEM = 0x164D30;   // cdecl -> ClientUISystem*
const EXAMINE_OBJECT = 0x1657B0; // thiscall(this, uint iid)

function rd(off) { try { return B.add(off).readU32() >>> 0; } catch (e) { return 0; } }
function hexAt(p, n) {
  try {
    const b = new Uint8Array(ptr(p).readByteArray(n));
    return Array.from(b).map((x) => x.toString(16).padStart(2, '0')).join(' ');
  } catch (e) { return null; }
}

// Linear-disassemble from the entry until the first `ret`; report its immediate (arg bytes).
function arity() {
  let addr = B.add(SET_APPRAISE);
  for (let i = 0; i < 1200; i++) {
    let insn;
    try { insn = Instruction.parse(addr); } catch (e) { return { error: 'parse fail', at: addr.toString(), i: i }; }
    if (insn.mnemonic === 'ret' || insn.mnemonic === 'retn') {
      return { mnemonic: insn.mnemonic, opStr: insn.opStr, rva: '0x' + addr.sub(B).toString(16), insns: i };
    }
    addr = insn.next;
  }
  return { error: 'no ret within 1200 insns' };
}

const fGetUISystem = new NativeFunction(B.add(GET_UISYSTEM), 'pointer', [], 'mscdecl');
const fExamine = new NativeFunction(B.add(EXAMINE_OBJECT), 'void', ['pointer', 'uint32'], 'thiscall');

// EndScene resolution -- the shared, Decal-safe resolver. Never hardcode a d3d9.dll RVA:
// d3d9.dll is a system dll and Windows Update moves its internals (the 0x666D0 this file
// used to trust now lands mid-function). See _endscene.js for the rule, the ADR 0008 B0(a)
// Decal guard this probe never had, and the incident.
//
// If a loader does not substitute this marker it stays a comment, resolveEndScene is
// undefined, and the try/catch below records the ReferenceError as g_pumpError: no pump,
// honest error, live client.
// #include _endscene.js

// main-thread call queue, drained inside EndScene (game functions must run there)
const g_pending = [];
// null once the pump is live; otherwise why we refused to install it.
let g_pumpError = 'EndScene not resolved';
try {
  // Resolves (with the retry CreateDevice needs over RDP) and sanity-checks, or throws.
  const es = resolveEndScene();
  Interceptor.attach(es, { onEnter() { while (g_pending.length) { const j = g_pending.shift(); try { j(); } catch (e) {} } } });
  g_pumpError = null;
  send({ type: 'pump', ok: true, endScene: es.toString(), rva: endSceneRva(es) });
} catch (e) {
  // No fallback RVA on purpose: a guessed address is what broke this in the first place.
  g_pumpError = String(e && e.message ? e.message : e);
  send({ type: 'pump', ok: false, error: g_pumpError });
}
function onMain(fn) {
  return new Promise((res, rej) => {
    // Without a pump nothing drains this queue, so the caller would block until its
    // watchdog fired and then be told the client "is not rendering" -- a misdiagnosis.
    if (g_pumpError !== null) { rej(new Error('no main-thread pump: ' + g_pumpError)); return; }
    g_pending.push(() => res(fn()));
  });
}

// Guard: refuse to stack a Frida hook on top of the bridge's inline MinHook (0xE9 jmp at the
// entry) -- doing so would corrupt the live client. The disassembly + examine() rpcs stay usable.
const g_alreadyHooked = (function () {
  try { return B.add(SET_APPRAISE).readU8() === 0xE9; } catch (e) { return false; }
})();

// Passive capture: ecx(this), edx, and the first 8 stack slots with guarded 24-byte derefs.
if (!g_alreadyHooked) {
Interceptor.attach(B.add(SET_APPRAISE), {
  onEnter(args) {
    const slots = [];
    for (let i = 0; i < 8; i++) {
      let u = null, head = null;
      try { u = args[i].toUInt32() >>> 0; } catch (e) {}
      if (u !== null && u > 0x10000 && u < 0x80000000) { head = hexAt(args[i], 24); }
      slots.push({ u: u, head: head });
    }
    let ecxIid = null;
    try { ecxIid = this.context.ecx.readU32() >>> 0; } catch (e) {}
    // cdecl -> the CALLER cleans with `add esp, N` right after the call. Disassemble forward
    // from the return address to pin N (= total arg bytes) exactly.
    const caller = [];
    let ret = this.returnAddress;
    for (let i = 0; i < 8; i++) {
      let insn;
      try { insn = Instruction.parse(ret); } catch (e) { break; }
      caller.push(insn.mnemonic + ' ' + insn.opStr);
      if (insn.mnemonic === 'add' && insn.opStr.indexOf('esp') === 0) break;
      ret = insn.next;
    }
    send({
      type: 'appraise',
      ecx: this.context.ecx.toString(), ecxDeref: ecxIid,
      retAddr: '0x' + this.returnAddress.sub(B).toString(16),
      callerCleanup: caller,
      slots: slots, selected: rd(G_SELECTED),
    });
  },
});
}

// Dump the function body (entry -> ret) so we can see whether ecx is READ before being
// written (i.e. an implicit `this` input) vs used only as scratch.
function body() {
  const out = [];
  let addr = B.add(SET_APPRAISE);
  for (let i = 0; i < 80; i++) {
    let insn;
    try { insn = Instruction.parse(addr); } catch (e) { out.push('<parse fail>'); break; }
    out.push('0x' + addr.sub(B).toString(16) + '  ' + insn.mnemonic + ' ' + insn.opStr);
    if (insn.mnemonic === 'ret' || insn.mnemonic === 'retn') break;
    addr = insn.next;
  }
  return out;
}

rpc.exports = {
  arity: arity,
  body: body,
  selected() { return rd(G_SELECTED); },
  examine(iid) {
    return onMain(() => {
      const ui = fGetUISystem();
      if (ui.isNull()) { return 'no-uisystem'; }
      fExamine(ui, iid >>> 0);
      return 'ok';
    });
  },
};

if (g_alreadyHooked) {
  send({ type: 'warn', msg: 'SetAppraiseInfo is already inline-hooked (bridge attached) -- passive '
    + 'capture SKIPPED to avoid double-hooking. Detach the bridge for the passive spike.' });
}
send({ type: 'ready', selected: rd(G_SELECTED), alreadyHooked: g_alreadyHooked });
