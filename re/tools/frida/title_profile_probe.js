// title_profile_probe.js -- ADR 0036 retained title-table and native action proof.
//
// The retail Titles pane owns an embedded CharacterTitleTable at +0x608:
//   +0x00 PackObj vtable, +0x04 display id,
//   +0x08 list vtable, +0x0c head, +0x10 tail, +0x14 count,
//   +0x18 PackObj vtable.
// Each list node is { uint32 id; node* next; node* prev }.
// Layout source: the 2015 acclient PDB.
//
// This probe obtains the live pane instance by observing its own AddTitleToList
// method while granting three disposable test titles through the local ACE
// server. It then reports the retained table, changes the display title through
// the client's CM_Social_Event_SetDisplayCharacterTitle path, and reports the
// server-authored AddOrSet response used to reconcile the change.
'use strict';

const MOD = Process.getModuleByName('acclient.exe');
const BASE = MOD.base;

const RVA = {
  titleAddToList: 0x09ab20,
  setDisplayTitle: 0x2a6680,
  addOrSetTitle: 0x165000,
  getCommunication: 0x16f230,
  onChatCommand: 0x1821a0,
  pstringCtorW: 0x2730,
  pstringDtorW: 0x11b0,
};

const TITLE_TABLE_OFFSET = 0x608;
const MAX_TITLES = 2048;

const fSetDisplayTitle = new NativeFunction(
  BASE.add(RVA.setDisplayTitle), 'int', ['uint'], 'mscdecl');
const fGetCommunication = new NativeFunction(
  BASE.add(RVA.getCommunication), 'pointer', [], 'mscdecl');
const fOnChatCommand = new NativeFunction(
  BASE.add(RVA.onChatCommand), 'int', ['pointer', 'pointer', 'int'], 'thiscall');
const fPStringCtorW = new NativeFunction(
  BASE.add(RVA.pstringCtorW), 'void', ['pointer', 'pointer'], 'thiscall');
const fPStringDtorW = new NativeFunction(
  BASE.add(RVA.pstringDtorW), 'void', ['pointer'], 'thiscall');

let titleUi = NULL;
let startedAt = 0;
let actionIndex = 0;
let selectedTitle = 0;

function readable(p, size) {
  if (p.isNull()) return false;
  const range = Process.findRangeByAddress(p);
  if (range === null || range.protection.indexOf('r') < 0) return false;
  return p.add(size - 1).compare(range.base.add(range.size)) < 0;
}

function readTable(ui) {
  if (ui.isNull()) return null;
  const table = ui.add(TITLE_TABLE_OFFSET);
  if (!readable(table, 0x1c)) return null;
  const displayId = table.add(4).readU32() >>> 0;
  const head = table.add(0x0c).readPointer();
  const tail = table.add(0x10).readPointer();
  const count = table.add(0x14).readU32() >>> 0;
  if (count > MAX_TITLES) {
    return { valid: false, reason: 'count out of range', display_id: displayId, count };
  }
  const ids = [];
  const seen = new Set();
  let node = head;
  while (!node.isNull() && ids.length < count) {
    const key = node.toString();
    if (seen.has(key) || !readable(node, 12)) {
      return { valid: false, reason: 'invalid or cyclic list', display_id: displayId,
               count, ids, head: head.toString(), tail: tail.toString() };
    }
    seen.add(key);
    ids.push(node.readU32() >>> 0);
    node = node.add(4).readPointer();
  }
  return {
    valid: ids.length === count && node.isNull(),
    display_id: displayId,
    count,
    ids,
    head: head.toString(),
    tail: tail.toString(),
  };
}

function sendCommand(text) {
  const communication = fGetCommunication();
  if (communication.isNull()) throw new Error('communication system is null');
  const wide = Memory.allocUtf16String(text);
  const pstring = Memory.alloc(Process.pointerSize);
  pstring.writePointer(NULL);
  fPStringCtorW(pstring, wide);
  try {
    return fOnChatCommand(communication, pstring, 0) | 0;
  } finally {
    fPStringDtorW(pstring);
  }
}

Interceptor.attach(BASE.add(RVA.titleAddToList), {
  onEnter(args) {
    titleUi = this.context.ecx;
    send({ type: 'title_ui_observed', ui: titleUi.toString(),
           added_id: args[0].toUInt32(),
           ui_vtable: titleUi.readPointer().toString(),
           notice_vtable: titleUi.add(0x5f8).readPointer().toString(),
           table_vtable: titleUi.add(TITLE_TABLE_OFFSET).readPointer().toString(),
           table: readTable(titleUi) });
  },
  onLeave() {
    send({ type: 'title_table_after_add', table: readTable(titleUi) });
  },
});

Interceptor.attach(BASE.add(RVA.addOrSetTitle), {
  onEnter(args) {
    send({ type: 'title_server_update', title_id: args[0].toUInt32(),
           set_display: args[1].toInt32() !== 0 });
  },
  onLeave() {
    if (!titleUi.isNull()) {
      send({ type: 'title_table_after_server_update', table: readTable(titleUi) });
    }
  },
});

// NEVER hardcode a d3d9.dll RVA. The shared include creates a throwaway HAL
// device and resolves EndScene from vtbl[42].
// #include _endscene.js

const ACTIONS = [
  { at: 1000, kind: 'command', value: '@addtitle 4' },
  { at: 2500, kind: 'command', value: '@addtitle 5' },
  { at: 4000, kind: 'command', value: '@addtitle 6' },
  { at: 6000, kind: 'select' },
  { at: 8500, kind: 'snapshot' },
];

try {
  const endScene = resolveEndScene();
  Interceptor.attach(endScene, {
    onEnter() {
      const now = Date.now();
      if (startedAt === 0) startedAt = now;
      if (actionIndex >= ACTIONS.length) return;
      const action = ACTIONS[actionIndex];
      if (now - startedAt < action.at) return;
      actionIndex++;
      try {
        if (action.kind === 'command') {
          const result = sendCommand(action.value);
          send({ type: 'title_probe_action', command: action.value, result });
          return;
        }
        const table = readTable(titleUi);
        if (action.kind === 'select') {
          if (table === null || !table.valid || table.ids.length < 2) {
            throw new Error('no complete retained title table');
          }
          selectedTitle = table.ids.find((id) => id !== table.display_id) || table.ids[0];
          const result = fSetDisplayTitle(selectedTitle) | 0;
          send({ type: 'title_select_dispatched', title_id: selectedTitle, result, before: table });
          return;
        }
        send({ type: 'title_probe_final', selected_title: selectedTitle,
               table: table });
      } catch (error) {
        send({ type: 'title_probe_error', action: action.kind,
               error: String(error && error.stack ? error.stack : error) });
      }
    },
  });
  send({ type: 'title_probe_ready', end_scene: endScene.toString(),
         table_offset: TITLE_TABLE_OFFSET, actions: ACTIONS.length });
} catch (error) {
  send({ type: 'title_probe_setup_error',
         error: String(error && error.stack ? error.stack : error) });
}
