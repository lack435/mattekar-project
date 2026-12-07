// combat_text_probe.js -- #2023/#2024: which combat lines reach AddTextToScroll, how long the longest
// lines are, and which of them the bridge's hooked combat handlers print themselves.
//
// PASSIVE hooks only (Interceptor.attach). Every address is checked first: either retail's own entry
// (the byte before is padding) or the bridge's MinHook detour (E9 rel32), since the bridge hooks all
// of these; nothing is hooked on a mismatch.
//   ClientSystem::AddTextToScroll                         0x1649F0  thiscall(text, chat_type, toPlugin, windowId)
//   ClientCombatSystem::HandleAttackerNotificationEvent   0x16C160
//   ClientCombatSystem::HandleDefenderNotificationEvent   0x16D670
//   ClientCombatSystem::HandleEvasionAttackerNotification 0x16D4F0
//   ClientCombatSystem::HandleEvasionDefenderNotification 0x16D370
//   ClientCombatSystem::HandleVictimNotificationEvent     0x16D160  (packed, available)
//   ClientCombatSystem::HandlePlayerDeathEvent            0x16D070
//   ClientCommunicationSystem::Handle_..._TextboxString   0x181570
// Each handler keeps a depth counter; every AddTextToScroll line reports the handlers active on the
// thread when it was printed, its caller's return RVA, and its full length.
'use strict';
const m = Process.getModuleByName('acclient.exe');
const TEXT_RVA = 0x1649F0;
const HANDLERS = {
  Attacker: 0x16C160,
  Defender: 0x16D670,
  EvasionAttacker: 0x16D4F0,
  EvasionDefender: 0x16D370,
  VictimNotify: 0x16D160,
  PlayerDeath: 0x16D070,
  TextboxString: 0x181570,
};

function hex(bytes) {
  return Array.from(new Uint8Array(bytes)).map((x) => ('0' + x.toString(16)).slice(-2)).join(' ');
}

function acceptable(rva) {
  const at = m.base.add(rva);
  const before = at.sub(1).readU8();
  const first = at.readU8();
  const padded = before === 0xCC || before === 0x90 || before === 0xC3;
  return first === 0xE9 || (padded && first !== 0xCC && first !== 0x00 && first !== 0x90);
}

let ok = true;
const layout = {};
for (const k of Object.keys(HANDLERS).concat(['AddTextToScroll'])) {
  const rva = k === 'AddTextToScroll' ? TEXT_RVA : HANDLERS[k];
  const good = acceptable(rva);
  layout[k] = { rva: '0x' + rva.toString(16), bytes: hex(m.base.add(rva).readByteArray(8)), good };
  ok = ok && good;
}
send({ type: 'layout', layout, ok });
if (!ok) throw new Error('entry check failed; hooking nothing');

const depth = {};
for (const k of Object.keys(HANDLERS)) depth[k] = 0;
function active() {
  return Object.keys(depth).filter((k) => depth[k] > 0);
}
function rva(p) {
  return '0x' + p.sub(m.base).toString(16);
}

// #2097: the attacker/defender handlers' critical flag and their __int64 attack-conditions word
// (thiscall stack args; Attacker [5]=critical [6..7]=conditions, Defender [6]=critical [7..8]=conditions,
// the same indices ui_events_probe.js reads).
function u32(arg) {
  return arg.toUInt32() >>> 0;
}
function conditionsOf(k, args) {
  if (k === 'Attacker') {
    return { critical: u32(args[5]), conditions: u32(args[6]), conditionsHigh: u32(args[7]) };
  }
  if (k === 'Defender') {
    return { critical: u32(args[6]), conditions: u32(args[7]), conditionsHigh: u32(args[8]) };
  }
  return null;
}

for (const k of Object.keys(HANDLERS)) {
  Interceptor.attach(m.base.add(HANDLERS[k]), {
    onEnter(args) {
      depth[k]++;
      const msg = { type: 'enter', handler: k, ret: rva(this.returnAddress), tid: Process.getCurrentThreadId(),
        outer: active().filter((x) => x !== k) };
      try {
        const c = conditionsOf(k, args);
        if (c) Object.assign(msg, c);
      } catch (e) {
        msg.conditionsError = String(e);
      }
      send(msg);
    },
    onLeave() { depth[k]--; },
  });
}

Interceptor.attach(m.base.add(TEXT_RVA), {
  onEnter(args) {
    const chatType = args[1].toUInt32() >>> 0;
    let text = '';
    try { text = args[0].readPointer().readUtf16String(8192) || ''; } catch (e) { text = 'err ' + e; }
    const msg = { type: 'text', chatType: '0x' + chatType.toString(16), ret: rva(this.returnAddress),
      tid: Process.getCurrentThreadId(), inside: active(), length: text.length,
      head: text.slice(0, 160), tail: text.length > 160 ? text.slice(-60) : '' };
    if (chatType === 0x06 || chatType === 0x15 || chatType === 0x16 || chatType === 0x00) {
      msg.stack = Thread.backtrace(this.context, Backtracer.ACCURATE).slice(0, 5)
        .map((p) => (p.compare(m.base) >= 0 && p.compare(m.base.add(m.size)) < 0 ? rva(p) : p.toString()));
    }
    send(msg);
  },
});
send({ type: 'ready' });
