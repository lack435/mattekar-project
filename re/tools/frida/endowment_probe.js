// Staged proof for retail's spell-bar endowment (issue #3209): the icon gmSpellcastingUI shows for
// a wielded caster's built-in spell (pwd._spellID), selected per tab and cast with
// ItemHolder::UseObject(item, 1, 1).
//
// Run through the ac-bridge `run_frida_probe` MCP tool with a caster that has a spell wielded and
// the character in magic stance. Each stage makes ONE native call on the render thread (an
// EndScene entry listener), then reads the endowment fields and the open submenu back. An
// observe-only listener on ItemHolder::UseObject reports the arguments a cast passes.
//
// MODE 'select' (default): refresh, select the endowment as retail's click does, select a spell,
// select the endowment again. MODE 'cast': refresh, select the endowment, gmSpellcastingUI::Cast.
//
// Results are recorded in re/offsets/action-bar.md ("Endowment").
'use strict';

const MODE = 'select';

// #include _endscene.js

const B = Process.getModuleByName('acclient.exe').base;

const RVA_UPDATE_ENDOWMENT = 0x0C6D10;  // gmSpellcastingUI::UpdateEndowmentIcon
const RVA_UPDATE_TOOLTIP = 0x0C7620;    // gmSpellcastingUI::UpdateCastButtonTooltip
const RVA_SET_SELECTED = 0x0C66F0;      // SpellCastSubMenu::SetSelected
const RVA_CAST = 0x0C6C40;              // gmSpellcastingUI::Cast
const RVA_USE_OBJECT = 0x1898B0;        // ItemHolder::UseObject (cdecl iid, targeted, skipWornCheck)

const PROLOGUES = {
  update_endowment: [RVA_UPDATE_ENDOWMENT, '81ec300100005556 8bf1'],
  set_selected: [RVA_SET_SELECTED, '568bf18b46048b8810060000 57'],
};

const UI_MANAGER = 0x43E03C;
const VT_PANEL = 0x3C5FB8;
const VT_FLOATY_PANEL = 0x3BDC98;
const VT_SPELL_UI = 0x3B7298;
const SPELL_UI_TAB_VIEW = 0x5FC;
const ENDOWMENT_PRESENT = 0x61C;
const ENDOWMENT_ITEM = 0x620;
const ENDOWMENT_SPELL = 0x624;
const SPELL_UI_SUBMENUS = 0x628;
const SUBMENU_SIZE = 28;

function hex(bytes) {
  return Array.from(new Uint8Array(bytes)).map((b) => b.toString(16).padStart(2, '0')).join('');
}

function prologuesOk() {
  const out = {};
  let ok = true;
  for (const [name, [rva, expected]] of Object.entries(PROLOGUES)) {
    const want = expected.replace(/ /g, '');
    const got = hex(B.add(rva).readByteArray(want.length / 2));
    out[name] = got === want ? 'ok' : got;
    ok = ok && got === want;
  }
  out.cast = hex(B.add(RVA_CAST).readByteArray(12));
  out.update_tooltip = hex(B.add(RVA_UPDATE_TOOLTIP).readByteArray(12));
  return { ok, out };
}

function findSpellUi() {
  const mgr = B.add(UI_MANAGER).readPointer();
  if (mgr.isNull()) return ptr(0);
  const data = mgr.add(0x14).readPointer();
  const n = mgr.add(0x1C).readU32();
  for (let i = 0; i < n; i++) {
    const el = data.add(i * 4).readPointer();
    if (el.isNull()) continue;
    const vt = el.readPointer();
    if (!vt.equals(B.add(VT_PANEL)) && !vt.equals(B.add(VT_FLOATY_PANEL))) continue;
    const children = el.add(0x5FC).readPointer();
    if (el.add(0x604).readU32() !== 2) continue;
    for (let j = 0; j < 2; j++) {
      const child = children.add(j * 12).readPointer();
      if (children.add(j * 12 + 4).readU32() === 22 && child.readPointer().equals(B.add(VT_SPELL_UI))) return child;
    }
  }
  return ptr(0);
}

function openTab(ui) {
  const id = ui.add(SPELL_UI_TAB_VIEW).readPointer().add(0x6D8).readU32();
  if (id >= 0x100000AA && id <= 0x100000B0) return id - 0x100000AA;
  return id === 0x100005C3 ? 7 : -1;
}

