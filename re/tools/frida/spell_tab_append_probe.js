// Staged proof for dropping a spell on another tab's number (issue #2196, ADR 0035 P1).
//
// Retail's gmSpellcastingUI::HandleDropRelease (RVA 0x0C8520) handles a drop on a tab's
// button (SpellCastSubMenu +0x08, spell_tab_element) by calling
//
//   SpellCastSubMenu::AddFavorite(&subMenus[tab], spell, -1, true)   (RVA 0x0C7C50)
//   gmSpellcastingUI::UpdateEndowmentIcon(spellUi)                   (RVA 0x0C6D10)
//   gmSpellcastingUI::UpdateCastButtonTooltip(spellUi)               (RVA 0x0C7620)
//
// on THAT tab's submenu, whether or not it is open. It does not open the tab.
//
// Run through the ac-bridge `run_frida_probe` MCP tool with the character in world, in magic
// stance, OPEN_TAB open and SPELL learned but absent from TARGET_TAB. MODE 'append' makes the
// call once on the render thread (an EndScene entry listener) and reads both tabs back; the
// spell stays on TARGET_TAB so a graceful relog can show it persisted. MODE 'cleanup' removes
// it again with SpellCastSubMenu::RemoveSpellFromMenu on the (closed) target submenu. MODE
// 'read' makes no call. MODE 'observe' makes no call either and reports the
// CM_Character events and inserts as they fire: Frida does not run listeners for calls made
// inside another listener, so the event arguments of the bridge's own call are seen this way.
//
// Results are recorded in re/offsets/action-bar.md ("Dropping on a tab number").
'use strict';

const SPELL = 0x6;      // Heal Self I on the test character
const OPEN_TAB = 0;     // the tab that must be open (the player's "tab 1")
const TARGET_TAB = 2;   // the tab dropped on (the player's "tab 3")
const MODE = 'read';    // 'read' | 'append' | 'cleanup' | 'observe'

const m = Process.getModuleByName('acclient.exe');
const B = m.base;

const RVA_ADD_FAVORITE = 0x0C7C50;     // SpellCastSubMenu::AddFavorite
const RVA_REMOVE_FROM_MENU = 0x0C74E0; // SpellCastSubMenu::RemoveSpellFromMenu
const RVA_ENDOWMENT = 0x0C6D10;        // gmSpellcastingUI::UpdateEndowmentIcon
const RVA_TOOLTIP = 0x0C7620;          // gmSpellcastingUI::UpdateCastButtonTooltip
const RVA_GET_ATTRIBUTE_INT = 0x060B30; // UIElement::GetAttribute_Int
const RVA_INSERT_SHORTCUT = 0x0E4E40;  // UIElement_ItemList::InsertSpellShortcut
const RVA_EVENT_ADD = 0x2A1D90;        // CM_Character::Event_AddSpellFavorite
const RVA_EVENT_REMOVE = 0x2A26B0;     // CM_Character::Event_RemoveSpellFavorite

const PROLOGUES = {
  add_favorite: [RVA_ADD_FAVORITE, '81ec34010000 53 55 56 57'],
  remove_from_menu: [RVA_REMOVE_FROM_MENU, '8b44240485c0578bf9'],
  endowment: [RVA_ENDOWMENT, '81ec30010000 55 56 8bf1'],
  tooltip: [RVA_TOOLTIP, '81eca8000000 56 8bf1'],
  get_attribute_int: [RVA_GET_ATTRIBUTE_INT, '83ec0c 8b01 53 56 8b742418'],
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
const ITEM_LIST_FILL_ATTRIBUTE = 0x10000015;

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
  return { ok, out };
}

