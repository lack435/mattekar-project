// preworld_p2_submit_gate.js -- ADR 0020 P2 safe creation-submit live gate.
//
// Run only on a disposable test account through ac-bridge run_frida_probe with
// the bridge NOT injected. This uses the native text setter and the exact
// client-owned summary/Finish listeners. It never writes widget fields and
// never assembles or sends a network message. The client performs formatting,
// credit checks, verification, submission, and automatic entry.
//
// A successful run creates and enters one disposable character.
'use strict';

const module = Process.getModuleByName('acclient.exe');
const base = module.base;

const RVA = {
  uiFlowGlobal: 0x43E72C,
  playerSystemGlobal: 0x47119C,
  queueUiMode: 0x2A1740,
  setProgressState: 0x0E86A0,
  pStringWideCtor: 0x002730,
  pStringWideDtor: 0x0011B0,
  setText: 0x06A740,
  summaryListener: 0x07C300,
  mainListener: 0x0EA0E0,
  doFinish: 0x0E9E00,
  sendCharGenResult: 0x147630,
  recvVerification: 0x0E9CC0,
  verificationNotice: 0x2B0610,
  logOnCharacter: 0x160600,
  sendEnterWorld: 0x147780,
};

const MODE = {
  gameplay: 0x10000008,
  characterManagement: 0x1000000A,
  characterGeneration: 0x1000000B,
};

const REQUESTED_NAME = 'PtwoGateLarch';

const queueUiMode = new NativeFunction(
  base.add(RVA.queueUiMode), 'void', ['uint32'], 'mscdecl');
const setProgressState = new NativeFunction(
  base.add(RVA.setProgressState), 'void', ['pointer', 'uint32'], 'thiscall');
const pStringWideCtor = new NativeFunction(
  base.add(RVA.pStringWideCtor), 'void', ['pointer', 'pointer'], 'thiscall');
const pStringWideDtor = new NativeFunction(
  base.add(RVA.pStringWideDtor), 'void', ['pointer'], 'thiscall');
const setText = new NativeFunction(
  base.add(RVA.setText), 'void', ['pointer', 'pointer'], 'thiscall');
const summaryListener = new NativeFunction(
  base.add(RVA.summaryListener), 'void', ['pointer', 'pointer'], 'thiscall');
const mainListener = new NativeFunction(
  base.add(RVA.mainListener), 'void', ['pointer', 'pointer'], 'thiscall');

let sawFinish = false;
let sawCreditCheck = false;
let sawSend = false;
let verificationResponse = 0;
let enteredGid = 0;
let logonGids = [];
let finishListenerDispatched = false;
let pendingObserved = false;
let submitStartedAt = 0;

Interceptor.attach(base.add(RVA.doFinish), {
  onEnter(args) {
    sawFinish = true;
    sawCreditCheck = args[0].toInt32() !== 0;
    send({
      type: 'trace',
      call: 'gmCharGenMainUI::DoFinish',
      creditCheck: sawCreditCheck,
    });
  },
});

Interceptor.attach(base.add(RVA.sendCharGenResult), {
  onEnter() {
    sawSend = true;
    send({ type: 'trace', call: 'Proto_UI::SendCharGenResult' });
  },
});

Interceptor.attach(base.add(RVA.recvVerification), {
  onEnter(args) {
    verificationResponse = args[0].toUInt32() >>> 0;
    send({
      type: 'trace',
      call: 'gmCharGenMainUI::RecvNotice_CharGenVerificationResponse',
      response: verificationResponse,
    });
  },
});

Interceptor.attach(base.add(RVA.verificationNotice), {
  onEnter(args) {
    send({
      type: 'trace',
      call: 'CM_CharGen::SendNotice_CharGenVerificationResponse',
      response: args[0].toUInt32() >>> 0,
    });
  },
});

Interceptor.attach(base.add(RVA.logOnCharacter), {
  onEnter(args) {
    const gid = args[0].toUInt32() >>> 0;
    logonGids.push(gid);
    send({
      type: 'trace',
      call: 'CPlayerSystem::LogOnCharacter',
      gid: '0x' + gid.toString(16),
    });
  },
});

Interceptor.attach(base.add(RVA.sendEnterWorld), {
  onEnter(args) {
    enteredGid = args[0].toUInt32() >>> 0;
    send({
      type: 'trace',
      call: 'Proto_UI::SendEnterWorld',
      gid: '0x' + enteredGid.toString(16),
    });
  },
});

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
    state: state.toString(),
    progress: currentUi.isNull() ? 0 : readU32(currentUi.add(0xF8)),
    summary: summary.toString(),
    nameBox: summary.isNull() ? '0x0' : readPointer(summary.add(0x608)).toString(),
    finishButton: currentUi.isNull() ? '0x0' : readPointer(currentUi.add(0xE8)).toString(),
    nameEntered: summary.isNull() ? 0 : summary.add(0x61C).readU8(),
    name: state.isNull() ? '<absent>' : readName(state),
    verification: state.isNull() ? 0xFFFFFFFF : readU32(state.add(0x220)),
    primaryCredits: state.isNull() ? -1 : state.add(0x1A0).readS32(),
    skillCredits: state.isNull() ? -1 : state.add(0x1B4).readS32(),
    createAsAdmin: state.isNull() ? -1 : state.add(0x224).readS32(),
    createAsEnvoy: state.isNull() ? -1 : state.add(0x228).readS32(),
  };
}

