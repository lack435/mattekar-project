// Staged proof for native spell-favorite editing (issue #2191, ADR 0035 P1).
//
// Run through the ac-bridge `run_frida_probe` MCP tool with the character in world, in
// magic stance, and SPELL (below) learned but absent from the open tab. Each stage makes
// ONE native call on the render thread (an EndScene entry listener), then reads the
// favorite list, the open submenu and the event arguments back. Observe-only listeners sit
// on the two CM_Character events and on ItemList::InsertSpellShortcut (AddFavorite's
// null-item branch). The last stage leaves SPELL at index 1 of the open tab so a graceful
// relog can show the edit persisted; MODE = 'cleanup' removes it again. The default, 'observe', makes no
// call: it only reports the events and inserts the bridge's own edits make.
//
// Results are recorded in re/offsets/action-bar.md ("Editing favorites").
'use strict';

const SPELL = 0x6;            // Heal Self I on the test character
const MODE = 'observe';       // 'observe' (listeners only: watch the bridge's calls) | 'stages' | 'cleanup'

const m = Process.getModuleByName('acclient.exe');
const B = m.base;

const RVA_ADD_SHORTCUT = 0x0C7F10;     // gmSpellcastingUI::AddSpellShortcut
const RVA_REMOVE_FROM_MENU = 0x0C74E0; // SpellCastSubMenu::RemoveSpellFromMenu
const RVA_ADD_FAVORITE = 0x0C7C50;     // SpellCastSubMenu::AddFavorite
const RVA_INSERT_SHORTCUT = 0x0E4E40;  // UIElement_ItemList::InsertSpellShortcut
const RVA_EVENT_ADD = 0x2A1D90;        // CM_Character::Event_AddSpellFavorite
const RVA_EVENT_REMOVE = 0x2A26B0;     // CM_Character::Event_RemoveSpellFavorite

const PROLOGUES = {
  add_shortcut: [RVA_ADD_SHORTCUT, '8b44240c8b54240456 8bf1'],
  remove_from_menu: [RVA_REMOVE_FROM_MENU, '8b44240485c0578bf9'],
};

const UI_MANAGER = 0x43E03C;
const PLAYER_SYSTEM = 0x47119C;
const COMBAT_SYSTEM = 0x47166C;
const VT_PANEL = 0x3C5FB8;
const VT_FLOATY_PANEL = 0x3BDC98;
const PS_FAVORITES = 0x3C;
const SPELL_UI_TAB_VIEW = 0x5FC;
const SPELL_UI_SUBMENUS = 0x628;
const SUBMENU_SIZE = 28;

function hex(bytes) {
  return Array.from(new Uint8Array(bytes)).map((b) => b.toString(16).padStart(2, '0')).join('');
}

function prologues() {
  const out = {};
  let ok = true;
  for (const [name, [rva, expected]] of Object.entries(PROLOGUES)) {
    const want = expected.replace(/ /g, '');
    const got = hex(B.add(rva).readByteArray(want.length / 2));
    out[name] = { rva: '0x' + rva.toString(16), got, match: got === want };
    ok = ok && got === want;
  }
  for (const [name, rva] of [['add_favorite', RVA_ADD_FAVORITE], ['insert_shortcut', RVA_INSERT_SHORTCUT],
    ['event_add', RVA_EVENT_ADD], ['event_remove', RVA_EVENT_REMOVE]]) {
    out[name] = { rva: '0x' + rva.toString(16), got: hex(B.add(rva).readByteArray(12)) };
  }
  return { ok, out };
}

function spellUi() {
  const manager = B.add(UI_MANAGER).readPointer();
  if (manager.isNull()) return ptr(0);
  const data = manager.add(0x14).readPointer();
  const count = manager.add(0x1C).readU32();
  for (let i = 0; i < count && i < 4096; i++) {
    const element = data.add(i * 4).readPointer();
    if (element.isNull()) continue;
    const vt = element.readPointer().sub(B).toUInt32();
    if (vt !== VT_PANEL && vt !== VT_FLOATY_PANEL) continue;
    const children = element.add(0x5FC).readPointer();
    const childCount = element.add(0x604).readU32();
    for (let c = 0; c < childCount && c < 32; c++) {
      if (children.add(c * 12 + 4).readU32() === 22) return children.add(c * 12).readPointer();
    }
  }
  return ptr(0);
}

function activeTab(ui) {
  const view = ui.add(SPELL_UI_TAB_VIEW).readPointer();
  if (view.isNull()) return -1;
  const id = view.add(0x6D8).readU32() >>> 0;
  if (id >= 0x100000AA && id <= 0x100000B0) return id - 0x100000AA;
  if (id === 0x100005C3) return 7;
  return -1;
}

function tabList(tab) {
  const list = B.add(PLAYER_SYSTEM).readPointer().add(PS_FAVORITES + tab * 16);
  const ids = [];
  let node = list.add(4).readPointer();
  let guard = 0;
  while (!node.isNull() && guard++ < 1024) {
    ids.push(node.readU32() >>> 0);
    node = node.add(4).readPointer();
  }
  return { count: list.add(0x0C).readU32(), ids };
}

