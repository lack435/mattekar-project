// emote_sender_probe.js -- #2330: prove that retail's emote handler carries the actor's id and name,
// and that the 0x0C line it prints is nested inside it on the same thread, so the bridge can pair them.
//
// PASSIVE hooks only (Interceptor.attach; both prologues checked first, nothing hooked on a
// mismatch; an 'e9' prologue is the bridge's own MinHook detour, which Frida composes with):
//   ClientCommunicationSystem::Handle_Communication__HearEmote 0x17D9B0 thiscall(this, uint32 sender
//     id, AC1Legacy::PStringBase<char>* sender name, AC1Legacy::PStringBase<char>* text) (static:
//     ret 0x0C); prologue 83 EC 20 8B 44 24 24 (sub esp,20h; mov eax,[esp+24h] -- word 0 -- then
//     CanHear(this, id, 0x0C))
//   ClientSystem::AddTextToScroll 0x1649F0 thiscall(this, PStringBase<ushort>* text, uint chat_type,
//     bool toPlugin, uint windowId), ret 0x10; prologue 81 EC 48 09 00 00
// An AC1Legacy::PStringBase<char> is one word pointing at its ref buffer; the text is at +0x14.
// Run it with run_frida_probe (collect_seconds 8): it types an emote itself (bottom).
'use strict';
const m = Process.getModuleByName('acclient.exe');
const HOOKS = {
  HearEmote: { rva: 0x17D9B0, bytes: '83 ec 20 8b 44 24 24' },
  AddTextToScroll: { rva: 0x1649F0, bytes: '81 ec 48 09 00 00' },
};
function hex(bytes) {
  return Array.from(new Uint8Array(bytes)).map((x) => ('0' + x.toString(16)).slice(-2)).join(' ');
}
let ok = true;
const layout = {};
for (const k of Object.keys(HOOKS)) {
  const bytes = hex(m.base.add(HOOKS[k].rva).readByteArray(8));
  const match = bytes.startsWith(HOOKS[k].bytes) || bytes.startsWith('e9 ');
  layout[k] = { bytes, match };
  ok = ok && match;
}
send({ type: 'layout', layout, ok });
if (!ok) throw new Error('prologue check failed; hooking nothing');

// Live: the buffer is {vtable, refcount, length incl. NUL, capacity, hash 0xFFFFFFFF} then the text.
function legacy(p) {
  try {
    const buffer = p.readPointer();
    return { text: buffer.add(0x14).readCString(), length: buffer.add(8).readU32() };
  } catch (e) { return { err: '' + e }; }
}
const emoteByThread = {};
Interceptor.attach(m.base.add(HOOKS.HearEmote.rva), {
  onEnter(args) {
    const tid = Process.getCurrentThreadId();
    const rec = {
      tid, ret: '0x' + this.returnAddress.sub(m.base).toString(16),
      senderIid: '0x' + (args[0].toUInt32() >>> 0).toString(16), sender: legacy(args[1]), text: legacy(args[2]),
      lines: [],
    };
    (emoteByThread[tid] = emoteByThread[tid] || []).push(rec);
    this.tid = tid;
    this.esp = this.context.esp;
  },
  onLeave() {
    const rec = emoteByThread[this.tid].pop();
    rec.espDelta = this.context.esp.sub(this.esp).toInt32();
    send({ type: 'HearEmote', rec });
  },
});
Interceptor.attach(m.base.add(HOOKS.AddTextToScroll.rva), {
  onEnter(args) {
    const tid = Process.getCurrentThreadId();
    let text = null;
    try { text = args[0].readPointer().readUtf16String(300); } catch (e) { text = 'err'; }
    const line = { tid, ret: '0x' + this.returnAddress.sub(m.base).toString(16),
      chatType: '0x' + (args[1].toUInt32() >>> 0).toString(16), text };
    const own = emoteByThread[tid];
    if (own && own.length) {
      own[own.length - 1].lines.push(line);
    } else {
      send({ type: 'AddTextToScroll.outside', line });
    }
  },
});
// ACTIVE: type the emote on the main thread (Client::UseTime pump 0x11FA0) through OnChatCommand
// 0x1821A0, as room_sender_probe.js does. The echo comes back from the server on a later frame.
const COMMANDS = ['/e waves at probe2330'];
const fGetComm = new NativeFunction(m.base.add(0x16F230), 'pointer', [], 'mscdecl');
const fOnChatCommand = new NativeFunction(m.base.add(0x1821A0), 'int', ['pointer', 'pointer', 'int'], 'thiscall');
const fPStringCtorW = new NativeFunction(m.base.add(0x002730), 'void', ['pointer', 'pointer'], 'thiscall');
const fPStringDtorW = new NativeFunction(m.base.add(0x0011B0), 'void', ['pointer'], 'thiscall');
const pending = [];
Interceptor.attach(m.base.add(0x11FA0), { onEnter() {
  while (pending.length) {
    const text = pending.shift();
    try {
      const ccs = fGetComm();
      if (ccs.isNull()) { send({ type: 'sent', text, err: 'no communication system' }); continue; }
      const wide = Memory.allocUtf16String(text);
      const pstr = Memory.alloc(Process.pointerSize);
      pstr.writePointer(NULL);
      fPStringCtorW(pstr, wide);
      let ret = 0;
      try { ret = fOnChatCommand(ccs, pstr, 0) | 0; } finally { fPStringDtorW(pstr); }
      send({ type: 'sent', text, ret, tid: Process.getCurrentThreadId() });
    } catch (e) { send({ type: 'sent', text, err: '' + e }); }
  }
} });
COMMANDS.forEach((text, index) => setTimeout(() => pending.push(text), 1500 + index * 3000));
send({ type: 'ready' });
