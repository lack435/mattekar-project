// Staged proof for split spell bars (issue #2590, slice S0).
//
// The Split spell-bar plan needs three client mechanisms that no earlier probe proved:
//
//   'place_closed'  SpellCastSubMenu::AddFavorite(&subMenus[tab], spell, pos, true) with an
//                   EXPLICIT position on a tab that is not retail's open tab.
//   'move_cross'    a cross-tab move in one EndScene: RemoveSpellFromMenu(&subMenus[from],
//                   spell) then AddFavorite(&subMenus[to], spell, pos, true).
//   'tab_cast'      a one-frame tab switch + favorite cast: UIElement_Panel::OpenTab, the two
//                   refreshes, SpellCastSubMenu::SetSelected, ClientMagicSystem::CastSpell.
//
// Helper stages: 'read' (no call), 'remove' (RemoveSpellFromMenu on one tab), 'open_tab'
// (OpenTab + refreshes only) and 'select' (SetSelected only), used to restore the character.
//
// Run through the ac-bridge `run_frida_probe` MCP tool (script_name) with the character in
// world and in magic stance; set STAGE and its parameters below first. Each stage runs ONCE on
// the render thread. A mutating stage then reads every tab back in the same frame, on the next
// frame and again after FOLLOW_MS (to catch a server-side reconcile); 'read' takes one snapshot.
//
// The pump is Interceptor.replaceFast on the resolved d3d9!EndScene (cast.js's pattern), NOT an
// attach listener: Frida does not fire listeners for calls made inside another listener, so
// only a replaceFast pump lets the observers below (Event_AddSpellFavorite /
// Event_RemoveSpellFavorite, InsertSpellShortcut, the Proto_UI::SendToWeenie order funnel,
// CastSpell and the CM_Magic cast events) see the calls this probe makes. The funnel decodes
// each order's opcode, so the GameActions 0x1E3 / 0x1E4 / 0x48 / 0x4A are seen as they leave.
//
// Every call target is prologue-checked first; a mismatch makes no call.
// Results are recorded in re/offsets/action-bar.md ("Split spell bars (#2590)").
'use strict';

const STAGE = 'read';  // 'read' | 'place_closed' | 'move_cross' | 'tab_cast' | 'remove' | 'open_tab' | 'select'
const SPELL = 0x6;     // the favorite edited ('place_closed', 'move_cross', 'remove')
const TAB = 1;         // 'place_closed' / 'remove' / 'open_tab' / 'select' / 'tab_cast' target tab
const POS = 2;         // 'place_closed' / 'move_cross' position (insert before)
const FROM_TAB = 1;    // 'move_cross' source tab
const TO_TAB = 3;      // 'move_cross' target tab
const CAST_SPELL = 0x58D;   // 'tab_cast' / 'select' spell (must be on TAB)
const EXPECT_OPEN = 0; // the open tab a mutating stage requires before it runs
const FOLLOW_MS = 2500;

const m = Process.getModuleByName('acclient.exe');
const B = m.base;
const B_END = B.add(m.size);

