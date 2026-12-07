// Staged proof for native spell-tab selection (issue #2227).
//
// Run through the ac-bridge `run_frida_probe` MCP tool with the character in world. Each
// stage makes ONE native call sequence on the render thread (an EndScene entry listener),
// the one retail's FirstSpellTab/LastSpellTab notices make:
//
//   UIElement_Panel::OpenTab(tabPanel, tabButtonId)      (tabPanel = gmSpellcastingUI +0x5FC)
//   gmSpellcastingUI::UpdateEndowmentIcon(spellUi)
//   gmSpellcastingUI::UpdateCastButtonTooltip(spellUi)
//
// then reads the open tab back. MODE 'magic' walks every tab (requires magic stance) and
// leaves tab FINAL_TAB open so read_action_bar can show the published tab followed. MODE
// 'peace' makes one call out of magic stance (tab PEACE_TAB) to show what retail's own path
// does there. MODE 'read' makes no call.
//
// Results are recorded in re/offsets/action-bar.md ("Selecting a tab").
'use strict';

const MODE = 'magic';  // 'magic' | 'peace' | 'read'
const FINAL_TAB = 3;
const PEACE_TAB = 2;

const m = Process.getModuleByName('acclient.exe');
const B = m.base;

const RVA_OPEN_TAB = 0x06C110;        // UIElement_Panel::OpenTab
const RVA_ENDOWMENT = 0x0C6D10;       // gmSpellcastingUI::UpdateEndowmentIcon
const RVA_TOOLTIP = 0x0C7620;         // gmSpellcastingUI::UpdateCastButtonTooltip

const PROLOGUES = {
  open_tab: [RVA_OPEN_TAB, '5357 8b7c240c 33d2 8bc7 f7b15c060000'],
  endowment: [RVA_ENDOWMENT, '81ec30010000 55 56 8bf1'],
  tooltip: [RVA_TOOLTIP, '81eca8000000 56 8bf1'],
};

const UI_MANAGER = 0x43E03C;
const COMBAT_SYSTEM = 0x47166C;
const VT_PANEL = 0x3C5FB8;
const VT_FLOATY_PANEL = 0x3BDC98;
const SPELL_UI_TAB_VIEW = 0x5FC;
const SPELL_UI_SUBMENUS = 0x628;
const SUBMENU_SIZE = 28;
const TAB_VIEW_OPEN_PAGE = 0x6D8;
const TAB_VIEW_OPEN_TAB = 0x6DC;

// Tab button ids, from gmSpellcastingUI::GetNextTabID (RVA 0x0C6400): tabs 0-6 are
// 0x100000A3..0x100000A9, tab 7 is 0x100005C2.
function tabButtonId(tab) { return tab === 7 ? 0x100005C2 : 0x100000A3 + tab; }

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

function tabState(ui) {
  const view = ui.add(SPELL_UI_TAB_VIEW).readPointer();
  if (view.isNull()) return { tab: -1 };
  const page = view.add(TAB_VIEW_OPEN_PAGE).readU32() >>> 0;
  const button = view.add(TAB_VIEW_OPEN_TAB).readU32() >>> 0;
  let tab = -1;
  if (page >= 0x100000AA && page <= 0x100000B0) tab = page - 0x100000AA;
  if (page === 0x100005C3) tab = 7;
  const sub = tab < 0 ? null : ui.add(SPELL_UI_SUBMENUS + tab * SUBMENU_SIZE);
  return {
    tab,
    page: '0x' + page.toString(16),
    button: '0x' + button.toString(16),
    num_spells: sub ? sub.add(0x10).readU32() : null,
    tab_index_field: sub ? sub.add(0x14).readS32() : null,
    selected: sub ? '0x' + (sub.add(0x0C).readU32() >>> 0).toString(16) : null,
  };
}

// #include _endscene.js

const STAGES = MODE === 'magic' ? [1, 2, 4, 5, 6, 7, 0, FINAL_TAB]
  : MODE === 'peace' ? [PEACE_TAB] : [];

let frame = 0;
let stage = 0;
let done = false;
let openTab = null;
let updateEndowment = null;
let updateTooltip = null;

try {
  const p = prologues();
  send({ type: 'prologues', ok: p.ok, detail: p.out });
  if (!p.ok) throw new Error('prologue mismatch; no calls made');
  openTab = new NativeFunction(B.add(RVA_OPEN_TAB), 'uint8', ['pointer', 'uint32'], 'thiscall');
  updateEndowment = new NativeFunction(B.add(RVA_ENDOWMENT), 'void', ['pointer'], 'thiscall');
  updateTooltip = new NativeFunction(B.add(RVA_TOOLTIP), 'void', ['pointer'], 'thiscall');
  const endScene = resolveEndScene();
  Interceptor.attach(endScene, {
    onEnter() {
      if (done) return;
      frame++;
      if (frame % 30 !== 0) return;
      try {
        const combat = B.add(COMBAT_SYSTEM).readPointer();
        const mode = combat.isNull() ? 0 : combat.add(0x1C).readU32();
        const ui = spellUi();
        if (ui.isNull()) { send({ type: 'abort', why: 'no spell ui' }); done = true; return; }
        if (stage === 0) send({ type: 'start', combat_mode: mode, state: tabState(ui) });
        if (MODE === 'magic' && mode !== 8) { send({ type: 'abort', why: 'not magic stance', mode }); done = true; return; }
        if (MODE === 'peace' && mode === 8) { send({ type: 'abort', why: 'in magic stance', mode }); done = true; return; }
        if (stage >= STAGES.length) { done = true; send({ type: 'done', final: tabState(ui) }); return; }
        const tab = STAGES[stage];
        const panel = ui.add(SPELL_UI_TAB_VIEW).readPointer();
        const before = tabState(ui);
        const opened = openTab(panel, tabButtonId(tab));
        updateEndowment(ui);
        updateTooltip(ui);
        send({ type: 'stage', want: tab, button_id: '0x' + tabButtonId(tab).toString(16),
          returned: opened, before, after: tabState(ui) });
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