function state(ui) {
  const tab = openTab(ui);
  const sub = ui.add(SPELL_UI_SUBMENUS + tab * SUBMENU_SIZE);
  return {
    present: ui.add(ENDOWMENT_PRESENT).readU8(),
    item: '0x' + ui.add(ENDOWMENT_ITEM).readU32().toString(16),
    spell: '0x' + ui.add(ENDOWMENT_SPELL).readU32().toString(16),
    tab,
    selected: '0x' + sub.add(0x0C).readU32().toString(16),
    count: sub.add(0x10).readU32(),
    endowment_selected: sub.add(0x18).readU8(),
  };
}

function firstSpellOnOpenTab(ui) {
  // PlayerModule favorites: CPlayerSystem +0x3C + tab * 16, head at +4, node spell id at +0.
  const ps = B.add(0x47119C).readPointer();
  const head = ps.add(0x3C + openTab(ui) * 16 + 4).readPointer();
  return head.isNull() ? 0 : head.readU32();
}

let updateEndowment;
let updateTooltip;
let setSelected;
let cast;

function selectEndowment(ui) {
  // Retail's click on the endowment icon (gmSpellcastingUI::ListenToElementMessage, 0x100000B1 msg 7).
  ui.add(SPELL_UI_SUBMENUS + openTab(ui) * SUBMENU_SIZE + 0x18).writeU8(1);
  setSelected(ui.add(SPELL_UI_SUBMENUS + openTab(ui) * SUBMENU_SIZE), 0);
  updateEndowment(ui);
  updateTooltip(ui);
}

const STAGES = MODE === 'cast' ? [
  { name: 'read', run(ui) {} },
  { name: 'update_endowment', run(ui) { updateEndowment(ui); } },
  { name: 'select_endowment', run(ui) { selectEndowment(ui); } },
  { name: 'cast', run(ui) { cast(ui); } },
  { name: 'read_after', run(ui) {} },
] : [
  { name: 'read', run(ui) {} },
  { name: 'update_endowment', run(ui) { updateEndowment(ui); } },
  { name: 'select_endowment', run(ui) { selectEndowment(ui); } },
  { name: 'select_spell', run(ui) {
    setSelected(ui.add(SPELL_UI_SUBMENUS + openTab(ui) * SUBMENU_SIZE), firstSpellOnOpenTab(ui));
  } },
  { name: 'update_after_spell', run(ui) { updateEndowment(ui); } },
  { name: 'select_endowment_again', run(ui) { selectEndowment(ui); } },
];

try {
  const p = prologuesOk();
  send({ type: 'prologues', ok: p.ok, detail: p.out });
  if (!p.ok) throw new Error('prologue mismatch');
  updateEndowment = new NativeFunction(B.add(RVA_UPDATE_ENDOWMENT), 'void', ['pointer'], 'thiscall');
  updateTooltip = new NativeFunction(B.add(RVA_UPDATE_TOOLTIP), 'void', ['pointer'], 'thiscall');
  setSelected = new NativeFunction(B.add(RVA_SET_SELECTED), 'void', ['pointer', 'uint32'], 'thiscall');
  cast = new NativeFunction(B.add(RVA_CAST), 'void', ['pointer'], 'thiscall');
  Interceptor.attach(B.add(RVA_USE_OBJECT), {
    onEnter(args) {
      send({ type: 'use_object', iid: '0x' + args[0].toUInt32().toString(16), a2: args[1].toUInt32(),
        a3: args[2].toUInt32() });
    },
  });
  let stage = 0;
  let done = false;
  const endScene = resolveEndScene();
  Interceptor.attach(endScene, {
    onEnter() {
      if (done) return;
      try {
        const ui = findSpellUi();
        if (ui.isNull()) { send({ type: 'abort', why: 'no spell ui' }); done = true; return; }
        if (openTab(ui) < 0) { send({ type: 'abort', why: 'no open tab' }); done = true; return; }
        if (stage >= STAGES.length) { done = true; send({ type: 'done' }); return; }
        const s = STAGES[stage++];
        s.run(ui);
        send({ type: 'stage', name: s.name, state: state(ui) });
      } catch (e) {
        done = true;
        send({ type: 'stage_error', stage, error: String(e) });
      }
    },
  });
  send({ type: 'pump', ok: true, rva: endSceneRva(endScene) });
} catch (e) {
  send({ type: 'probe_error', error: String(e) });
}