const RVA = {
  add_favorite: 0x0C7C50,      // SpellCastSubMenu::AddFavorite        thiscall(spell, pos, allowReplace) ret 0Ch
  remove_from_menu: 0x0C74E0,  // SpellCastSubMenu::RemoveSpellFromMenu thiscall(spell) -> old index, ret 4
  set_selected: 0x0C66F0,      // SpellCastSubMenu::SetSelected         thiscall(spell)
  open_tab: 0x06C110,          // UIElement_Panel::OpenTab              thiscall(buttonId) -> bool, ret 4
  endowment: 0x0C6D10,         // gmSpellcastingUI::UpdateEndowmentIcon thiscall()
  tooltip: 0x0C7620,           // gmSpellcastingUI::UpdateCastButtonTooltip thiscall()
  get_attribute_int: 0x060B30, // UIElement::GetAttribute_Int           thiscall(attr, int*) -> bool
  cast_spell: 0x168DE0,        // ClientMagicSystem::CastSpell          cdecl(spell, bool targetIsSelected)
};
const OBSERVED = {
  insert_shortcut: 0x0E4E40,   // UIElement_ItemList::InsertSpellShortcut
  event_add: 0x2A1D90,         // CM_Character::Event_AddSpellFavorite(spell, pos, tab)    GameAction 0x1E3
  event_remove: 0x2A26B0,      // CM_Character::Event_RemoveSpellFavorite(spell, tab)      GameAction 0x1E4
  send_to_weenie: 0x1473D0,    // Proto_UI::SendToWeenie(blob, len) cdecl                   the order funnel
  cast_targeted: 0x2A3E60,     // CM_Magic::Event_CastTargetedSpell(target, spell)          0x4A
  cast_untargeted: 0x2A3F70,   // CM_Magic::Event_CastUntargetedSpell(spell)                0x48
};
// Live-checked prologues (hex). set_selected and cast_spell were pinned from the live client on
// 2026-10-04 (disassembled live: clean entries after nop padding).
const PROLOGUES = {
  add_favorite: '81ec34010000 53 55 56 57',
  remove_from_menu: '8b44240485c0578bf9',
  set_selected: '56 8bf1 8b4604 8b8810060000 57',
  open_tab: '5357 8b7c240c 33d2 8bc7 f7b15c060000',
  endowment: '81ec30010000 55 56 8bf1',
  tooltip: '81eca8000000 56 8bf1',
  get_attribute_int: '83ec0c 8b01 53 56 8b742418',
  cast_spell: '81ec48010000 53 56 8d4c2430',
  // The observers' hook targets (live 2026-10-04, each after nop padding).
  insert_shortcut: '83ec08 56 8bf1 8b8610060000',
  event_add: '83ec0c 53 56 57 e8',
  event_remove: '83ec0c 53 56 57 e8',
  send_to_weenie: '53 32db e8',
  cast_targeted: '83ec0c 53 56 57 e8',
  cast_untargeted: '83ec0c 53 56 57 e8',
};

const UI_MANAGER = 0x43E03C;
const PLAYER_SYSTEM = 0x47119C;
const COMBAT_SYSTEM = 0x47166C;
const MAGIC_SYSTEM = 0x47144C;
const SELECTED_OBJECT = 0x471E54;
const VT_PANEL = 0x3C5FB8;
const VT_FLOATY_PANEL = 0x3BDC98;
const PS_FAVORITES = 0x3C;
const SPELL_UI_TAB_VIEW = 0x5FC;
const SPELL_UI_SUBMENUS = 0x628;
const SUBMENU_SIZE = 28;
const TAB_VIEW_OPEN_PAGE = 0x6D8;
const ITEM_LIST_SLOTS = 0x610;
const ITEM_LIST_FILL_ATTRIBUTE = 0x10000015;
const ORDER_MAGIC = 0xF7B1;
// The GameActions this probe reports from the funnel (others, e.g. 0xF753 position updates, are noise).
const ORDERS_OF_INTEREST = [0x1E3, 0x1E4, 0x48, 0x4A];

function hex(bytes) {
  return Array.from(new Uint8Array(bytes)).map((b) => b.toString(16).padStart(2, '0')).join('');
}
function h(v) { return '0x' + (v >>> 0).toString(16); }
function rvaOf(p) { return p.compare(B) >= 0 && p.compare(B_END) < 0 ? h(p.sub(B).toUInt32()) : p.toString(); }
function tabButtonId(tab) { return tab === 7 ? 0x100005C2 : 0x100000A3 + tab; }

