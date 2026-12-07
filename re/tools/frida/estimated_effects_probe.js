// estimated_effects_probe.js -- #2345 S0: what a landed (or resisted) spell plays on its target, and
// when, beside the Magic line that names it.
//
// PASSIVE hooks only (Interceptor.attach). Each entry is checked first: retail's own bytes (the byte
// before is padding) or the bridge's MinHook detour (E9 rel32); nothing is hooked on a mismatch.
//   SmartBox::HandlePlayScriptType   0x520B0  thiscall(this; NetBlob*, uint object_id, PScriptType,
//                                             float speed) -> NetBlobProcessedStatus, ret 0x10
//                                             (re/offsets/chat.md "Spell hits and their projectiles")
//   ClientSystem::AddTextToScroll    0x1649F0 thiscall(PStringBase<ushort>* text, chat_type, ...)
// Every record carries a shared sequence number and a millisecond clock, so a script and the line that
// names its spell can be ordered. A script whose return is NETBLOB_QUEUED (4) is the client parking a
// blob for an object it does not know yet; the same blob is handled again later (replayed).
//
// The probe also casts: run_frida_probe holds the MCP session for the whole collection window, so the
// casts ride the probe. CASTS is the plan (edit TARGET and the list per run); each step calls
//   ClientMagicSystem::FreeHandsAndCastSpell 0x167C90  thiscall(ClientMagicSystem*; uint spell,
//                                                      uint target)   (static analysis)
// on the singleton at 0x47144C, from the EndScene listener (the render thread). It sends the cast
// order and raises the UI busy count that the server's UseDone lowers again. NEVER call the raw leaf
// CM_Magic::Event_CastTargetedSpell (0x2A3E60) here: it skips that increment, so every answered cast
// drives the busy count below zero and pins the busy cursor (re/offsets/magic-cast.md); the first
// runs of this probe did exactly that (-20 after 20 casts). The player must stand in a SETTLED
// magic stance first. Run with collect_seconds a few seconds past the last step.
'use strict';

// #include _endscene.js

const m = Process.getModuleByName('acclient.exe');
const PLAY_SCRIPT_TYPE_RVA = 0x520B0;
const TEXT_RVA = 0x1649F0;
const FREE_HANDS_AND_CAST_RVA = 0x167C90;
const FREE_HANDS_AND_CAST_PROLOGUE = 'a1 58 da 83 00';
const MAGIC_SYSTEM_RVA = 0x47144C;   // ClientMagicSystem* singleton
const UI_SYSTEM_RVA = 0x471354;      // ClientUISystem*; m_cBusy at +0x14 (reported, never written)
const PLAYER = 0x50000016;   // +Rethree
const TARGET = 0x80002EF0;   // a fresh spawned Drudge Skulker (edit per run; @create'd ones rot in 5 min)
const RESISTER = 0x800035A2; // a Drudge Skulker given @modifyskill MagicDefense 2000
// Runs on 2026-10-05 used three plans: (1) Fire Vulnerability Other I/III/VI/VIII + Imperil Other
// I/VI on one drudge; (2) Fire Vulnerability Other II/IV/V, III onto V, Nullify Life Magic Other,
// Fire Vulnerability Other I on RESISTER, Strength Self VI; (3) the one below (levels VII/VIII).
const CASTS = [
  { at_ms: 1500, target: TARGET, spell: 0x0898, name: 'Light Weapon Ineptitude Other VII' },
  { at_ms: 6500, target: TARGET, spell: 0x10D8, name: 'Incantation of Imperil Other' },
  { at_ms: 11500, target: TARGET, spell: 0x1181, name: 'Incantation of Fire Vulnerability Other' },
];
const NETBLOB_QUEUED = 4;
// Magic (7) and spellcasting (0x11) lines, plus the refusal type (0x1A) a failed cast may print.
const LINE_TYPES = [0x07, 0x11, 0x1A];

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