function makeElementMessage(elementId, element, message) {
  const info = Memory.alloc(0x28);
  info.writeByteArray(new Uint8Array(0x28));
  info.writeU32(elementId >>> 0);
  info.add(4).writePointer(element);
  info.add(8).writeU32(message >>> 0);
  return info;
}

function setNativeText(nameBox, text) {
  const storage = Memory.alloc(Process.pointerSize);
  const wideText = Memory.allocUtf16String(text);
  pStringWideCtor(storage, wideText);
  try {
    setText(nameBox, storage);
  } finally {
    pStringWideDtor(storage);
  }
}

function fail(stage, error) {
  send({
    type: 'verdict',
    ok: false,
    gate: 'safe_submit',
    stage: stage,
    error: String(error && error.stack ? error.stack : error),
    sawFinish: sawFinish,
    sawCreditCheck: sawCreditCheck,
    sawSend: sawSend,
    finishListenerDispatched: finishListenerDispatched,
    pendingObserved: pendingObserved,
    verificationResponse: verificationResponse,
    enteredGid: '0x' + enteredGid.toString(16),
  });
  if (verificationResponse !== 1) {
    try {
      queueUiMode(MODE.characterManagement);
    } catch (ignored) {
    }
  }
}

let phase = 0;
let phaseFrames = 0;
let completed = false;
let clientAuthoredName = '';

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
          now.nameBox === '0x0' ||
          now.finishButton === '0x0') {
        if (phaseFrames > 300) throw new Error('character generation did not become ready');
        return;
      }
      send(snapshot('default_character_generation'));
      setProgressState(ptr(now.currentUi), 6);
      phase = 2;
      phaseFrames = 0;
      return;
    }

    if (phase === 2) {
      if (now.mode !== MODE.characterGeneration || now.progress !== 6) {
        if (phaseFrames > 300) throw new Error('summary page did not become active');
        return;
      }
      const currentUi = ptr(now.currentUi);
      const summary = ptr(now.summary);
      const nameBox = ptr(now.nameBox);
      const finishButton = ptr(now.finishButton);

      setNativeText(nameBox, REQUESTED_NAME);
      summaryListener(
        summary,
        makeElementMessage(0x10000402, nameBox, 0x12));

      const authored = snapshot('client_authored_summary');
      send(authored);
      clientAuthoredName = authored.name;
      if (authored.nameEntered !== 1 || clientAuthoredName.length === 0) {
        throw new Error('native summary listener did not accept the client text');
      }
      if (authored.primaryCredits !== 0) {
        throw new Error('default proposal unexpectedly retained attribute credits');
      }
      if (authored.skillCredits <= 0) {
        throw new Error('default proposal did not exercise unused skill credits');
      }
      if (authored.createAsAdmin !== 0 || authored.createAsEnvoy !== 0) {
        throw new Error('privilege-only creation flags were nonzero');
      }

      phase = 3;
      phaseFrames = 0;
      finishListenerDispatched = true;
      submitStartedAt = Date.now();
      mainListener(
        currentUi,
        makeElementMessage(0x100003C8, finishButton, 1));
      const afterFinish = snapshot('after_native_finish_listener');
      pendingObserved = afterFinish.verification === 2;
      send(afterFinish);
      if (!pendingObserved) {
        throw new Error('native Finish listener did not enter pending verification');
      }
      return;
    }

    if (phase === 3) {
      if (verificationResponse > 1) {
        completed = true;
        throw new Error('native verification rejected the proposal: ' +
                        verificationResponse);
      }
      if (now.mode === MODE.gameplay &&
          finishListenerDispatched &&
          pendingObserved &&
          verificationResponse === 1 &&
          enteredGid !== 0 &&
          logonGids.indexOf(enteredGid) >= 0) {
        completed = true;
        send(snapshot('automatic_entry_gameplay'));
        send({
          type: 'verdict',
          ok: true,
          gate: 'safe_submit',
          requestedName: REQUESTED_NAME,
          clientAuthoredName: clientAuthoredName,
          creditCheck: true,
          unusedSkillCreditsAccepted: true,
          privilegeFlagsZero: true,
          verificationResponse: verificationResponse,
          enteredGid: '0x' + enteredGid.toString(16),
          automaticEntry: true,
          processAlive: true,
          hookObservation: {
            doFinish: sawFinish,
            sendCharGenResult: sawSend,
          },
        });
        return;
      }
      if (Date.now() - submitStartedAt > 20000) {
        completed = true;
        throw new Error('submission remained indeterminate through the live timeout');
      }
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
    gate: 'safe_submit',
    endScene: endScene.toString(),
    endSceneRva: endSceneRva(endScene),
  });
} catch (error) {
  completed = true;
  fail('resolve_endscene', error);
}