// The first `ret` in AddFavorite, to read its stack cleanup from the live code.
function firstReturn(rva) {
  let at = B.add(rva);
  for (let i = 0; i < 600; i++) {
    const insn = Instruction.parse(at);
    if (insn.mnemonic === 'ret') return { at: '0x' + at.sub(B).toString(16), text: insn.toString() };
    at = insn.next;
  }
  return null;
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

let getAttributeInt = null;

function state(ui, tab) {
  const sub = ui.add(SPELL_UI_SUBMENUS + tab * SUBMENU_SIZE);
  const list = tabList(tab);
  const itemList = sub.add(4).readPointer();
  let fill = null;
  if (!itemList.isNull() && getAttributeInt) {
    const out = Memory.alloc(4);
    out.writeS32(0x7777);
    const found = getAttributeInt(itemList, ITEM_LIST_FILL_ATTRIBUTE, out);
    fill = { found, value: out.readS32() };
  }
  return {
    tab,
    count: list.count,
    walked: list.ids.length,
    num_spells: sub.add(0x10).readU32(),
    tab_index_field: sub.add(0x14).readS32(),
    item_list_slots: itemList.isNull() ? null : itemList.add(0x610).readU32(),
    fill_attribute: fill,
    selected: '0x' + (sub.add(0x0C).readU32() >>> 0).toString(16),
    index_of_spell: list.ids.indexOf(SPELL),
    occurrences: list.ids.filter((id) => id === SPELL).length,
    ids: list.ids.map((id) => '0x' + id.toString(16)),
  };
}

function observe() {
  Interceptor.attach(B.add(RVA_EVENT_ADD), {
    onEnter(args) {
      send({ type: 'observed', ev: 'add', spell: args[0].toUInt32(), pos: args[1].toInt32(), tab: args[2].toUInt32() });
    },
  });
  Interceptor.attach(B.add(RVA_EVENT_REMOVE), {
    onEnter(args) {
      send({ type: 'observed', ev: 'remove', spell: args[0].toUInt32(), tab: args[1].toInt32() });
    },
  });
  Interceptor.attach(B.add(RVA_INSERT_SHORTCUT), {
    onEnter(args) { this.list = args[0]; this.pos = args[1].toInt32(); },
    onLeave(ret) { send({ type: 'observed', ev: 'insert', pos: this.pos, item_null: ret.isNull() }); },
  });
}

// #include _endscene.js

let frame = 0;
let done = false;

try {
  const p = prologues();
  send({ type: 'prologues', ok: p.ok, detail: p.out, add_favorite_ret: firstReturn(RVA_ADD_FAVORITE) });
  if (!p.ok) throw new Error('prologue mismatch; no calls made');
  const addFavorite = new NativeFunction(B.add(RVA_ADD_FAVORITE), 'void', ['pointer', 'uint32', 'int32', 'uint32'], 'thiscall');
  const removeFromMenu = new NativeFunction(B.add(RVA_REMOVE_FROM_MENU), 'int32', ['pointer', 'uint32'], 'thiscall');
  const updateEndowment = new NativeFunction(B.add(RVA_ENDOWMENT), 'void', ['pointer'], 'thiscall');
  const updateTooltip = new NativeFunction(B.add(RVA_TOOLTIP), 'void', ['pointer'], 'thiscall');
  getAttributeInt = new NativeFunction(B.add(RVA_GET_ATTRIBUTE_INT), 'uint8', ['pointer', 'uint32', 'pointer'], 'thiscall');
  if (MODE === 'observe') observe();
  const endScene = resolveEndScene();
  Interceptor.attach(endScene, {
    onEnter() {
      if (done || MODE === 'observe') return;
      frame++;
      if (frame % 15 !== 0) return;
      done = true;
      try {
        const combat = B.add(COMBAT_SYSTEM).readPointer();
        const mode = combat.isNull() ? 0 : combat.add(0x1C).readU32();
        const ui = spellUi();
        if (ui.isNull()) { send({ type: 'abort', why: 'no spell ui' }); return; }
        const open = activeTab(ui);
        const before = { open, open_state: state(ui, OPEN_TAB), target_state: state(ui, TARGET_TAB) };
        send({ type: 'start', combat_mode: mode, before });
        if (MODE === 'read') return;
        if (mode !== 8 || open !== OPEN_TAB) { send({ type: 'abort', why: 'not magic stance or wrong open tab', mode, open }); return; }
        const target = ui.add(SPELL_UI_SUBMENUS + TARGET_TAB * SUBMENU_SIZE);
        let ret = null;
        if (MODE === 'append') {
          if (before.target_state.index_of_spell >= 0) { send({ type: 'abort', why: 'spell already on target' }); return; }
          addFavorite(target, SPELL, -1, 1);
          updateEndowment(ui);
          updateTooltip(ui);
        } else if (MODE === 'cleanup') {
          ret = removeFromMenu(target, SPELL);
        }
        send({ type: 'stage', mode: MODE, ret,
          after: { open: activeTab(ui), open_state: state(ui, OPEN_TAB), target_state: state(ui, TARGET_TAB) } });
      } catch (e) {
        send({ type: 'stage_error', error: String(e) });
      }
    },
  });
  send({ type: 'pump', ok: true, rva: endSceneRva(endScene) });
} catch (e) {
  send({ type: 'probe_error', error: String(e) });
}
