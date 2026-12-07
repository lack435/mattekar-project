// world_map_fellowship_lifecycle_probe.js -- ADR 0026 P6 lifecycle matrix.
//
// Extends the bounded fellowship observer with three client-native test-server
// teleports: surface-to-surface, enclosed dungeon, and surface return. The
// controlled test character and local ACE server are disposable.
'use strict';

// #include world_map_fellowship_probe.js

const ACTION_RVA = {
  getCommunication: 0x16f230,
  onChatCommand: 0x1821a0,
  pstringCtorW: 0x2730,
  pstringDtorW: 0x11b0,
};

const fGetCommunication = new NativeFunction(
  BASE.add(ACTION_RVA.getCommunication), 'pointer', [], 'mscdecl');
const fOnChatCommand = new NativeFunction(
  BASE.add(ACTION_RVA.onChatCommand), 'int', ['pointer', 'pointer', 'int'], 'thiscall');
const fPStringCtorW = new NativeFunction(
  BASE.add(ACTION_RVA.pstringCtorW), 'void', ['pointer', 'pointer'], 'thiscall');
const fPStringDtorW = new NativeFunction(
  BASE.add(ACTION_RVA.pstringDtorW), 'void', ['pointer'], 'thiscall');

const ACTIONS = [
  { at_ms: 1000, command: '@telepoi Arwic' },
  { at_ms: 9000, command: '@teledungeon Abandoned Mine' },
  { at_ms: 17000, command: '@telepoi Holtburg' },
];

function sendLifecycleCommand(text) {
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

let lifecycleStartMs = 0;
let nextAction = 0;

try {
  const lifecycleEndScene = fellowshipEndScene;
  if (lifecycleEndScene.isNull()) throw new Error('base EndScene is unavailable');
  Interceptor.attach(lifecycleEndScene, {
    onEnter() {
      const now = Date.now();
      if (lifecycleStartMs === 0) lifecycleStartMs = now;
      if (nextAction >= ACTIONS.length) return;
      const action = ACTIONS[nextAction];
      if (now - lifecycleStartMs < action.at_ms) return;
      nextAction++;
      try {
        const result = sendLifecycleCommand(action.command);
        send({
          type: 'world_map_fellowship_action',
          elapsed_ms: now - lifecycleStartMs,
          command: action.command,
          result: result,
        });
      } catch (error) {
        send({
          type: 'world_map_fellowship_action_error',
          elapsed_ms: now - lifecycleStartMs,
          command: action.command,
          error: String(error && error.stack ? error.stack : error),
        });
      }
    },
  });
  send({
    type: 'world_map_fellowship_lifecycle_ready',
    actions: ACTIONS,
  });
} catch (error) {
  send({
    type: 'world_map_fellowship_lifecycle_error',
    error: String(error && error.stack ? error.stack : error),
  });
}
