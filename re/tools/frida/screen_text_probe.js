// screen_text_probe.js -- F6b: prove the client's one text sink and the inventory refusal code path.
//
// PASSIVE hooks only (Interceptor.attach; every address prologue-checked first, nothing hooked on
// a mismatch):
//   ClientSystem::AddTextToScroll              0x1649F0  thiscall(this, PStringBase<ushort>* text,
//                                                          uint chat_type, bool toPlugin, uint windowId)
//                                                          ret 0x10; prologue 81 EC 48 09 00 00
//   ClientCommunicationSystem::HandleFailureEvent 0x172760 thiscall(this, uint code, ...)
//   ACCWeenieObject::ServerSaysAttemptFailed   0x18F910  thiscall(this, uint code, uint flag), ret 8
//   ECM_Item::SendNotice_ServerSaysAttemptFailed 0x293860 (iid)
// UIQueueManager::ProcessNetBlobData handles InventoryServerSaveFailed (game event 0x00A0) at
// 0x15C00F..0x15C0B7: iid (or the pending request's iid) -> ServerSaysAttemptFailed(code, 1), then
// HandleFailureEvent(code, "") unless the code is one of seven silent ones.
// P4-8b (#2226) adds a passive attach on
//   gmCCommunicationSystem::uiChatInterfaceProvider::OnSendToRoom 0x18B3C0 thiscall, six stack
//                                                          words, ret 0x18; prologue 83 EC 1C 8B 4C 24 34
// (the TurbineChat room receive path; its AddTextToScroll call returns to 0x18B55B) and reports the
// <Tell:...> link tags each AddTextToScroll line carries.
'use strict';
const m = Process.getModuleByName('acclient.exe');
const HOOKS = {
  AddTextToScroll: { rva: 0x1649F0, bytes: '81 ec 48 09 00 00' },
  HandleFailureEvent: { rva: 0x172760, bytes: '81 ec cc 03 00 00' },
  ServerSaysAttemptFailed: { rva: 0x18F910, bytes: '81 ec b4 00 00 00' },
  SendNoticeAttemptFailed: { rva: 0x293860, bytes: null },
  OnSendToRoom: { rva: 0x18B3C0, bytes: '83 ec 1c 8b 4c 24 34' },
};

function hex(bytes) {
  return Array.from(new Uint8Array(bytes)).map((x) => ('0' + x.toString(16)).slice(-2)).join(' ');
}

function firstRet(rva) {
  let p = m.base.add(rva);
  for (let i = 0; i < 4000; i++) {
    const ins = Instruction.parse(p);
    if (ins.mnemonic === 'ret') return ins.toString() + ' @0x' + p.sub(m.base).toString(16);
    p = ins.next;
  }
  return null;
}

function looksLikeEntry(rva) {
  const at = m.base.add(rva);
  const before = at.sub(1).readU8();
  const first = at.readU8();
  return (before === 0xCC || before === 0x90 || before === 0xC3) &&
    first !== 0xCC && first !== 0x00 && first !== 0x90;
}

let ok = true;
const layout = {};
for (const k of Object.keys(HOOKS)) {
  const h = HOOKS[k];
  const bytes = hex(m.base.add(h.rva).readByteArray(12));
  const entry = looksLikeEntry(h.rva);
  // 'e9' is the bridge's own MinHook detour over the same entry; Frida composes with it.
  const match = h.bytes === null || bytes.startsWith(h.bytes) || bytes.startsWith('e9 ');
  layout[k] = { rva: '0x' + h.rva.toString(16), bytes, entry, match, ret: firstRet(h.rva) };
  ok = ok && entry && match;
}
send({ type: 'layout', layout, ok });
if (!ok) throw new Error('prologue check failed; hooking nothing');

// Nonlegacy PStringBase<ushort>: one pointer. Try the pointer as the text, and as a PSRefBuffer.
function wide(pstr) {
  const out = {};
  try {
    const p = pstr.readPointer();
    out.ptr = p.toString();
    try { out.direct = p.readUtf16String(300); } catch (e) { out.direct = 'err'; }
    try { out.header = p.add(0x14).readUtf16String(300); } catch (e) { out.header = 'err'; }
  } catch (e) { out.err = '' + e; }
  return out;
}

// Every <Tell:KIND:ID:NAME>shown<\Tell> tag in a line, as the client wrote it.
function tellTags(text) {
  const out = [];
  if (typeof text !== 'string') return out;
  const re = /<Tell:([^:>]*):([^:>]*):([^>]*)>([^<]*)<\\Tell>/g;
  let mm;
  while ((mm = re.exec(text)) !== null) out.push({ kind: mm[1], id: mm[2], name: mm[3], shown: mm[4] });
  return out;
}

// One stack word, read every way a room argument could plausibly be shaped.
function word(arg) {
  const out = { u32: '0x' + (arg.toUInt32() >>> 0).toString(16) };
  try {
    const p = arg.readPointer();
    out.deref = p.toString();
    try { out.utf16 = p.readUtf16String(120); } catch (e) { /* not a wide string */ }
    try { out.legacy = p.add(0x14).readCString(120); } catch (e) { /* not a PSRefBuffer */ }
    try { out.wideHeader = p.add(0x14).readUtf16String(120); } catch (e) { /* not a wide PSRefBuffer */ }
  } catch (e) { /* not a pointer */ }
  return out;
}

