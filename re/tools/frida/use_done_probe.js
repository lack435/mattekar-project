// use_done_probe.js -- F3b: prove the three server-answer handlers a refused use-with-target ends in.
//
// PASSIVE hooks (Interceptor.attach; every address prologue-checked first):
//   ClientUISystem::Handle_Item_UseDone                      0x1656A0  thiscall(this, uint etype)
//   ClientCommunicationSystem::Handle_..._WeenieError        0x17BBC0  thiscall(this, uint code)
//   ClientCommunicationSystem::Handle_..._WeenieErrorWithString 0x17D960
//                                          thiscall(this, uint code, AC1Legacy PStringBase<char> by value)
// ACTIVE export send(source, target): on the main thread (Client::UseTime), the tail of retail's
// ItemHolder::TargetAcquired (Items.cpp @0x589D20) without its local checks or dialogs:
//   CM_Inventory::Event_UseWithTargetEvent(source, target)   0x2AD3E0  cdecl bool
//   ClientUISystem::IncrementBusyCount(GetUISystem())        0x165610  thiscall(this)
// so m_cBusy stays balanced when the server's UseDone decrements it.
'use strict';
const m = Process.getModuleByName('acclient.exe');
const RVA = {
  UseDone: 0x1656A0,
  WeenieError: 0x17BBC0,
  WeenieErrorWithString: 0x17D960,
  UseWithTarget: 0x2AD3E0,
  GetUISystem: 0x164D30,
  IncrementBusyCount: 0x165610,
  ClientUseTime: 0x11FA0,
};
const G_UISYSTEM = 0x471354;
const UISYS_BUSY = 0x14;

function hex(bytes) {
  return Array.from(new Uint8Array(bytes)).map((x) => ('0' + x.toString(16)).slice(-2)).join(' ');
}

// First instructions + the first ret found in the function body.
function describe(rva) {
  const at = m.base.add(rva);
  const out = { rva: '0x' + rva.toString(16), bytes: hex(at.readByteArray(16)), insns: [], ret: null };
  let p = at;
  for (let i = 0; i < 80; i++) {
    const ins = Instruction.parse(p);
    if (i < 6) out.insns.push(ins.toString());
    if (ins.mnemonic === 'ret') { out.ret = ins.toString() + ' @+0x' + p.sub(at).toString(16); break; }
    p = ins.next;
  }
  return out;
}

function busy() {
  try {
    const ui = m.base.add(G_UISYSTEM).readPointer();
    return ui.isNull() ? null : ui.add(UISYS_BUSY).readU32();
  } catch (e) { return 'err ' + e; }
}

// Try the PSRefBuffer layout CopyClientPString uses (+0x08 length incl NUL, text at +0x14).
function pstr(buffer) {
  try {
    if (buffer.isNull()) return null;
    const len = buffer.add(8).readU32();
    if (len < 1 || len > 512) return { len };
    return { len, text: buffer.add(0x14).readCString(len - 1) };
  } catch (e) { return 'err ' + e; }
}

// An entry point follows padding (int3/nop) or the previous function's ret, and does not
// itself start with padding. Anything else is not trusted and nothing is hooked or called.
function looksLikeEntry(rva) {
  const at = m.base.add(rva);
  const before = at.sub(1).readU8();
  const first = at.readU8();
  return (before === 0xCC || before === 0x90 || before === 0xC3) &&
    first !== 0xCC && first !== 0x00 && first !== 0x90;
}

const layout = {};
let allEntries = true;
for (const k of Object.keys(RVA)) {
  layout[k] = describe(RVA[k]);
  layout[k].entry = looksLikeEntry(RVA[k]);
  allEntries = allEntries && layout[k].entry;
}
send({ type: 'layout', layout, allEntries });
if (!allEntries) throw new Error('prologue check failed; hooking nothing');

Interceptor.attach(m.base.add(RVA.UseDone), {
  onEnter(args) {
    send({ type: 'UseDone', t: Date.now(), ecx: this.context.ecx.toString(),
      etype: '0x' + (args[0].toUInt32() >>> 0).toString(16), busyBefore: busy() });
  },
  onLeave() { send({ type: 'UseDone.leave', busyAfter: busy() }); },
});
Interceptor.attach(m.base.add(RVA.WeenieError), {
  onEnter(args) {
    send({ type: 'WeenieError', t: Date.now(), ecx: this.context.ecx.toString(),
      code: '0x' + (args[0].toUInt32() >>> 0).toString(16) });
  },
});
Interceptor.attach(m.base.add(RVA.WeenieErrorWithString), {
  onEnter(args) {
    const a1 = args[1];
    let deref = null;
    try { deref = a1.readPointer().toString(); } catch (e) { deref = 'err'; }
    send({ type: 'WeenieErrorWithString', t: Date.now(), ecx: this.context.ecx.toString(),
      code: '0x' + (args[0].toUInt32() >>> 0).toString(16), arg1: a1.toString(),
      asBuffer: pstr(a1), asPointerToBuffer: deref, esp: this.context.esp.toString() });
  },
});

const fUseWithTarget = new NativeFunction(m.base.add(RVA.UseWithTarget), 'bool', ['uint32', 'uint32'], 'mscdecl');
const fGetUi = new NativeFunction(m.base.add(RVA.GetUISystem), 'pointer', [], 'mscdecl');
const fIncBusy = new NativeFunction(m.base.add(RVA.IncrementBusyCount), 'void', ['pointer'], 'thiscall');

// Main-thread pump: Client::UseTime (0x11FA0), the client's main loop. It runs in every render
// mode, unlike d3d9 EndScene under ADR 0044 sim-only (appraise_direct_probe.js precedent).
const g_pending = [];
let g_pumpError = null;
Interceptor.attach(m.base.add(RVA.ClientUseTime), { onEnter() { while (g_pending.length) { const j = g_pending.shift();
  try { j(); } catch (e) { send({ type: 'callerr', msg: '' + e }); } } } });
function onMain(fn) {
  return new Promise((res, rej) => {
    if (g_pumpError !== null) { rej(new Error('no main-thread pump: ' + g_pumpError)); return; }
    g_pending.push(() => res(fn()));
  });
}

rpc.exports = {
  busy: () => busy(),
  send: (source, target) => onMain(() => {
    const before = busy();
    const ok = fUseWithTarget(source >>> 0, target >>> 0);
    const ui = fGetUi();
    if (!ui.isNull()) fIncBusy(ui);
    const r = { sent: ok, busyBefore: before, busyAfter: busy(), t: Date.now() };
    send({ type: 'sent', source: source >>> 0, target: target >>> 0, r });
    return r;
  }),
};
send({ type: 'ready', busy: busy() });
