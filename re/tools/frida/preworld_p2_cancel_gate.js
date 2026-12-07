// preworld_p2_cancel_gate.js -- ADR 0020 P2 safe Cancel live gate.
//
// Run only on a disposable test account through ac-bridge run_frida_probe with
// the bridge NOT injected. The probe opens native character generation, enters
// a draft name through CharGenState::SetName, returns through the exact
// UIFramework::QueueUIMode target used by the native confirmed-exit path,
// reopens
// character generation, and proves that the draft was discarded while the
// client remained alive. Every client call runs from EndScene.
//
// This probe never submits, creates, deletes, restores, or enters a character.
'use strict';

const module = Process.getModuleByName('acclient.exe');
const base = module.base;

const RVA = {
  uiFlowGlobal: 0x43E72C,
  playerSystemGlobal: 0x47119C,
  queueUiMode: 0x2A1740,
  setName: 0x1C4CF0,
};

const MODE = {
  characterManagement: 0x1000000A,
  characterGeneration: 0x1000000B,
};

const DRAFT_NAME = 'P2CancelDraft';

const queueUiMode = new NativeFunction(
  base.add(RVA.queueUiMode), 'void', ['uint32'], 'mscdecl');
const setName = new NativeFunction(
  base.add(RVA.setName), 'void', ['pointer', 'pointer'], 'thiscall');

function readPointer(address) {
  try {
    return ptr(address).readPointer();
  } catch (error) {
    return NULL;
  }
}

function readU32(address) {
  try {
    return ptr(address).readU32() >>> 0;
  } catch (error) {
    return 0;
  }
}

function readName(state) {
  try {
    const bytes = new Uint8Array(state.add(0x1D0).readByteArray(33));
    let result = '';
    for (let index = 0; index < bytes.length && bytes[index] !== 0; ++index) {
      result += String.fromCharCode(bytes[index]);
    }
    return result;
  } catch (error) {
    return '<unreadable>';
  }
}

function snapshot(label) {
  const flow = readPointer(base.add(RVA.uiFlowGlobal));
  const playerSystem = readPointer(base.add(RVA.playerSystemGlobal));
  const currentUi = flow.isNull() ? NULL : readPointer(flow.add(0x94));
  const state = playerSystem.isNull() ? NULL : readPointer(playerSystem.add(0x2C));
  const summary = currentUi.isNull() ? NULL : readPointer(currentUi.add(0xC4));
  return {
    type: 'snapshot',
    label: label,
    mode: flow.isNull() ? 0 : readU32(flow.add(0x8C)),
    nextMode: flow.isNull() ? 0 : readU32(flow.add(0x90)),
    currentUi: currentUi.toString(),
    playerSystem: playerSystem.toString(),
    state: state.toString(),
    progress: currentUi.isNull() ? 0 : readU32(currentUi.add(0xF8)),
    summary: summary.toString(),
    nameBox: summary.isNull() ? '0x0' : readPointer(summary.add(0x608)).toString(),
    nameEntered: summary.isNull() ? 0 : summary.add(0x61C).readU8(),
    name: state.isNull() ? '<absent>' : readName(state),
    verification: state.isNull() ? 0xFFFFFFFF : readU32(state.add(0x220)),
    primaryCredits: state.isNull() ? -1 : state.add(0x1A0).readS32(),
    skillCredits: state.isNull() ? -1 : state.add(0x1B4).readS32(),
  };
}

function fail(stage, error) {
  send({
    type: 'verdict',
    ok: false,
    stage: stage,
    error: String(error && error.stack ? error.stack : error),
  });
  try {
    queueUiMode(MODE.characterManagement);
  } catch (ignored) {
  }
}

let phase = 0;
let phaseFrames = 0;
let completed = false;
let authoredDraftName = '';

function advance() {
  if (completed) return;
  phaseFrames++;
  try {
    const now = snapshot('poll');

    if (phase === 0) {
      if (now.mode !== MODE.characterManagement) return;
      send(snapshot('initial_character_management'));
      phase = 1;
      phaseFrames = 0;
      queueUiMode(MODE.characterGeneration);
      return;
    }

    if (phase === 1) {
      if (now.mode !== MODE.characterGeneration ||
          now.currentUi === '0x0' ||
          now.summary === '0x0' ||
          now.nameBox === '0x0') {
        if (phaseFrames > 300) throw new Error('character generation did not become ready');
        return;
      }
      send(snapshot('initial_character_generation'));
      setName(ptr(now.state), Memory.allocUtf8String(DRAFT_NAME));
      const draft = snapshot('draft_entered_through_native_state_setter');
      send(draft);
      authoredDraftName = draft.name;
      if (authoredDraftName.length === 0) {
        throw new Error('native state setter did not author a draft');
      }
      phase = 2;
      phaseFrames = 0;
      queueUiMode(MODE.characterManagement);
      return;
    }

    if (phase === 2) {
      if (now.mode !== MODE.characterManagement || now.currentUi === '0x0') {
        if (phaseFrames > 300) throw new Error('Cancel did not return to character management');
        return;
      }
      send(snapshot('cancelled_character_management'));
      phase = 3;
      phaseFrames = 0;
      queueUiMode(MODE.characterGeneration);
      return;
    }

    if (phase === 3) {
      if (now.mode !== MODE.characterGeneration ||
          now.currentUi === '0x0' ||
          now.summary === '0x0') {
        if (phaseFrames > 300) throw new Error('reopened character generation did not become ready');
        return;
      }
      const reopened = snapshot('reopened_character_generation');
      send(reopened);
      const ok =
        reopened.name !== authoredDraftName &&
        reopened.verification === 0;
      phase = 4;
      phaseFrames = 0;
      queueUiMode(MODE.characterManagement);
      if (!ok) {
        throw new Error('cancelled draft survived native mode replacement');
      }
      return;
    }

    if (phase === 4) {
      if (now.mode !== MODE.characterManagement || now.currentUi === '0x0') {
        if (phaseFrames > 300) throw new Error('cleanup did not return to character management');
        return;
      }
      completed = true;
      send(snapshot('cleanup_character_management'));
      send({
        type: 'verdict',
        ok: true,
        gate: 'safe_cancel',
        requestedDraft: DRAFT_NAME,
        clientAuthoredDraft: authoredDraftName,
        processAlive: true,
        returnedToCharacterManagement: true,
        draftDiscarded: true,
      });
    }
  } catch (error) {
    completed = true;
    fail('phase_' + phase, error);
  }
}

// #include _endscene.js

try {
  const endScene = resolveEndScene();
  Interceptor.attach(endScene, {
    onEnter() {
      advance();
    },
  });
  send({
    type: 'ready',
    gate: 'safe_cancel',
    endScene: endScene.toString(),
    endSceneRva: endSceneRva(endScene),
  });
} catch (error) {
  completed = true;
  fail('resolve_endscene', error);
}