let roomDepth = 0;
Interceptor.attach(m.base.add(HOOKS.OnSendToRoom.rva), {
  onEnter(args) {
    roomDepth++;
    const words = [];
    for (let i = 0; i < 6; i++) words.push(word(args[i]));
    send({ type: 'OnSendToRoom', t: Date.now(), ret: this.returnAddress.sub(m.base).toString(),
      ecx: this.context.ecx.toString(), words });
    this.esp = this.context.esp;
  },
  onLeave() {
    roomDepth--;
    send({ type: 'OnSendToRoom.leave', espDelta: this.context.esp.sub(this.esp).toInt32() });
  },
});

let saDepth = 0;
Interceptor.attach(m.base.add(HOOKS.AddTextToScroll.rva), {
  onEnter(args) {
    send({ type: 'AddTextToScroll', t: Date.now(), tid: Process.getCurrentThreadId(),
      ret: this.returnAddress.sub(m.base).toString(), chatType: '0x' + (args[1].toUInt32() >>> 0).toString(16),
      toPlugin: args[2].toUInt32() & 0xff, windowId: '0x' + (args[3].toUInt32() >>> 0).toString(16),
      text: wide(args[0]), tags: tellTags(wide(args[0]).direct), saDepth, roomDepth });
    this.esp = this.context.esp;
  },
  onLeave() { send({ type: 'AddTextToScroll.leave', espDelta: this.context.esp.sub(this.esp).toInt32() }); },
});
Interceptor.attach(m.base.add(HOOKS.HandleFailureEvent.rva), {
  onEnter(args) {
    send({ type: 'HandleFailureEvent', t: Date.now(), ret: this.returnAddress.sub(m.base).toString(),
      code: '0x' + (args[0].toUInt32() >>> 0).toString(16), saDepth });
  },
});
Interceptor.attach(m.base.add(HOOKS.ServerSaysAttemptFailed.rva), {
  onEnter(args) {
    saDepth++;
    send({ type: 'ServerSaysAttemptFailed', t: Date.now(), tid: Process.getCurrentThreadId(),
      ret: this.returnAddress.sub(m.base).toString(), code: '0x' + (args[0].toUInt32() >>> 0).toString(16),
      flag: args[1].toUInt32() >>> 0, self: this.context.ecx.toString() });
  },
  onLeave() { saDepth--; },
});
Interceptor.attach(m.base.add(HOOKS.SendNoticeAttemptFailed.rva), {
  onEnter(args) {
    send({ type: 'SendNoticeAttemptFailed', t: Date.now(), ret: this.returnAddress.sub(m.base).toString(),
      a0: '0x' + (args[0].toUInt32() >>> 0).toString(16), ecx: this.context.ecx.toString(), saDepth });
  },
});
// ACTIVE exports, on the main thread (Client::UseTime pump, use_done_probe.js precedent):
//   use(source, target): CM_Inventory::Event_UseWithTargetEvent 0x2AD3E0 + IncrementBusyCount, as
//     retail's ItemHolder::TargetAcquired tail does (a kit on self at full health).
//   wear(iid): CPlayerSystem::AutoWear 0x160F30 thiscall(this, iid, int* alreadyWorn, quiet=0), the
//     paper doll's wear path (an equip the server refuses with InventoryServerSaveFailed).
const fUseWithTarget = new NativeFunction(m.base.add(0x2AD3E0), 'bool', ['uint32', 'uint32'], 'mscdecl');
const fGetUi = new NativeFunction(m.base.add(0x164D30), 'pointer', [], 'mscdecl');
const fIncBusy = new NativeFunction(m.base.add(0x165610), 'void', ['pointer'], 'thiscall');
const fAutoWear = new NativeFunction(m.base.add(0x160F30), 'bool', ['pointer', 'uint32', 'pointer', 'int'], 'thiscall');
const fAutoWield = new NativeFunction(m.base.add(0x1617D0), 'bool',
  ['pointer', 'uint32', 'uint32', 'int', 'int', 'int', 'int'], 'thiscall');
const G_PLAYER_SYSTEM = 0x47119C;
const g_pending = [];
Interceptor.attach(m.base.add(0x11FA0), { onEnter() { while (g_pending.length) { const j = g_pending.shift();
  try { j(); } catch (e) { send({ type: 'callerr', msg: '' + e }); } } } });
function onMain(fn) { return new Promise((res) => { g_pending.push(() => res(fn())); }); }

rpc.exports = {
  use: (source, target) => onMain(() => {
    const ok = fUseWithTarget(source >>> 0, target >>> 0);
    const ui = fGetUi();
    if (!ui.isNull()) fIncBusy(ui);
    send({ type: 'sent.use', source: source >>> 0, target: target >>> 0, ok });
    return ok;
  }),
  wear: (iid) => onMain(() => {
    const ps = m.base.add(G_PLAYER_SYSTEM).readPointer();
    if (ps.isNull()) return 'no player system';
    const worn = Memory.alloc(4);
    worn.writeU32(0);
    const ok = fAutoWear(ps, iid >>> 0, worn, 0);
    send({ type: 'sent.wear', iid: iid >>> 0, ok, alreadyWorn: worn.readU32() });
    return ok;
  }),
  // wield(iid, side): CPlayerSystem::AutoWield 0x1617D0 thiscall(this, iid, side, quiet=0, unblock=1,
  //   autoSort=0, retry=0), the doll's path for a non-wear slot (side 1 left, 2 right).
  wield: (iid, side) => onMain(() => {
    const ps = m.base.add(G_PLAYER_SYSTEM).readPointer();
    if (ps.isNull()) return 'no player system';
    const ok = fAutoWield(ps, iid >>> 0, side >>> 0, 0, 1, 0, 0);
    send({ type: 'sent.wield', iid: iid >>> 0, side, ok });
    return ok;
  }),
};
send({ type: 'ready' });
