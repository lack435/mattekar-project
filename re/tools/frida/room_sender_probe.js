// room_sender_probe.js -- #2261: prove where a room line's real sender id comes from and how the
// bridge can pair it with the AddTextToScroll line OnSendToRoom prints.
//
// PASSIVE hooks only (Interceptor.attach; both prologues checked first, nothing hooked on a
// mismatch; an 'e9' prologue is the bridge's own MinHook detour, which Frida composes with):
//   gmCCommunicationSystem::uiChatInterfaceProvider::OnSendToRoom 0x18B3C0 thiscall, six stack
//     words (provider, room id, wchar* sender, wchar* text, 0x0C, uint32* sender id), ret 0x18;
//     prologue 83 EC 1C 8B 4C 24 34
//   ClientSystem::AddTextToScroll 0x1649F0 thiscall(this, PStringBase<ushort>* text, uint chat_type,
//     bool toPlugin, uint windowId), ret 0x10; prologue 81 EC 48 09 00 00
// For every OnSendToRoom call: the thread, the decoded words, the iid word 5 points at, and each
// AddTextToScroll line printed while it is on the stack of the SAME thread (with the line's
// <Tell:...> tags), plus any AddTextToScroll on another thread meanwhile. Run it with
// run_frida_probe (collect_seconds 14): it also types three room lines itself (bottom), because the
// MCP tools run one at a time and a send_command could not land while the probe collects.
'use strict';
const m = Process.getModuleByName('acclient.exe');
const HOOKS = {
  OnSendToRoom: { rva: 0x18B3C0, bytes: '83 ec 1c 8b 4c 24 34' },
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

function utf16(p) {
  try { return p.isNull() ? null : p.readUtf16String(200); } catch (e) { return 'err'; }
}
function tellTags(text) {
  const out = [];
  if (typeof text !== 'string') return out;
  const re = /<Tell:([^:>]*):([^:>]*):([^>]*)>([^<]*)<\\Tell>/g;
  let mm;
  while ((mm = re.exec(text)) !== null) out.push({ kind: mm[1], id: mm[2], name: mm[3], shown: mm[4] });
  return out;
}

const roomByThread = {}; // tid -> stack of open OnSendToRoom records
Interceptor.attach(m.base.add(HOOKS.OnSendToRoom.rva), {
  onEnter(args) {
    const tid = Process.getCurrentThreadId();
    let senderIid = null;
    try { senderIid = '0x' + (args[5].readU32() >>> 0).toString(16); } catch (e) { senderIid = 'err'; }
    const rec = {
      tid, ret: '0x' + this.returnAddress.sub(m.base).toString(16), ecx: this.context.ecx.toString(),
      provider: args[0].toString(), room: '0x' + (args[1].toUInt32() >>> 0).toString(16),
      sender: utf16(args[2]), text: utf16(args[3]), w4: '0x' + (args[4].toUInt32() >>> 0).toString(16),
      w5: args[5].toString(), senderIid, lines: [],
    };
    (roomByThread[tid] = roomByThread[tid] || []).push(rec);
    this.tid = tid;
    this.esp = this.context.esp;
  },
  onLeave() {
    const rec = roomByThread[this.tid].pop();
    rec.espDelta = this.context.esp.sub(this.esp).toInt32();
    rec.depthAfter = roomByThread[this.tid].length;
    send({ type: 'OnSendToRoom', rec });
  },
});
Interceptor.attach(m.base.add(HOOKS.AddTextToScroll.rva), {
  onEnter(args) {
    const tid = Process.getCurrentThreadId();
    let text = null;
    try { text = args[0].readPointer().readUtf16String(300); } catch (e) { text = 'err'; }
    const line = { tid, ret: '0x' + this.returnAddress.sub(m.base).toString(16),
      chatType: '0x' + (args[1].toUInt32() >>> 0).toString(16), text, tags: tellTags(text) };
    const own = roomByThread[tid];
    if (own && own.length) {
      own[own.length - 1].lines.push(line);
    } else {
      const otherOpen = Object.keys(roomByThread).filter((t) => roomByThread[t].length).length;
      send({ type: 'AddTextToScroll.outside', line, otherThreadsInRoom: otherOpen });
    }
  },
});
// ACTIVE, optional: the probe types its own room lines on the main thread (the Client::UseTime pump
// 0x11FA0, screen_text_probe.js precedent) through ClientCommunicationSystem::OnChatCommand 0x1821A0
// (audio_p0_identity.js), so the lines arrive while the passive hooks are attached. The echo comes
// back from the server on a later frame, outside this call.
const COMMANDS = ['/general probe2261 general', '/trade probe2261 trade', '/a probe2261 allegiance'];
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
