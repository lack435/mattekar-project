// preworld_p2_apply_gate.js -- ADR 0020 P2 native proposal-apply live gate.
//
// Run through ac-bridge run_frida_probe with the bridge NOT injected. The
// probe opens character generation and applies a bounded draft exclusively
// through client-owned state setters and appearance-page listeners/helpers.
// It verifies the client-authored state and preview, then cancels. It never
// writes client fields, submits, creates, or sends a packet.
'use strict';

const module = Process.getModuleByName('acclient.exe');
const base = module.base;

const RVA = {
  uiFlowGlobal: 0x43E72C,
  playerSystemGlobal: 0x47119C,
  queueUiMode: 0x2A1740,
  getElementById: 0x063C00,
  appearanceShade: 0x07CC10,
  appearanceChoice: 0x07E100,
  appearanceCategory: 0x07E610,
  appearanceListener: 0x07F2E0,
  setSkinShade: 0x1C4830,
  setHairShade: 0x1C4860,
  setHairColor: 0x1C4890,
  setEyeColor: 0x1C48B0,
  setSkillLevel: 0x1C4C00,
  setName: 0x1C4CF0,
  setStartArea: 0x1C4FE0,
  setStrength: 0x1C5640,
  setEndurance: 0x1C56C0,
  setCoordination: 0x1C5740,
  setQuickness: 0x1C57C0,
  setFocus: 0x1C5840,
  setSelf: 0x1C58C0,
  setTemplate: 0x1C6A40,
  fitTemplate: 0x1C7110,
  setGender: 0x1C7480,
  setHeritage: 0x1C7780,
};

const MODE = {
  characterManagement: 0x1000000A,
  characterGeneration: 0x1000000B,
};

const CATEGORY = {
  hair: 1,
  eyeColor: 2,
  eyes: 3,
  nose: 4,
  mouth: 5,
  headgear: 6,
  shirt: 7,
  trousers: 8,
  footwear: 9,
};

const CATEGORY_PANEL_OFFSET = {
  1: 0x624,
  2: 0x628,
  3: 0x628,
  4: 0x62C,
  5: 0x630,
  6: 0x638,
  7: 0x63C,
  8: 0x640,
  9: 0x644,
};

const DRAFT_NAME = 'P2ApplyDraft';

function native(rva, returnType, argumentTypes, abi) {
  return new NativeFunction(
    base.add(rva), returnType, argumentTypes, abi || 'thiscall');
}

const queueUiMode = native(
  RVA.queueUiMode, 'void', ['uint32'], 'mscdecl');
const getElementById = native(
  RVA.getElementById, 'pointer', ['pointer', 'uint32']);
const appearanceShade = native(
  RVA.appearanceShade, 'void', ['pointer', 'double']);
const appearanceChoice = native(
  RVA.appearanceChoice, 'void', ['pointer', 'int']);
const appearanceCategory = native(
  RVA.appearanceCategory, 'void', ['pointer', 'uint32']);
const appearanceListener = native(
  RVA.appearanceListener, 'void', ['pointer', 'pointer']);
const setSkinShade = native(
  RVA.setSkinShade, 'void', ['pointer', 'double']);
const setHairShade = native(
  RVA.setHairShade, 'void', ['pointer', 'double']);
const setHairColor = native(
  RVA.setHairColor, 'void', ['pointer', 'int']);
const setEyeColor = native(
  RVA.setEyeColor, 'void', ['pointer', 'int']);
const setSkillLevel = native(
  RVA.setSkillLevel, 'int', ['pointer', 'uint32', 'int']);
const setName = native(
  RVA.setName, 'void', ['pointer', 'pointer']);
const setStartArea = native(
  RVA.setStartArea, 'void', ['pointer', 'int']);
const setTemplate = native(
  RVA.setTemplate, 'void', ['pointer', 'int', 'uint8']);
const fitTemplate = native(
  RVA.fitTemplate, 'void', ['pointer']);
const setGender = native(
  RVA.setGender, 'void', ['pointer', 'int']);
const setHeritage = native(
  RVA.setHeritage, 'void', ['pointer', 'int']);
const attributeSetters = [
  native(RVA.setStrength, 'int', ['pointer', 'int', 'uint8']),
  native(RVA.setEndurance, 'int', ['pointer', 'int', 'uint8']),
  native(RVA.setCoordination, 'int', ['pointer', 'int', 'uint8']),
  native(RVA.setQuickness, 'int', ['pointer', 'int', 'uint8']),
  native(RVA.setFocus, 'int', ['pointer', 'int', 'uint8']),
  native(RVA.setSelf, 'int', ['pointer', 'int', 'uint8']),
];

