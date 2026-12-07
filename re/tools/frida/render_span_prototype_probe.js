// render_span_prototype_probe.js -- ADR 0044 P0, step 0: pin the prototypes of the three
// functions the sim-only mode will bypass BEFORE anything replaces them.
//
//   SceneTool::StartFrame  RVA 0x3E6A0
//   SmartBox::Draw         RVA 0x55610
//   SceneTool::EndFrame    RVA 0x3FCD0
//
// Read-only. For each target: disassemble from the entry to its first `ret`, report the
// `ret` form (`ret` vs `ret imm16` = callee-cleaned stack bytes = stdcall/thiscall args),
// whether ecx is read before being written (a `this`), and the frame setup. Then
// disassemble Client::UseTime (0x11FA0) up to its DoFrameSleep call and report every call
// to one of the three targets with the instructions immediately before it (pushes / mov
// ecx = the caller-side argument evidence), plus the caller-side stack adjustment after.
// A replacement stub is only safe if BOTH sides agree the function takes no stack args.
'use strict';

const BASE = Process.getModuleByName('acclient.exe').base;
const T = { StartFrame: 0x3E6A0, SmartBoxDraw: 0x55610, EndFrame: 0x3FCD0 };
const USETIME = 0x11FA0, DOFRAMESLEEP = 0x392B0;

function disasm(start, maxInsns, stopAtRet) {
  const out = []; let cur = BASE.add(start);
  for (let i = 0; i < maxInsns; i++) {
    let insn;
    try { insn = Instruction.parse(cur); } catch (e) { out.push({ addr: cur.toString(), err: String(e) }); break; }
    out.push({ rva: '0x' + cur.sub(BASE).toUInt32().toString(16), text: insn.toString(), mnemonic: insn.mnemonic, op: insn.opStr });
    if (stopAtRet && insn.mnemonic === 'ret') break;
    cur = insn.next;
  }
  return out;
}

const report = {};
for (const [name, rva] of Object.entries(T)) {
  const insns = disasm(rva, 400, true);
  const last = insns[insns.length - 1];
  // ecx used as `this`? first touch of ecx is a read (mov reg,[ecx..] / mov esi,ecx / push ecx) vs a write
  let ecxFirst = null;
  for (const i of insns) {
    if (!/\becx\b/.test(i.text)) continue;
    const dst = i.op.split(',')[0].trim();
    ecxFirst = (dst === 'ecx' && !/^(push|test|cmp)/.test(i.mnemonic)) ? 'written first (' + i.text + ')' : 'read first (' + i.text + ')';
    break;
  }
  report[name] = {
    rva: '0x' + rva.toString(16), insns: insns.length,
    prologue: insns.slice(0, 4).map((i) => i.text),
    ret: last ? last.text : '?',
    calleeCleansBytes: last && /^ret\s+/.test(last.text) ? parseInt(last.op, 16) : 0,
    ecx: ecxFirst || 'ecx never touched before ret (no this)',
  };
}

// Caller side: walk Client::UseTime until the DoFrameSleep call, catching calls into the targets.
const targets = {}; for (const [n, r] of Object.entries(T)) targets['0x' + BASE.add(r).toString(16).replace(/^0x/, '')] = n;
const ut = disasm(USETIME, 600, false);
const calls = [];
for (let i = 0; i < ut.length; i++) {
  const ins = ut[i];
  if (ins.mnemonic !== 'call') continue;
  const dest = ins.op.trim();
  const hit = Object.entries(T).find(([n, r]) => dest === BASE.add(r).toString());
  const isSleep = dest === BASE.add(DOFRAMESLEEP).toString();
  if (hit || isSleep) {
    calls.push({ at: ins.rva, target: hit ? hit[0] : 'DoFrameSleep',
                 before: ut.slice(Math.max(0, i - 4), i).map((x) => x.text),
                 after: ut.slice(i + 1, i + 3).map((x) => x.text) });
  }
  if (isSleep) break;
}
report.callerSide = { function: 'Client::UseTime 0x11FA0', calls };
send({ type: 'prototypes', report });