function state(ui, tab) {
  const sub = ui.add(SPELL_UI_SUBMENUS + tab * SUBMENU_SIZE);
  const list = tabList(tab);
  const itemList = sub.add(4).readPointer();
  return {
    tab,
    count: list.count,
    walked: list.ids.length,
    num_spells: sub.add(0x10).readU32(),
    item_list_count: itemList.isNull() ? null : itemList.add(0x610).readU32(),
    selected: '0x' + (sub.add(0x0C).readU32() >>> 0).toString(16),
    index_of_spell: list.ids.indexOf(SPELL),
    occurrences: list.ids.filter((id) => id === SPELL).length,
    head: list.ids.slice(0, 5).map((id) => '0x' + id.toString(16)),
    tail: list.ids.slice(-3).map((id) => '0x' + id.toString(16)),
  };
}

const events = [];
const inserts = [];

// In observe mode each event is sent as it fires: the calls come from the bridge's own EndScene
// tick, outside any Frida listener, so the listeners see them (calls made from inside a listener,
// as the staged mode makes them, are not intercepted).
function record(list, value) {
  list.push(value);
  if (MODE === 'observe') send(Object.assign({ type: 'observed' }, value));
}

function observe() {
  Interceptor.attach(B.add(RVA_EVENT_ADD), {
    onEnter(args) {
      record(events, { ev: 'add', spell: args[0].toUInt32(), pos: args[1].toInt32(), tab: args[2].toUInt32() });
    },
  });
  Interceptor.attach(B.add(RVA_EVENT_REMOVE), {
    onEnter(args) {
      record(events, { ev: 'remove', spell: args[0].toUInt32(), tab: args[1].toInt32() });
    },
  });
  Interceptor.attach(B.add(RVA_INSERT_SHORTCUT), {
    onEnter(args) { this.pos = args[1].toInt32(); },
    onLeave(ret) { record(inserts, { ev: 'insert', pos: this.pos, item_null: ret.isNull() }); },
  });
}

// #include _endscene.js

const STAGES = MODE === 'cleanup'
  ? [{ name: 'cleanup_remove', op: 'remove' }]
  : MODE === 'observe' ? [] : [
    { name: 'add_at_0', op: 'add', pos: 0 },
    { name: 'move_to_3', op: 'add', pos: 3 },
    { name: 'remove', op: 'remove' },
    { name: 'add_at_count', op: 'add', pos: 'count' },
    { name: 'remove_2', op: 'remove' },
    { name: 'add_at_minus_one', op: 'add', pos: -1 },
    { name: 'remove_3', op: 'remove' },
    { name: 'add_at_1_and_keep', op: 'add', pos: 1 },
  ];

let frame = 0;
let stage = 0;
let done = false;
let addShortcut = null;
let removeFromMenu = null;

function runStage(ui, tab, s) {
  events.length = 0;
  inserts.length = 0;
  const before = state(ui, tab);
  if (s.op === 'combat_check') return;
  let ret = null;
  let pos = s.pos;
  if (s.op === 'add') {
    if (pos === 'count') pos = before.count;
    addShortcut(ui, SPELL, pos, 1);
  } else {
    ret = removeFromMenu(ui.add(SPELL_UI_SUBMENUS + tab * SUBMENU_SIZE), SPELL);
  }
  const after = state(ui, tab);
  send({ type: 'stage', name: s.name, pos, ret, before, after,
    events: events.slice(), inserts: inserts.slice() });
}

try {
  const p = prologues();
  send({ type: 'prologues', ok: p.ok, detail: p.out });
  if (!p.ok) throw new Error('prologue mismatch; no calls made');
  addShortcut = new NativeFunction(B.add(RVA_ADD_SHORTCUT), 'void', ['pointer', 'uint32', 'int32', 'uint32'], 'thiscall');
  removeFromMenu = new NativeFunction(B.add(RVA_REMOVE_FROM_MENU), 'int32', ['pointer', 'uint32'], 'thiscall');
  observe();
  const endScene = resolveEndScene();
  Interceptor.attach(endScene, {
    onEnter() {
      if (done) return;
      frame++;
      if (frame % 15 !== 0) return;
      try {
        const combat = B.add(COMBAT_SYSTEM).readPointer();
        const mode = combat.isNull() ? 0 : combat.add(0x1C).readU32();
        const ui = spellUi();
        if (ui.isNull()) { send({ type: 'abort', why: 'no spell ui' }); done = true; return; }
        const tab = activeTab(ui);
        if (stage === 0) send({ type: 'start', combat_mode: mode, tab, state: tab < 0 ? null : state(ui, tab) });
        if (mode !== 8 || tab < 0) { send({ type: 'abort', why: 'not magic stance or no tab', mode, tab }); done = true; return; }
        if (stage >= STAGES.length) { done = true; send({ type: 'done', final: state(ui, tab) }); return; }
        runStage(ui, tab, STAGES[stage]);
        stage++;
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
