// appraise_direct_probe.js -- ADR 0046 P3-14b: prove that CM_Item::Event_Appraise (RVA 0x2A94A0)
// can be called directly to appraise an item WITHOUT selecting it, before the bridge calls it.
//
// Today's EXAMINE path (bridge/src/input_apply.cpp ApplyObjectCommand) calls
// ACCWeenieObject::SetSelectedObject first and then ClientUISystem::ExamineObject, which moves the
// player's target and, through gmExaminationUI::RecvNotice_ExamineObject, raises the UI busy count
// and records the examine panel's awaited appraisal. Event_Appraise is the leaf all of that funnels
// into: it packs GameAction 0xC8 (IdentifyObject) with the iid and sends it. This probe checks:
//   * the prototype: linear-disassemble to the first ret (cdecl -> a bare `ret`), and the caller's
//     `add esp, 4` after the call in gmExaminationUI::RecvNotice_ExamineObject (one stack argument);
//   * the effect: on the client's main thread (a Client::UseTime entry listener -- the bridge does
//     not hook it, and it runs in every render mode, unlike EndScene under ADR 0044 sim-only), read
//     the selected-object global, call Event_Appraise(TARGET) once, read the global again, and send
//     the return value. The appraisal itself is observed afterwards through the bridge's own
//     SetAppraiseInfo capture (read_channels ui_events) and the selection channel (get_selection).
//
// Set TARGET below to an owned item iid before running (run_frida_probe script_name=...). One call,
// no loop. Attach-only listeners; nothing is replaced.
'use strict';

const B = Process.getModuleByName('acclient.exe').base;
const EVENT_APPRAISE = 0x2A94A0;      // CM_Item::Event_Appraise (VA 0x6A94A0)
const RECV_EXAMINE_NOTICE = 0x0ABB30; // gmExaminationUI::RecvNotice_ExamineObject (VA 0x4ABB30)
const CLIENT_USETIME = 0x11FA0;       // Client::UseTime (VA 0x411FA0), main loop
const G_SELECTED = 0x471E54;          // selected-object id global
const TARGET = 0x80001353;            // an owned item (edit per run)

function rd(off) { try { return B.add(off).readU32() >>> 0; } catch (e) { return null; } }
function hex(v) { return v === null ? null : '0x' + (v >>> 0).toString(16); }

function firstRet(rva) {
  let addr = B.add(rva);
  const head = [];
  for (let i = 0; i < 400; i++) {
    const insn = Instruction.parse(addr);
    if (i < 6) head.push(insn.mnemonic + ' ' + insn.opStr);
    if (insn.mnemonic === 'ret' || insn.mnemonic === 'retn') {
      return { head: head, ret: (insn.mnemonic + ' ' + insn.opStr).trim(), at: hex(addr.sub(B).toUInt32()), insns: i };
    }
    addr = insn.next;
  }
  return { head: head, error: 'no ret within 400 instructions' };
}

// Find the call to Event_Appraise inside the examine notice handler and the instruction after it.
function callerCleanup() {
  let addr = B.add(RECV_EXAMINE_NOTICE);
  const target = B.add(EVENT_APPRAISE);
  for (let i = 0; i < 80; i++) {
    const insn = Instruction.parse(addr);
    if (insn.mnemonic === 'call' && ptr(insn.opStr).equals(target)) {
      const next = Instruction.parse(insn.next);
      return { call: hex(addr.sub(B).toUInt32()), after: next.mnemonic + ' ' + next.opStr };
    }
    if (insn.mnemonic === 'ret') break;
    addr = insn.next;
  }
  return { error: 'call not found' };
}

send({ type: 'prototype', eventAppraise: firstRet(EVENT_APPRAISE), caller: callerCleanup() });

const fAppraise = new NativeFunction(B.add(EVENT_APPRAISE), 'uint8', ['uint32'], 'mscdecl');
let done = false;
const listener = Interceptor.attach(B.add(CLIENT_USETIME), {
  onEnter() {
    if (done) return;
    done = true;
    const before = rd(G_SELECTED);
    let ret = null, err = null;
    try { ret = fAppraise(TARGET >>> 0); } catch (e) { err = String(e); }
    const after = rd(G_SELECTED);
    send({ type: 'call', target: hex(TARGET), returned: ret, error: err,
           selectedBefore: hex(before), selectedAfter: hex(after),
           selectionUnchanged: before === after, thread: Process.getCurrentThreadId() });
    setTimeout(function () { listener.detach(); }, 0);
  },
});
