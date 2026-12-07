// creature_attributes_probe.js -- #2212: prove where an appraised creature's six attributes live
// and what the server sent, before the bridge publishes them with the appraisal record.
//
// PASSIVE hooks (Interceptor.attach; prologues checked first, nothing hooked on a mismatch; an
// 'e9' prologue is the bridge's own MinHook detour, which Frida composes with):
//   CreatureAppraisalProfile::UnPack 0x1B7240 thiscall(this, void** cursor, uint size); prologue
//     8B 51 34 55 33 ED (mov edx,[ecx+0x34] -- the enchantment bitfield the size check reads).
//     onEnter decodes the RAW wire words at *cursor: flags, health, max health, then, only under
//     flags & 8 (ACE CreatureProfileFlags.ShowAttributes), strength, endurance, quickness,
//     coordination, focus, self, stamina, mana, max stamina, max mana; under flags & 1 the
//     attribute-highlight word. onLeave reads the unpacked struct (+0x04..+0x34).
//   CM_Examine::SendNotice_SetAppraiseInfo 0x2B05B0 cdecl(iid, AppraisalProfile* info): reads
//     info+0x04 success and the CreatureAppraisalProfile* at info+0x08 -- what the bridge copies.
// ACTIVE, once: CM_Item::Event_Appraise 0x2A94A0 cdecl(iid) (appraise_direct_probe.js proved the
// prototype; prologue 83 EC 0C 53 56 57) on the main thread (a Client::UseTime 0x11FA0 entry
// listener), for TARGET below. Run with run_frida_probe (collect_seconds ~6).
// Also reads retail's placeholder string for an unknown attribute (AttributeInfoRegion::Update
// prints it when CreatureAppraisalProfile::InqAttribute returns 0, i.e. the value is 0).
'use strict';
const m = Process.getModuleByName('acclient.exe');
const TARGET = 0x8000228A; // the creature to appraise (edit per run; a Drudge Skulker made with @create)
const HOOKS = {
  UnPack: { rva: 0x1B7240, bytes: '8b 51 34 55 33 ed' },
  SetAppraiseInfo: { rva: 0x2B05B0, bytes: '' },
  EventAppraise: { rva: 0x2A94A0, bytes: '83 ec 0c 53 56 57' },
  UseTime: { rva: 0x11FA0, bytes: '56 8b f1' },
};
function hex(bytes) {
  return Array.from(new Uint8Array(bytes)).map((x) => ('0' + x.toString(16)).slice(-2)).join(' ');
}
let ok = true;
const layout = {};
for (const k of Object.keys(HOOKS)) {
  const bytes = hex(m.base.add(HOOKS[k].rva).readByteArray(8));
  const match = (HOOKS[k].bytes && bytes.startsWith(HOOKS[k].bytes)) || bytes.startsWith('e9 ');
  layout[k] = { bytes, match };
  ok = ok && match;
}
let placeholder = null;
try { placeholder = m.base.add(0x3B2014).readUtf16String(8); } catch (e) { placeholder = 'err'; }
send({ type: 'layout', layout, ok, placeholder });
if (!ok) throw new Error('prologue check failed; hooking nothing');

const ATTR = ['strength', 'endurance', 'quickness', 'coordination', 'focus', 'self'];
const VITAL = ['stamina', 'mana', 'max_stamina', 'max_mana'];
function readStruct(p) {
  const o = {};
  ATTR.forEach((n, i) => { o[n] = p.add(4 + i * 4).readU32(); });
  ['health', 'stamina', 'mana', 'max_health', 'max_stamina', 'max_mana'].forEach((n, i) => {
    o[n] = p.add(0x1C + i * 4).readU32();
  });
  o.enchantment_bitfield = '0x' + (p.add(0x34).readU32() >>> 0).toString(16);
  return o;
}
Interceptor.attach(m.base.add(HOOKS.UnPack.rva), {
  onEnter(args) {
    this.self = this.context.ecx;
    const wire = { size: args[1].toUInt32() };
    try {
      const w = args[0].readPointer();
      const flags = w.readU32() >>> 0;
      wire.flags = '0x' + flags.toString(16);
      wire.health = w.add(4).readU32();
      wire.max_health = w.add(8).readU32();
      let at = 12;
      if (flags & 8) {
        ATTR.concat(VITAL).forEach((n) => { wire[n] = w.add(at).readU32(); at += 4; });
      }
      if (flags & 1) { wire.highlight = '0x' + (w.add(at).readU32() >>> 0).toString(16); }
    } catch (e) { wire.err = '' + e; }
    this.wire = wire;
  },
  onLeave(ret) {
    let unpacked = null;
    try { unpacked = readStruct(this.self); } catch (e) { unpacked = 'err ' + e; }
    send({ type: 'UnPack', ret: ret.toInt32(), wire: this.wire, unpacked });
  },
});
Interceptor.attach(m.base.add(HOOKS.SetAppraiseInfo.rva), {
  onEnter(args) {
    const iid = '0x' + (args[0].toUInt32() >>> 0).toString(16);
    const rec = { iid };
    try {
      const info = args[1];
      rec.success = info.add(4).readS32();
      const c = info.add(8).readPointer();
      rec.creature = c.isNull() ? null : readStruct(c);
    } catch (e) { rec.err = '' + e; }
    send({ type: 'SetAppraiseInfo', rec });
  },
});
const fAppraise = new NativeFunction(m.base.add(HOOKS.EventAppraise.rva), 'uint8', ['uint32'], 'mscdecl');
let done = false;
const listener = Interceptor.attach(m.base.add(HOOKS.UseTime.rva), {
  onEnter() {
    if (done) return;
    done = true;
    let ret = null;
    let err = null;
    try { ret = fAppraise(TARGET >>> 0); } catch (e) { err = '' + e; }
    send({ type: 'appraise', target: '0x' + (TARGET >>> 0).toString(16), ret, err });
    setTimeout(() => listener.detach(), 0);
  },
});
send({ type: 'ready' });