function prologues() {
  const out = {};
  let ok = true;
  for (const [name, rva] of Object.entries(Object.assign({}, RVA, OBSERVED))) {
    const want = PROLOGUES[name].replace(/ /g, '');
    const got = hex(B.add(rva).readByteArray(16));
    const before = hex(B.add(rva - 1).readByteArray(1));
    const match = got.startsWith(want);
    out[name] = { rva: h(rva), got, byte_before: before, match };
    ok = ok && match;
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

function openTab(ui) {
  const view = ui.add(SPELL_UI_TAB_VIEW).readPointer();
  if (view.isNull()) return -1;
  const id = view.add(TAB_VIEW_OPEN_PAGE).readU32() >>> 0;
  if (id >= 0x100000AA && id <= 0x100000B0) return id - 0x100000AA;
  if (id === 0x100005C3) return 7;
  return -1;
}

function tabIds(tab) {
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

let fn = null;

function tabState(ui, tab) {
  const sub = ui.add(SPELL_UI_SUBMENUS + tab * SUBMENU_SIZE);
  const list = tabIds(tab);
  const itemList = sub.add(4).readPointer();
  let fill = null;
  if (!itemList.isNull() && fn) {
    const out = Memory.alloc(4);
    out.writeS32(0x7777);
    const found = fn.getAttributeInt(itemList, ITEM_LIST_FILL_ATTRIBUTE, out);
    fill = found ? out.readS32() : 'absent';
  }
  // One compact line per tab: count/walked/num_spells, item-list slots, fill attribute,
  // the submenu's selection, then the ordered ids.
  const slots = itemList.isNull() ? null : itemList.add(ITEM_LIST_SLOTS).readU32();
  return 'tab ' + tab + ' n=' + list.count + '/' + list.ids.length + '/' + sub.add(0x10).readU32() +
    ' slots=' + slots + ' fill=' + fill + ' sel=' + h(sub.add(0x0C).readU32()) +
    ' [' + list.ids.map(h).join(',') + ']';
}

// Whether AddFavorite on this tab's submenu will get an item back (re/offsets/action-bar.md
// "Editing favorites"): InsertSpellShortcut returns none only when the list's last slot is not
// empty AND its fill attribute 0x10000015 is not -1. Same test the bridge makes before a PLACE.
function takesInsert(ui, tab) {
  const itemList = ui.add(SPELL_UI_SUBMENUS + tab * SUBMENU_SIZE).add(4).readPointer();
  if (itemList.isNull()) return false;
  if (itemList.add(ITEM_LIST_SLOTS).readU32() > tabIds(tab).count) return true;
  const out = Memory.alloc(4);
  out.writeS32(0);
  return fn.getAttributeInt(itemList, ITEM_LIST_FILL_ATTRIBUTE, out) !== 0 && out.readS32() === -1;
}

function hasSpell(tab, spell) { return tabIds(tab).ids.indexOf(spell) >= 0; }

function snapshot(ui) {
  const combat = B.add(COMBAT_SYSTEM).readPointer();
  const magic = B.add(MAGIC_SYSTEM).readPointer();
  const tabs = [];
  for (let t = 0; t < 8; t++) tabs.push(tabState(ui, t));
  return {
    combat_mode: combat.isNull() ? 0 : combat.add(0x1C).readU32(),
    open_tab: openTab(ui),
    magic_selected: magic.isNull() ? null : h(magic.add(0x18).readU32()),
    selected_object: h(B.add(SELECTED_OBJECT).readU32()),
    tabs,
  };
}

// ---- observers (they fire for this probe's own calls because the pump is replaceFast) ----

let t0 = 0;
function since() { return t0 ? Date.now() - t0 : null; }

function observe() {
  Interceptor.attach(B.add(OBSERVED.event_add), {
    onEnter(a) { send({ type: 'ev', ev: 'Event_AddSpellFavorite', ms: since(), spell: h(a[0].toUInt32()), pos: a[1].toInt32(), tab: a[2].toUInt32() }); },
  });
  Interceptor.attach(B.add(OBSERVED.event_remove), {
    onEnter(a) { send({ type: 'ev', ev: 'Event_RemoveSpellFavorite', ms: since(), spell: h(a[0].toUInt32()), tab: a[1].toInt32() }); },
  });
  Interceptor.attach(B.add(OBSERVED.insert_shortcut), {
    onEnter(a) { this.pos = a[1].toInt32(); },
    onLeave(r) { send({ type: 'ev', ev: 'InsertSpellShortcut', ms: since(), pos: this.pos, item_null: r.isNull() }); },
  });
  Interceptor.attach(B.add(OBSERVED.send_to_weenie), {
    onEnter(a) {
      const blob = a[0];
      const len = a[1].toUInt32();
      if (blob.isNull() || len < 12 || blob.readU16() !== ORDER_MAGIC) return;
      if (ORDERS_OF_INTEREST.indexOf(blob.add(8).readU32()) < 0) return;
      const words = [];
      for (let o = 8; o + 4 <= len && o < 28; o += 4) words.push(h(blob.add(o).readU32()));
      send({ type: 'ev', ev: 'order', ms: since(), opcode: words[0], args: words.slice(1), len });
    },
  });
  Interceptor.attach(B.add(OBSERVED.cast_targeted), {
    onEnter(a) { send({ type: 'ev', ev: 'Event_CastTargetedSpell', ms: since(), target: h(a[0].toUInt32()), spell: h(a[1].toUInt32()) }); },
  });
  Interceptor.attach(B.add(OBSERVED.cast_untargeted), {
    onEnter(a) { send({ type: 'ev', ev: 'Event_CastUntargetedSpell', ms: since(), spell: h(a[0].toUInt32()) }); },
  });
}

// ---- the stage, run once on the render thread ----

function runStage(ui) {
  const before = snapshot(ui);
  send({ type: 'before', stage: STAGE, state: before });
  if (STAGE === 'read') return;
  if (before.combat_mode !== 8) { send({ type: 'abort', why: 'not in magic stance' }); return; }
  if (before.open_tab !== EXPECT_OPEN) { send({ type: 'abort', why: 'open tab is not EXPECT_OPEN', open: before.open_tab }); return; }
  const sub = (tab) => ui.add(SPELL_UI_SUBMENUS + tab * SUBMENU_SIZE);
  const calls = [];
  t0 = Date.now();
  if (STAGE === 'place_closed') {
    if (TAB === before.open_tab) { send({ type: 'abort', why: 'TAB is the open tab' }); return; }
    if (hasSpell(TAB, SPELL)) { send({ type: 'abort', why: 'spell already on TAB' }); return; }
    if (!takesInsert(ui, TAB)) { send({ type: 'abort', why: 'TAB list takes no insert' }); return; }
    fn.addFavorite(sub(TAB), SPELL, POS, 1);
    calls.push('AddFavorite(tab ' + TAB + ', ' + h(SPELL) + ', ' + POS + ', true)');
    fn.endowment(ui); fn.tooltip(ui);
  } else if (STAGE === 'move_cross') {
    if (!hasSpell(FROM_TAB, SPELL)) { send({ type: 'abort', why: 'spell not on FROM_TAB' }); return; }
    if (hasSpell(TO_TAB, SPELL)) { send({ type: 'abort', why: 'spell already on TO_TAB' }); return; }
    // Checked BEFORE the remove: the remove sends 0x1E4 at once, so a move that cannot land
    // must not start.
    if (!takesInsert(ui, TO_TAB)) { send({ type: 'abort', why: 'TO_TAB list takes no insert' }); return; }
    const removed = fn.removeFromMenu(sub(FROM_TAB), SPELL);
    calls.push('RemoveSpellFromMenu(tab ' + FROM_TAB + ') -> ' + removed);
    fn.addFavorite(sub(TO_TAB), SPELL, POS, 1);
    calls.push('AddFavorite(tab ' + TO_TAB + ', ' + h(SPELL) + ', ' + POS + ', true)');
    fn.endowment(ui); fn.tooltip(ui);
  } else if (STAGE === 'remove') {
    calls.push('RemoveSpellFromMenu(tab ' + TAB + ') -> ' + fn.removeFromMenu(sub(TAB), SPELL));
    fn.endowment(ui); fn.tooltip(ui);
  } else if (STAGE === 'open_tab' || STAGE === 'tab_cast') {
    if (STAGE === 'tab_cast' && !hasSpell(TAB, CAST_SPELL)) { send({ type: 'abort', why: 'CAST_SPELL not on TAB' }); return; }
    const view = ui.add(SPELL_UI_TAB_VIEW).readPointer();
    const opened = fn.openTab(view, tabButtonId(TAB));
    fn.endowment(ui); fn.tooltip(ui);
    calls.push('OpenTab(' + h(tabButtonId(TAB)) + ') -> ' + opened + ', open now ' + openTab(ui));
    if (STAGE === 'tab_cast') {
      if (!opened || openTab(ui) !== TAB) { send({ type: 'abort', why: 'tab did not open; no cast', calls }); return; }
      fn.setSelected(sub(TAB), CAST_SPELL);
      const selected = sub(TAB).add(0x0C).readU32() >>> 0;
      calls.push('SetSelected(tab ' + TAB + ', ' + h(CAST_SPELL) + ') -> submenu selected ' + h(selected));
      if (selected !== CAST_SPELL) { send({ type: 'abort', why: 'selection did not take; no cast', calls }); return; }
      const targetIsSelected = B.add(SELECTED_OBJECT).readU32() !== 0 ? 1 : 0;
      fn.castSpell(CAST_SPELL, targetIsSelected);
      calls.push('CastSpell(' + h(CAST_SPELL) + ', ' + targetIsSelected + ')');
    }
  } else if (STAGE === 'select') {
    fn.setSelected(sub(TAB), CAST_SPELL);
    calls.push('SetSelected(tab ' + TAB + ', ' + h(CAST_SPELL) + ')');
    fn.endowment(ui); fn.tooltip(ui);
  }
  send({ type: 'after_same_frame', stage: STAGE, ms: since(), calls, state: snapshot(ui) });
}

// #include _endscene.js

let frame = 0;
let ranAt = -1;
let followed = false;
let fOrigEndScene = null;
let inEndScene = false;

function tick() {
  frame++;
  if (ranAt < 0 && frame >= 10) {
    ranAt = frame;
    const ui = spellUi();
    if (ui.isNull()) { send({ type: 'abort', why: 'no spell ui' }); return; }
    runStage(ui);
  } else if (ranAt > 0 && frame === ranAt + 1 && STAGE !== 'read') {
    send({ type: 'after_next_frame', ms: since(), state: snapshot(spellUi()) });
  } else if (ranAt > 0 && !followed && t0 && Date.now() - t0 >= FOLLOW_MS) {
    followed = true;
    send({ type: 'after_follow', ms: since(), state: snapshot(spellUi()) });
  }
}

const endSceneCb = new NativeCallback(function (device) {
  if (inEndScene) return 0;
  inEndScene = true;
  try {
    try { tick(); } catch (e) { send({ type: 'stage_error', error: String(e) }); }
    return fOrigEndScene ? fOrigEndScene(device) : 0;
  } finally {
    inEndScene = false;
  }
}, 'int', ['pointer'], 'stdcall');

try {
  const p = prologues();
  send({ type: 'prologues', ok: p.ok, checked: Object.keys(p.out).length, detail: p.ok ? undefined : p.out });
  if (!p.ok) throw new Error('prologue mismatch; no hooks installed, no calls made');
  fn = {
    addFavorite: new NativeFunction(B.add(RVA.add_favorite), 'void', ['pointer', 'uint32', 'int32', 'uint32'], 'thiscall'),
    removeFromMenu: new NativeFunction(B.add(RVA.remove_from_menu), 'int32', ['pointer', 'uint32'], 'thiscall'),
    setSelected: new NativeFunction(B.add(RVA.set_selected), 'void', ['pointer', 'uint32'], 'thiscall'),
    openTab: new NativeFunction(B.add(RVA.open_tab), 'uint8', ['pointer', 'uint32'], 'thiscall'),
    endowment: new NativeFunction(B.add(RVA.endowment), 'void', ['pointer'], 'thiscall'),
    tooltip: new NativeFunction(B.add(RVA.tooltip), 'void', ['pointer'], 'thiscall'),
    getAttributeInt: new NativeFunction(B.add(RVA.get_attribute_int), 'uint8', ['pointer', 'uint32', 'pointer'], 'thiscall'),
    castSpell: new NativeFunction(B.add(RVA.cast_spell), 'void', ['uint32', 'uint32'], 'mscdecl'),
  };
  if (STAGE !== 'read') observe();
  const addr = resolveEndScene();
  const orig = Interceptor.replaceFast(addr, endSceneCb);
  fOrigEndScene = new NativeFunction(orig, 'int', ['pointer'], 'stdcall');
  send({ type: 'pump', ok: true, rva: endSceneRva(addr) });
} catch (e) {
  send({ type: 'probe_error', error: String(e) });
}