function readPointer(address) {
  try {
    return ptr(address).readPointer();
  } catch (error) {
    return NULL;
  }
}

function readU32(address, fallback) {
  try {
    return ptr(address).readU32() >>> 0;
  } catch (error) {
    return fallback === undefined ? 0 : fallback;
  }
}

function readS32(address, fallback) {
  try {
    return ptr(address).readS32();
  } catch (error) {
    return fallback === undefined ? 0 : fallback;
  }
}

function readF64(address, fallback) {
  try {
    return ptr(address).readDouble();
  } catch (error) {
    return fallback === undefined ? 0 : fallback;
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

function context() {
  const flow = readPointer(base.add(RVA.uiFlowGlobal));
  const playerSystem = readPointer(base.add(RVA.playerSystemGlobal));
  const currentUi = flow.isNull() ? NULL : readPointer(flow.add(0x94));
  const state = playerSystem.isNull() ? NULL : readPointer(playerSystem.add(0x2C));
  const page = currentUi.isNull() ? NULL : readPointer(currentUi.add(0xBC));
  return {
    mode: flow.isNull() ? 0 : readU32(flow.add(0x8C)),
    currentUi: currentUi,
    state: state,
    page: page,
  };
}

function snapshotState(state) {
  const skillCount = readU32(state.add(0x1AC), 129);
  if (skillCount > 128) throw new Error('skill count exceeds bound');
  const levels = readPointer(state.add(0x1B0));
  const skillLevels = [];
  for (let index = 0; index < skillCount; ++index) {
    skillLevels.push(readU32(levels.add(index * 4)));
  }
  return {
    heritage: readU32(state.add(0xD4)),
    gender: readU32(state.add(0xD8)),
    eyes: readS32(state.add(0xDC)),
    nose: readS32(state.add(0xE0)),
    mouth: readS32(state.add(0xE4)),
    hairColor: readS32(state.add(0xE8)),
    eyeColor: readS32(state.add(0xEC)),
    hairStyle: readS32(state.add(0xF0)),
    headgearStyle: readS32(state.add(0xF4)),
    headgearColor: readS32(state.add(0xF8)),
    shirtStyle: readS32(state.add(0xFC)),
    shirtColor: readS32(state.add(0x100)),
    trousersStyle: readS32(state.add(0x104)),
    trousersColor: readS32(state.add(0x108)),
    footwearStyle: readS32(state.add(0x10C)),
    footwearColor: readS32(state.add(0x110)),
    skinShade: readF64(state.add(0x148)),
    hairShade: readF64(state.add(0x150)),
    headgearShade: readF64(state.add(0x158)),
    shirtShade: readF64(state.add(0x160)),
    trousersShade: readF64(state.add(0x168)),
    footwearShade: readF64(state.add(0x170)),
    template: readS32(state.add(0x180)),
    attributes: [
      readU32(state.add(0x184)),
      readU32(state.add(0x188)),
      readU32(state.add(0x18C)),
      readU32(state.add(0x190)),
      readU32(state.add(0x194)),
      readU32(state.add(0x198)),
    ],
    remainingAttributeCredits: readS32(state.add(0x1A0)),
    skillCount: skillCount,
    skillLevels: skillLevels,
    totalSkillCredits: readS32(state.add(0x1B4)),
    remainingSkillCredits: readS32(state.add(0x1B8)),
    name: readName(state),
    startArea: readU32(state.add(0x1F8)),
    verification: readU32(state.add(0x220)),
    createAsAdmin: readU32(state.add(0x224)),
    createAsEnvoy: readU32(state.add(0x228)),
  };
}

function snapshotPreview(page) {
  const view = readPointer(page.add(0x668));
  const playerObject = view.isNull() ? NULL : readPointer(view.add(8));
  const partArray = playerObject.isNull() ? NULL : readPointer(playerObject.add(16));
  const setup = partArray.isNull() ? NULL : readPointer(partArray.add(84));
  const parts = partArray.isNull() ? NULL : readPointer(partArray.add(92));
  const partCount = partArray.isNull() ? 0 : readU32(partArray.add(88), 129);
  if (view.isNull() || playerObject.isNull() || partArray.isNull() ||
      setup.isNull() || parts.isNull() || partCount === 0 || partCount > 128) {
    throw new Error('preview chain is incomplete');
  }
  let didHash = 2166136261 >>> 0;
  let liveParts = 0;
  for (let index = 0; index < partCount; ++index) {
    const part = readPointer(parts.add(index * 4));
    if (part.isNull()) continue;
    let degrade = readU32(part.add(20));
    if (degrade > 16) degrade = 0;
    const graphics = readPointer(part.add(32));
    const graphic = graphics.isNull()
      ? NULL
      : readPointer(graphics.add(degrade * 4));
    if (graphic.isNull()) continue;
    liveParts++;
    didHash ^= readU32(graphic.add(40));
    didHash = Math.imul(didHash, 16777619) >>> 0;
  }
  return {
    playerObject: playerObject.toString(),
    setupId: readU32(setup.add(40)),
    partCount: partCount,
    liveParts: liveParts,
    didHash: '0x' + didHash.toString(16),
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

function nextIndex(current, count) {
  if (count <= 1) return current;
  return current < 0 || current + 1 >= count ? 0 : current + 1;
}

function advanceCategory(page, category) {
  appearanceCategory(page, category);
  const panelOffset = CATEGORY_PANEL_OFFSET[category];
  const panel = panelOffset === undefined
    ? NULL
    : readPointer(page.add(panelOffset));
  const nextButton = panel.isNull()
    ? NULL
    : getElementById(panel, 0x1000030B);
  if (nextButton.isNull()) {
    throw new Error('native Next control is absent for category ' + category);
  }
  appearanceListener(
    page, makeElementMessage(0x1000030B, nextButton, 1));
}

function setCategoryColor(page, state, category, stateOffset, countOffset) {
  appearanceCategory(page, category);
  const count = readS32(page.add(countOffset));
  const current = readS32(state.add(stateOffset));
  appearanceChoice(page, nextIndex(current, count));
}

function changedFields(before, after) {
  const names = [
    'eyes', 'nose', 'mouth', 'hairColor', 'eyeColor', 'hairStyle',
    'headgearStyle', 'headgearColor', 'shirtStyle', 'shirtColor',
    'trousersStyle', 'trousersColor', 'footwearStyle', 'footwearColor',
    'skinShade', 'hairShade', 'headgearShade', 'shirtShade',
    'trousersShade', 'footwearShade',
  ];
  const changed = [];
  for (let index = 0; index < names.length; ++index) {
    if (before[names[index]] !== after[names[index]]) {
      changed.push(names[index]);
    }
  }
  if (JSON.stringify(before.skillLevels) !== JSON.stringify(after.skillLevels)) {
    changed.push('skillLevels');
  }
  if (before.name !== after.name) changed.push('name');
  return changed;
}

function shiftedShade(value) {
  return value <= 0.8 ? value + 0.1 : value - 0.1;
}

function applyDraft(state, page, before) {
  setHeritage(state, before.heritage);
  setGender(state, before.gender);
  setTemplate(state, before.template, 0);
  fitTemplate(state);
  setStartArea(state, before.startArea);
  for (let index = 0; index < attributeSetters.length; ++index) {
    if (attributeSetters[index](state, before.attributes[index], 0) === 0) {
      throw new Error('attribute setter rejected index ' + index);
    }
  }

  let changedSkill = -1;
  for (let index = 0; index < before.skillCount; ++index) {
    const level = before.skillLevels[index];
    if (level >= 1 && level <= 3 &&
        setSkillLevel(state, index, level) === 0) {
      throw new Error('skill setter rejected existing level at ' + index);
    }
  }
  for (let index = 0; index < before.skillCount; ++index) {
    if (before.skillLevels[index] === 1 &&
        setSkillLevel(state, index, 2) !== 0) {
      changedSkill = index;
      break;
    }
  }

  setName(state, Memory.allocUtf8String(DRAFT_NAME));

  advanceCategory(page, CATEGORY.hair);
  setCategoryColor(page, state, CATEGORY.hair, 0xE8, 0x708);
  setHairShade(state, shiftedShade(readF64(state.add(0x150))));
  setSkinShade(state, shiftedShade(readF64(state.add(0x148))));

  setCategoryColor(page, state, CATEGORY.eyeColor, 0xEC, 0x720);
  advanceCategory(page, CATEGORY.eyes);
  advanceCategory(page, CATEGORY.nose);
  advanceCategory(page, CATEGORY.mouth);

  const clothing = [
    { category: CATEGORY.headgear, colorOffset: 0xF8, countOffset: 0x780,
      shadeOffset: 0x158 },
    { category: CATEGORY.shirt, colorOffset: 0x100, countOffset: 0x798,
      shadeOffset: 0x160 },
    { category: CATEGORY.trousers, colorOffset: 0x108, countOffset: 0x7B0,
      shadeOffset: 0x168 },
    { category: CATEGORY.footwear, colorOffset: 0x110, countOffset: 0x7C8,
      shadeOffset: 0x170 },
  ];
  for (let index = 0; index < clothing.length; ++index) {
    const item = clothing[index];
    advanceCategory(page, item.category);
    setCategoryColor(
      page, state, item.category, item.colorOffset, item.countOffset);
    appearanceCategory(page, item.category);
    appearanceShade(page, shiftedShade(readF64(state.add(item.shadeOffset))));
  }
  return changedSkill;
}

let phase = 0;
let frames = 0;
let completed = false;
let before = null;
let beforePreview = null;
let changedSkill = -1;

function fail(stage, error) {
  send({
    type: 'verdict',
    ok: false,
    gate: 'native_proposal_apply',
    stage: stage,
    error: String(error && error.stack ? error.stack : error),
  });
  try {
    queueUiMode(MODE.characterManagement);
  } catch (ignored) {
  }
}

function advance() {
  if (completed) return;
  frames++;
  try {
    const now = context();
    if (phase === 0) {
      if (now.mode !== MODE.characterManagement) return;
      phase = 1;
      frames = 0;
      queueUiMode(MODE.characterGeneration);
      return;
    }
    if (phase === 1) {
      if (now.mode !== MODE.characterGeneration ||
          now.state.isNull() || now.page.isNull()) {
        if (frames > 300) {
          throw new Error('character generation did not become ready');
        }
        return;
      }
      before = snapshotState(now.state);
      beforePreview = snapshotPreview(now.page);
      if (before.createAsAdmin !== 0 || before.createAsEnvoy !== 0) {
        throw new Error('privilege-only flags were nonzero before apply');
      }
      send({ type: 'state', label: 'before_native_apply', state: before });
      send({ type: 'preview', label: 'before_native_apply',
             preview: beforePreview });
      changedSkill = applyDraft(now.state, now.page, before);
      phase = 2;
      frames = 0;
      return;
    }
    if (phase === 2) {
      if (frames < 3) return;
      const after = snapshotState(now.state);
      const afterPreview = snapshotPreview(now.page);
      const changed = changedFields(before, after);
      send({ type: 'state', label: 'after_native_apply', state: after });
      send({ type: 'preview', label: 'after_native_apply',
             preview: afterPreview });
      if (after.createAsAdmin !== 0 || after.createAsEnvoy !== 0) {
        throw new Error('native apply changed privilege-only flags');
      }
      if (after.name.length === 0 || after.name === before.name) {
        throw new Error('native name setter did not author a normalized draft');
      }
      if (changed.length < 10) {
        throw new Error(
          'native apply changed too few proposal fields: ' + changed.join(','));
      }
      if (afterPreview.playerObject !== beforePreview.playerObject ||
          afterPreview.setupId === 0 || afterPreview.liveParts === 0) {
        throw new Error('native preview stopped being authoritative');
      }
      phase = 3;
      frames = 0;
      send({
        type: 'apply_evidence',
        changedFields: changed,
        changedSkill: changedSkill,
        privilegeFlagsZero: true,
        previewChanged:
          afterPreview.didHash !== beforePreview.didHash,
      });
      queueUiMode(MODE.characterManagement);
      return;
    }
    if (phase === 3) {
      if (now.mode !== MODE.characterManagement || now.currentUi.isNull()) {
        if (frames > 300) {
          throw new Error('Cancel did not return to character management');
        }
        return;
      }
      completed = true;
      send({
        type: 'verdict',
        ok: true,
        gate: 'native_proposal_apply',
        nativeSettersOnly: true,
        clientAuthoredEchoVerified: true,
        changedSkill: changedSkill,
        returnedToCharacterManagement: true,
        processAlive: true,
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
    gate: 'native_proposal_apply',
    endScene: endScene.toString(),
    endSceneRva: endSceneRva(endScene),
  });
} catch (error) {
  completed = true;
  fail('resolve_endscene', error);
}
