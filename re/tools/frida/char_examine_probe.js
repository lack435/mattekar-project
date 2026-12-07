// char_examine_probe.js -- what retail's player and creature examine panels write (#3804).
//
// Examines each iid in TARGETS (ClientUISystem::ExamineObject on the EndScene thread) and reports,
// while CharExamineUI::SetAppraiseInfo (0x4B4EF0), CreatureExamineUI::SetAppraiseInfo (0x4B4690)
// or BasicCreatureExamineUI::SetAppraiseInfo (0x4B4610) runs, every UIElement_Text::SetText
// (0x46A740) and every BasicCreatureExamineUI::AddLineToMiscInfo (0x4ABF30; thiscall(this,
// PStringBase<ushort>* label, PStringBase<ushort>* value, int flag), `ret 0xC`). The panel's text
// elements are reported on entry so each SetText can be matched to its field. Read-only: none of
// these functions is hooked by the bridge (it owns 0x2B05B0, which this probe leaves alone).
//
//   run_frida_probe(script_name="char_examine_probe.js", collect_seconds=12)
//   Edit TARGETS first (the player's own iid examines your character).
'use strict';

const TARGETS = [0x50000036, 0x80000433];

const m = Process.getModuleByName('acclient.exe');
const B = m.base;
function va(a) { return B.add(a - 0x400000); }
function vaOut(p) { return '0x' + p.sub(B).add(0x400000).toString(16); }
function wstr(p) {
  try { const b = p.readPointer(); return b.isNull() ? null : b.readUtf16String(); } catch (e) { return '<err>'; }
}

const GET_UISYSTEM = 0x164D30;   // cdecl -> ClientUISystem*
const EXAMINE_OBJECT = 0x1657B0; // thiscall(this, uint iid)
const fGetUISystem = new NativeFunction(B.add(GET_UISYSTEM), 'pointer', [], 'mscdecl');
const fExamine = new NativeFunction(B.add(EXAMINE_OBJECT), 'void', ['pointer', 'uint32'], 'thiscall');

let depth = 0;
function fill(addr, name, fields) {
  Interceptor.attach(va(addr), {
    onEnter(args) {
      depth++;
      const self = this.context.ecx;
      const o = { ev: 'enter', fn: name, self: self.toString(), tid: Process.getCurrentThreadId() };
      // The callers: whether the fill runs inside CM_Examine::SendNotice_SetAppraiseInfo (0x6B05B0).
      o.callers = Thread.backtrace(this.context, Backtracer.ACCURATE).slice(0, 8).map(vaOut);
      o.fields = {};
      for (const k in fields) {
        try { o.fields[k] = self.add(fields[k]).readPointer().toString(); } catch (e) { o.fields[k] = '<err>'; }
      }
      send(o);
    },
    onLeave() { depth--; send({ ev: 'leave', fn: name }); },
  });
}
fill(0x4B4EF0, 'char', { misc: 0x8C, heritage: 0x90, profession: 0x94, pk: 0x98, allegiance: 0x9C, owner: 0x70 });
fill(0x4B4690, 'creature', { misc: 0x8C });
fill(0x4B4610, 'basic', { misc: 0x8C });

Interceptor.attach(va(0x4ABF30), {
  onEnter(args) {
    send({ ev: 'misc', depth: depth, self: this.context.ecx.toString(), label: wstr(args[0]), value: wstr(args[1]),
           flag: args[2].toInt32(), ret: vaOut(this.returnAddress) });
  },
});
Interceptor.attach(va(0x46A740), {
  onEnter(args) {
    if (depth > 0) send({ ev: 'settext', el: this.context.ecx.toString(), text: wstr(args[0]), ret: vaOut(this.returnAddress) });
  },
});

// #include _endscene.js
let pending = TARGETS.slice();
let frame = 0;
try {
  const es = resolveEndScene();
  Interceptor.attach(es, {
    onEnter() {
      frame++;
      if (pending.length && frame % 120 === 0) {
        const iid = pending.shift();
        try {
          const ui = fGetUISystem();
          if (!ui.isNull()) { fExamine(ui, iid >>> 0); send({ ev: 'examine', iid: '0x' + iid.toString(16) }); }
        } catch (e) { send({ ev: 'examine-error', error: String(e) }); }
      }
    },
  });
  send({ ev: 'ready', endScene: es.toString() });
} catch (e) {
  send({ ev: 'no-pump', error: String(e && e.message ? e.message : e) });
}
