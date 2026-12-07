// world_map_fellowship_update_probe.js -- ADR 0026 P6 update-cadence proof.
//
// Extends the bounded fellowship observer and changes then restores the local
// member's health through client-native test-server commands.
'use strict';

// #include world_map_fellowship_probe.js

const UPDATE_ACTION_RVA = {
  getCommunication: 0x16f230,
  onChatCommand: 0x1821a0,
  pstringCtorW: 0x2730,
  pstringDtorW: 0x11b0,
};

const fUpdateGetCommunication = new NativeFunction(
  BASE.add(UPDATE_ACTION_RVA.getCommunication), 'pointer', [], 'mscdecl');
const fUpdateOnChatCommand = new NativeFunction(
  BASE.add(UPDATE_ACTION_RVA.onChatCommand), 'int',
  ['pointer', 'pointer', 'int'], 'thiscall');
const fUpdatePStringCtorW = new NativeFunction(
  BASE.add(UPDATE_ACTION_RVA.pstringCtorW), 'void',
  ['pointer', 'pointer'], 'thiscall');
const fUpdatePStringDtorW = new NativeFunction(
  BASE.add(UPDATE_ACTION_RVA.pstringDtorW), 'void', ['pointer'], 'thiscall');

const UPDATE_ACTIONS = [
  { at_ms: 1000, command: '@sethealth 20' },
  { at_ms: 7000, command: '@heal' },
];

function sendUpdateCommand(text) {
  const communication = fUpdateGetCommunication();
  if (communication.isNull()) throw new Error('communication system is null');
  const wide = Memory.allocUtf16String(text);
  const pstring = Memory.alloc(Process.pointerSize);
  pstring.writePointer(NULL);
  fUpdatePStringCtorW(pstring, wide);
  try {
    return fUpdateOnChatCommand(communication, pstring, 0) | 0;
  } finally {
    fUpdatePStringDtorW(pstring);
  }
}

let updateStartMs = 0;
let nextUpdateAction = 0;

try {
  const updateEndScene = fellowshipEndScene;
  if (updateEndScene.isNull()) throw new Error('base EndScene is unavailable');
  Interceptor.attach(updateEndScene, {
    onEnter() {
      const now = Date.now();
      if (updateStartMs === 0) updateStartMs = now;
      if (nextUpdateAction >= UPDATE_ACTIONS.length) return;
      const action = UPDATE_ACTIONS[nextUpdateAction];
      if (now - updateStartMs < action.at_ms) return;
      nextUpdateAction++;
      try {
        const result = sendUpdateCommand(action.command);
        send({
          type: 'world_map_fellowship_update_action',
          elapsed_ms: now - updateStartMs,
          command: action.command,
          result: result,
        });
      } catch (error) {
        send({
          type: 'world_map_fellowship_update_action_error',
          elapsed_ms: now - updateStartMs,
          command: action.command,
          error: String(error && error.stack ? error.stack : error),
        });
      }
    },
  });
  send({
    type: 'world_map_fellowship_update_ready',
    actions: UPDATE_ACTIONS,
  });
} catch (error) {
  send({
    type: 'world_map_fellowship_update_error',
    error: String(error && error.stack ? error.stack : error),
  });
}