const layout = {};
let ok = true;
for (const [name, rva] of [['HandlePlayScriptType', PLAY_SCRIPT_TYPE_RVA], ['AddTextToScroll', TEXT_RVA]]) {
  const good = acceptable(rva);
  layout[name] = { rva: '0x' + rva.toString(16), bytes: hex(m.base.add(rva).readByteArray(8)), good };
  ok = ok && good;
}
send({ type: 'layout', layout, ok });
if (!ok) throw new Error('entry check failed; hooking nothing');

let sequence = 0;
const start = Date.now();
function stamp() {
  sequence += 1;
  return { seq: sequence, ms: Date.now() - start };
}

const floatView = new DataView(new ArrayBuffer(4));
function asFloat(arg) {
  floatView.setUint32(0, arg.toUInt32() >>> 0, true);
  return Math.round(floatView.getFloat32(0, true) * 10000) / 10000;
}

const blobsSeen = {};
Interceptor.attach(m.base.add(PLAY_SCRIPT_TYPE_RVA), {
  onEnter(args) {
    const blob = args[0].toString();
    this.record = Object.assign(stamp(), {
      type: 'script',
      blob,
      replay: blobsSeen[blob] === true,
      objectId: '0x' + (args[1].toUInt32() >>> 0).toString(16),
      scriptType: args[2].toInt32(),
      speed: asFloat(args[3]),
    });
  },
  onLeave(result) {
    const record = this.record;
    record.result = result.toUInt32() >>> 0;
    record.queued = record.result === NETBLOB_QUEUED;
    if (record.queued) {
      blobsSeen[record.blob] = true;
    } else {
      delete blobsSeen[record.blob];
    }
    send(record);
  },
});

Interceptor.attach(m.base.add(TEXT_RVA), {
  onEnter(args) {
    const chatType = args[1].toUInt32() >>> 0;
    if (LINE_TYPES.indexOf(chatType) < 0) {
      return;
    }
    let text = '';
    try { text = args[0].readPointer().readUtf16String(512) || ''; } catch (e) { text = 'err ' + e; }
    send(Object.assign(stamp(), { type: 'line', chatType: '0x' + chatType.toString(16), text: text.slice(0, 200) }));
  },
});

function busyCount() {
  try {
    const ui = m.base.add(UI_SYSTEM_RVA).readPointer();
    return ui.isNull() ? null : ui.add(0x14).readS32();
  } catch (e) {
    return null;
  }
}

const castBytes = hex(m.base.add(FREE_HANDS_AND_CAST_RVA).readByteArray(5));
if (CASTS.length > 0 && castBytes !== FREE_HANDS_AND_CAST_PROLOGUE) {
  send({ type: 'error', error: 'FreeHandsAndCastSpell prologue ' + castBytes + '; casting nothing' });
} else if (CASTS.length > 0) {
  const freeHandsAndCast = new NativeFunction(m.base.add(FREE_HANDS_AND_CAST_RVA), 'void',
    ['pointer', 'uint32', 'uint32'], 'thiscall');
  send({ type: 'busy', when: 'start', busy: busyCount() });
  let nextCast = 0;
  try {
    Interceptor.attach(resolveEndScene(), {
      onEnter() {
        if (nextCast >= CASTS.length || Date.now() - start < CASTS[nextCast].at_ms) {
          return;
        }
        const step = CASTS[nextCast++];
        let sent = true;
        try {
          const magicSystem = m.base.add(MAGIC_SYSTEM_RVA).readPointer();
          if (magicSystem.isNull()) {
            sent = 'no magic system';
          } else {
            freeHandsAndCast(magicSystem, step.spell, step.target >>> 0);
          }
        } catch (e) {
          sent = 'err ' + e;
        }
        send(Object.assign(stamp(), { type: 'cast', spell: '0x' + step.spell.toString(16), name: step.name,
          target: '0x' + (step.target >>> 0).toString(16), self: step.target === PLAYER, sent,
          busy: busyCount() }));
      },
    });
  } catch (e) {
    send({ type: 'error', error: 'EndScene: ' + e });
  }
}
send({ type: 'ready' });
