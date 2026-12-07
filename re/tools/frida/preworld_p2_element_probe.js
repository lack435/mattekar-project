// preworld_p2_element_probe.js -- inspect native appearance control ownership.
'use strict';

const module = Process.getModuleByName('acclient.exe');
const base = module.base;

const RVA = {
  uiFlowGlobal: 0x43E72C,
  playerSystemGlobal: 0x47119C,
  queueUiMode: 0x2A1740,
  getElementById: 0x063C00,
};

const MODE = {
  characterManagement: 0x1000000A,
  characterGeneration: 0x1000000B,
};

const queueUiMode = new NativeFunction(
  base.add(RVA.queueUiMode), 'void', ['uint32'], 'mscdecl');
const getElementById = new NativeFunction(
  base.add(RVA.getElementById), 'pointer',
  ['pointer', 'uint32'], 'thiscall');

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

function invokeVirtual(object, byteOffset, returnType, argumentTypes, args) {
  if (object.isNull()) return NULL;
  const vftable = readPointer(object);
  const target = readPointer(vftable.add(byteOffset));
  if (target.isNull()) return NULL;
  const fn = new NativeFunction(
    target, returnType, ['pointer'].concat(argumentTypes), 'thiscall');
  return fn.apply(null, [object].concat(args));
}

function describeElement(searchRoot, id, stored) {
  const raw = getElementById(searchRoot, id);
  let promoted = NULL;
  let parent = NULL;
  let parentId = 0;
  if (!raw.isNull()) {
    promoted = invokeVirtual(raw, 0x94, 'pointer', ['uint32'], [1]);
    if (!promoted.isNull()) {
      parent = invokeVirtual(promoted, 0xA0, 'pointer', [], []);
      if (!parent.isNull()) parentId = readU32(parent.add(0x2E4));
    }
  }
  return {
    id: '0x' + id.toString(16),
    raw: raw.toString(),
    promoted: promoted.toString(),
    stored: stored.toString(),
    promotedMatchesStored: promoted.equals(stored),
    parent: parent.toString(),
    parentId: '0x' + parentId.toString(16),
  };
}

function describeSkillList() {
  const playerSystem = readPointer(base.add(RVA.playerSystemGlobal));
  const state = playerSystem.isNull()
    ? NULL
    : readPointer(playerSystem.add(0x2C));
  const list = state.isNull() ? NULL : state.add(0x1C0);
  const head = list.isNull() ? NULL : readPointer(list.add(4));
  const words = [];
  const recordWords = [];
  let recordName = '<absent>';
  let record = NULL;
  if (!head.isNull()) {
    for (let index = 0; index < 16; ++index) {
      words.push('0x' + readU32(head.add(index * 4)).toString(16));
    }
    record = readPointer(head);
    if (!record.isNull()) {
      for (let index = 0; index < 16; ++index) {
        recordWords.push('0x' + readU32(record.add(index * 4)).toString(16));
      }
      try {
        recordName = record.readUtf8String(30);
      } catch (error) {
        recordName = '<unreadable>';
      }
    }
  }
  return {
    state: state.toString(),
    list: list.toString(),
    vftable: list.isNull() ? '0x0' : readPointer(list).toString(),
    head: head.toString(),
    tail: list.isNull() ? '0x0' : readPointer(list.add(8)).toString(),
    count: list.isNull() ? 0 : readU32(list.add(12)),
    headWords: words,
    firstRecord: record.toString(),
    firstRecordWords: recordWords,
    firstRecordName: recordName,
  };
}

let phase = 0;
let frames = 0;
let completed = false;

function advance() {
  if (completed) return;
  frames++;
  try {
    const flow = readPointer(base.add(RVA.uiFlowGlobal));
    const mode = flow.isNull() ? 0 : readU32(flow.add(0x8C));
    const currentUi = flow.isNull() ? NULL : readPointer(flow.add(0x94));
    const page = currentUi.isNull() ? NULL : readPointer(currentUi.add(0xBC));
    if (phase === 0) {
      if (mode !== MODE.characterManagement) return;
      phase = 1;
      frames = 0;
      queueUiMode(MODE.characterGeneration);
      return;
    }
    if (phase === 1) {
      if (mode !== MODE.characterGeneration || page.isNull()) {
        if (frames > 300) throw new Error('appearance page did not become ready');
        return;
      }
      const ids = [
        0x1000030A, 0x1000030B,
        0x100003AF, 0x100003B0, 0x100003B1, 0x100003B2,
        0x100003B5, 0x100003B6, 0x100003B7, 0x100003B8,
      ];
      const storedOffsets = {
        0x100003AF: 0x624,
        0x100003B0: 0x628,
        0x100003B1: 0x62C,
        0x100003B2: 0x630,
        0x100003B5: 0x638,
        0x100003B6: 0x63C,
        0x100003B7: 0x640,
        0x100003B8: 0x644,
      };
      const elements = [];
      for (let index = 0; index < ids.length; ++index) {
        const offset = storedOffsets[ids[index]];
        const stored = offset === undefined ? NULL : readPointer(page.add(offset));
        elements.push(describeElement(page, ids[index], stored));
      }
      send({
        type: 'verdict',
        ok: true,
        gate: 'appearance_element_ownership',
        page: page.toString(),
        elements: elements,
        skillList: describeSkillList(),
      });
      completed = true;
      queueUiMode(MODE.characterManagement);
    }
  } catch (error) {
    completed = true;
    send({
      type: 'verdict',
      ok: false,
      gate: 'appearance_element_ownership',
      phase: phase,
      error: String(error && error.stack ? error.stack : error),
    });
    try {
      queueUiMode(MODE.characterManagement);
    } catch (ignored) {
    }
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
    gate: 'appearance_element_ownership',
    endScene: endScene.toString(),
  });
} catch (error) {
  completed = true;
  send({
    type: 'verdict',
    ok: false,
    gate: 'appearance_element_ownership',
    phase: 'resolve_endscene',
    error: String(error && error.stack ? error.stack : error),
  });
}
