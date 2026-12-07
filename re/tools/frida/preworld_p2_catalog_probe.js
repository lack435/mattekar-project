// preworld_p2_catalog_probe.js -- ADR 0020 P2 catalog and preview live proof.
//
// Run through ac-bridge run_frida_probe with the bridge NOT injected. The
// probe opens native character generation, walks the client-loaded character
// generation catalog with hard bounds, invokes the client's own randomize
// operation, observes the resulting state and native preview object, then
// cancels back to character management. It never submits or sends a packet.
'use strict';

const module = Process.getModuleByName('acclient.exe');
const base = module.base;

const RVA = {
  uiFlowGlobal: 0x43E72C,
  playerSystemGlobal: 0x47119C,
  queueUiMode: 0x2A1740,
  randomizeCharacter: 0x1C7D60,
};

const MODE = {
  characterManagement: 0x1000000A,
  characterGeneration: 0x1000000B,
};

const LIMIT = {
  array: 4096,
  buckets: 4096,
  hashElements: 1024,
  string: 256,
};

const queueUiMode = new NativeFunction(
  base.add(RVA.queueUiMode), 'void', ['uint32'], 'mscdecl');
const randomizeCharacter = new NativeFunction(
  base.add(RVA.randomizeCharacter), 'void', ['pointer', 'uint8'], 'thiscall');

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

function readableSpan(address, length) {
  if (length === 0) return true;
  if (address.isNull()) return false;
  const range = Process.findRangeByAddress(address);
  if (range === null || range.protection.indexOf('r') < 0) return false;
  return address.add(length).compare(range.base.add(range.size)) <= 0;
}

function readPString(address) {
  const buffer = readPointer(address);
  if (buffer.isNull()) return '<absent>';
  if (readableSpan(buffer, LIMIT.string)) {
    try {
      const bytes = new Uint8Array(buffer.readByteArray(LIMIT.string));
      let result = '';
      let valid = false;
      for (let index = 0; index < bytes.length; ++index) {
        if (bytes[index] === 0) {
          valid = index !== 0;
          break;
        }
        if (bytes[index] < 0x20 || bytes[index] > 0x7E) {
          result = '';
          break;
        }
        result += String.fromCharCode(bytes[index]);
      }
      if (valid && result.length !== 0) return result;
    } catch (error) {
    }
  }
  const length = readU32(buffer.add(8), LIMIT.string + 1);
  if (length === 0 || length > LIMIT.string ||
      !readableSpan(buffer.add(0x14), length)) {
    return '<invalid>';
  }
  try {
    const bytes = new Uint8Array(buffer.add(0x14).readByteArray(length));
    let result = '';
    for (let index = 0; index < bytes.length && bytes[index] !== 0; ++index) {
      result += String.fromCharCode(bytes[index]);
    }
    return result;
  } catch (error) {
    return '<unreadable>';
  }
}

function readFixedAnsi(address, capacity) {
  try {
    const bytes = new Uint8Array(address.readByteArray(capacity));
    let result = '';
    for (let index = 0; index < bytes.length && bytes[index] !== 0; ++index) {
      result += String.fromCharCode(bytes[index]);
    }
    return result;
  } catch (error) {
    return '<unreadable>';
  }
}

function smartArray(address, stride, label) {
  const data = readPointer(address);
  const count = readU32(address.add(8), LIMIT.array + 1);
  if (count > LIMIT.array) {
    throw new Error(label + ' count exceeds bound: ' + count);
  }
  if (count !== 0 && !readableSpan(data, count * stride)) {
    throw new Error(label + ' data span is not readable');
  }
  return { data: data, count: count, stride: stride };
}

function walkHashTable(address, label, visit) {
  // HashTable owns an IntrusiveHashTable subobject at +4. In that subobject,
  // m_buckets is +96, m_numBuckets is +104, and m_numElements is +108.
  const intrusive = address.add(4);
  const buckets = readPointer(intrusive.add(96));
  const numBuckets = readU32(intrusive.add(104), LIMIT.buckets + 1);
  const numElements = readU32(intrusive.add(108), LIMIT.hashElements + 1);
  if (numBuckets > LIMIT.buckets) {
    throw new Error(label + ' bucket count exceeds bound: ' + numBuckets);
  }
  if (numElements > LIMIT.hashElements) {
    throw new Error(label + ' element count exceeds bound: ' + numElements);
  }
  if (numBuckets !== 0 && !readableSpan(buckets, numBuckets * 4)) {
    throw new Error(label + ' bucket span is not readable');
  }

  const seen = {};
  let visited = 0;
  for (let bucket = 0; bucket < numBuckets; ++bucket) {
    let node = readPointer(buckets.add(bucket * 4));
    while (!node.isNull()) {
      const key = node.toString();
      if (seen[key]) throw new Error(label + ' contains a node cycle');
      seen[key] = true;
      if (!readableSpan(node, 12)) {
        throw new Error(label + ' node is not readable');
      }
      visit(node, readU32(node));
      visited++;
      if (visited > LIMIT.hashElements || visited > numElements) {
        throw new Error(label + ' traversal exceeds declared count');
      }
      node = readPointer(node.add(4));
    }
  }
  if (visited !== numElements) {
    throw new Error(
      label + ' visited ' + visited + ', expected ' + numElements);
  }
  return { buckets: numBuckets, elements: numElements };
}

function describeStyleArray(address, label) {
  const array = smartArray(address, 16, label);
  const names = [];
  for (let index = 0; index < Math.min(array.count, 4); ++index) {
    names.push(readPString(array.data.add(index * array.stride + 4)));
  }
  return { count: array.count, sampleNames: names };
}

function describeGender(node, key, heritageKey) {
  const value = node.add(8);
  const result = {
    key: key,
    heritageKey: heritageKey,
    name: readPString(value.add(4)),
    setupId: readU32(value.add(12)),
    soundTableId: readU32(value.add(16)),
    iconId: readU32(value.add(20)),
    basePaletteId: readU32(value.add(80)),
    skinPaletteSetId: readU32(value.add(84)),
  };

  const hairColors = smartArray(value.add(88), 4, 'hair colors');
  const hairStyles = smartArray(value.add(100), 60, 'hair styles');
  const eyeColors = smartArray(value.add(112), 4, 'eye colors');
  const eyes = smartArray(value.add(124), 100, 'eye strips');
  const noses = smartArray(value.add(136), 52, 'nose strips');
  const mouths = smartArray(value.add(148), 52, 'mouth strips');
  const headgear = describeStyleArray(value.add(160), 'headgear styles');
  const shirts = describeStyleArray(value.add(172), 'shirt styles');
  const trousers = describeStyleArray(value.add(184), 'trouser styles');
  const footwear = describeStyleArray(value.add(196), 'footwear styles');
  const clothingColors = smartArray(value.add(208), 4, 'clothing colors');

  result.counts = {
    hairColors: hairColors.count,
    hairStyles: hairStyles.count,
    eyeColors: eyeColors.count,
    eyes: eyes.count,
    noses: noses.count,
    mouths: mouths.count,
    headgear: headgear.count,
    shirts: shirts.count,
    trousers: trousers.count,
    footwear: footwear.count,
    clothingColors: clothingColors.count,
  };
  result.styleSamples = {
    headgear: headgear.sampleNames,
    shirts: shirts.sampleNames,
    trousers: trousers.sampleNames,
    footwear: footwear.sampleNames,
  };
  result.optionCount =
    hairColors.count + hairStyles.count + eyeColors.count + eyes.count +
    noses.count + mouths.count + headgear.count + shirts.count +
    trousers.count + footwear.count + clothingColors.count;
  return result;
}

function describeHeritage(node, key) {
  const value = node.add(8);
  const primaryStarts = smartArray(value.add(28), 4, 'primary starts');
  const secondaryStarts = smartArray(value.add(40), 4, 'secondary starts');
  const skills = smartArray(value.add(52), 16, 'heritage skills');
  const templates = smartArray(value.add(64), 64, 'heritage templates');
  const result = {
    key: key,
    name: readPString(value.add(4)),
    iconId: readU32(value.add(8)),
    setupId: readU32(value.add(12)),
    environmentSetupId: readU32(value.add(16)),
    attributeCredits: readU32(value.add(20)),
    skillCredits: readU32(value.add(24)),
    primaryStartCount: primaryStarts.count,
    secondaryStartCount: secondaryStarts.count,
    skillCount: skills.count,
    templateCount: templates.count,
    templateSamples: [],
    genders: [],
  };

  for (let index = 0; index < Math.min(templates.count, 4); ++index) {
    result.templateSamples.push(
      readPString(templates.data.add(index * templates.stride + 4)));
  }
  const genderTable = walkHashTable(
    value.add(76),
    'gender table for heritage ' + key,
    function (genderNode, genderKey) {
      result.genders.push(describeGender(genderNode, genderKey, key));
    });
  result.genderBucketCount = genderTable.buckets;
  result.optionCount =
    1 + primaryStarts.count + secondaryStarts.count +
    skills.count + templates.count;
  for (let index = 0; index < result.genders.length; ++index) {
    result.optionCount += 1 + result.genders[index].optionCount;
  }
  return result;
}

function snapshotCatalog(state) {
  const catalog = readPointer(state.add(0x254));
  if (catalog.isNull() || !readableSpan(catalog, 176)) {
    throw new Error('character-generation catalog is absent or unreadable');
  }

  const starts = smartArray(catalog.add(0x30), 20, 'start areas');
  const startAreaNames = [];
  for (let index = 0; index < starts.count; ++index) {
    startAreaNames.push(
      readPString(starts.data.add(index * starts.stride + 4)));
  }

  const heritages = [];
  const heritageTable = walkHashTable(
    catalog.add(0x3C),
    'heritage table',
    function (node, key) {
      heritages.push(describeHeritage(node, key));
    });

  let totalOptions = starts.count;
  let totalGenders = 0;
  for (let index = 0; index < heritages.length; ++index) {
    totalOptions += heritages[index].optionCount;
    totalGenders += heritages[index].genders.length;
  }
  return {
    address: catalog.toString(),
    startAreaCount: starts.count,
    startAreaNames: startAreaNames,
    heritageBucketCount: heritageTable.buckets,
    heritageCount: heritageTable.elements,
    genderCount: totalGenders,
    totalOptions: totalOptions,
    heritages: heritages,
  };
}

function snapshotState(state) {
  const skillCount = readU32(state.add(0x1AC), LIMIT.array + 1);
  if (skillCount > LIMIT.array) {
    throw new Error('state skill count exceeds bound: ' + skillCount);
  }
  const skills = readPointer(state.add(0x1B0));
  if (skillCount !== 0 && !readableSpan(skills, skillCount * 4)) {
    throw new Error('state skill-level span is not readable');
  }
  const sampleSkillLevels = [];
  for (let index = 0; index < Math.min(skillCount, 16); ++index) {
    sampleSkillLevels.push(readU32(skills.add(index * 4)));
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
    shirtStyle: readS32(state.add(0xFC)),
    trousersStyle: readS32(state.add(0x104)),
    footwearStyle: readS32(state.add(0x10C)),
    skinShade: readF64(state.add(0x148)),
    hairShade: readF64(state.add(0x150)),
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
    sampleSkillLevels: sampleSkillLevels,
    remainingSkillCredits: readS32(state.add(0x1B8)),
    name: readFixedAnsi(state.add(0x1D0), 33),
    startArea: readU32(state.add(0x1F8)),
    setupId: readU32(state.add(0x1FC)),
    animationId: readU32(state.add(0x200)),
    verification: readU32(state.add(0x220)),
    createAsAdmin: readU32(state.add(0x224)),
    createAsEnvoy: readU32(state.add(0x228)),
  };
}

function stateChanged(before, after) {
  return JSON.stringify(before) !== JSON.stringify(after);
}

function snapshotPreview(appearancePage) {
  const view = readPointer(appearancePage.add(0x668));
  const playerObject = view.isNull() ? NULL : readPointer(view.add(8));
  const partArray = playerObject.isNull()
    ? NULL
    : readPointer(playerObject.add(16));
  const setup = partArray.isNull() ? NULL : readPointer(partArray.add(84));
  if (view.isNull() || playerObject.isNull() ||
      partArray.isNull() || setup.isNull()) {
    throw new Error('native character-generation preview chain is incomplete');
  }

  const partCount = readU32(partArray.add(88), 129);
  const parts = readPointer(partArray.add(92));
  const setupPartCount = readU32(setup.add(56), 129);
  const defaults = readPointer(setup.add(60));
  if (partCount === 0 || partCount > 128 ||
      partCount !== setupPartCount ||
      !readableSpan(parts, partCount * 4) ||
      !readableSpan(defaults, partCount * 4)) {
    throw new Error('native preview part arrays are invalid');
  }

  let liveGfxParts = 0;
  let partSwaps = 0;
  let textureOverrides = 0;
  let paletteShiftParts = 0;
  const palettePointers = {};
  for (let index = 0; index < partCount; ++index) {
    const part = readPointer(parts.add(index * 4));
    if (part.isNull()) continue;
    let degrade = readU32(part.add(20));
    if (degrade > 16) degrade = 0;
    const gfxArray = readPointer(part.add(32));
    if (gfxArray.isNull() || !readableSpan(gfxArray.add(degrade * 4), 4)) {
      continue;
    }
    const gfx = readPointer(gfxArray.add(degrade * 4));
    if (gfx.isNull()) continue;
    liveGfxParts++;
    const liveDid = readU32(gfx.add(40));
    const defaultDid = readU32(defaults.add(index * 4));
    if (liveDid !== defaultDid) partSwaps++;

    const surfaceCount = readU32(gfx.add(52), 65);
    const defaultSurfaces = readPointer(gfx.add(56));
    const currentSurfaces = readPointer(part.add(196));
    if (surfaceCount <= 64 &&
        readableSpan(defaultSurfaces, surfaceCount * 4) &&
        readableSpan(currentSurfaces, surfaceCount * 4)) {
      for (let surface = 0; surface < surfaceCount; ++surface) {
        const original = readPointer(defaultSurfaces.add(surface * 4));
        const current = readPointer(currentSurfaces.add(surface * 4));
        if (original.isNull() || current.isNull() || original.equals(current)) {
          continue;
        }
        const originalDid = readU32(original.add(104));
        const currentDid = readU32(current.add(104));
        if (originalDid !== currentDid) textureOverrides++;
      }
    }

    const palette = readPointer(part.add(216));
    if (!palette.isNull()) {
      paletteShiftParts++;
      palettePointers[palette.toString()] = true;
    }
  }

  return {
    appearancePage: appearancePage.toString(),
    view: view.toString(),
    playerObject: playerObject.toString(),
    partArray: partArray.toString(),
    setupId: readU32(setup.add(40)),
    partCount: partCount,
    liveGfxParts: liveGfxParts,
    partSwaps: partSwaps,
    textureOverrides: textureOverrides,
    paletteShiftParts: paletteShiftParts,
    distinctPalettes: Object.keys(palettePointers).length,
  };
}

function currentContext() {
  const flow = readPointer(base.add(RVA.uiFlowGlobal));
  const playerSystem = readPointer(base.add(RVA.playerSystemGlobal));
  const currentUi = flow.isNull() ? NULL : readPointer(flow.add(0x94));
  const state = playerSystem.isNull() ? NULL : readPointer(playerSystem.add(0x2C));
  const appearancePage =
    currentUi.isNull() ? NULL : readPointer(currentUi.add(0xBC));
  return {
    mode: flow.isNull() ? 0 : readU32(flow.add(0x8C)),
    currentUi: currentUi,
    state: state,
    appearancePage: appearancePage,
  };
}

function fail(stage, error) {
  send({
    type: 'verdict',
    ok: false,
    gate: 'catalog_and_preview',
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
let beforeRandomize = null;
let catalogEvidence = null;
let previewEvidence = null;

function advance() {
  if (completed) return;
  phaseFrames++;
  try {
    const context = currentContext();
    if (phase === 0) {
      if (context.mode !== MODE.characterManagement) return;
      phase = 1;
      phaseFrames = 0;
      queueUiMode(MODE.characterGeneration);
      return;
    }

    if (phase === 1) {
      if (context.mode !== MODE.characterGeneration ||
          context.currentUi.isNull() ||
          context.state.isNull() ||
          context.appearancePage.isNull()) {
        if (phaseFrames > 600) {
          throw new Error('character generation did not become ready');
        }
        return;
      }

      catalogEvidence = snapshotCatalog(context.state);
      beforeRandomize = snapshotState(context.state);
      send({
        type: 'catalog',
        catalog: {
          address: catalogEvidence.address,
          startAreaCount: catalogEvidence.startAreaCount,
          startAreaNames: catalogEvidence.startAreaNames,
          heritageBucketCount: catalogEvidence.heritageBucketCount,
          heritageCount: catalogEvidence.heritageCount,
          genderCount: catalogEvidence.genderCount,
          totalOptions: catalogEvidence.totalOptions,
          heritages: catalogEvidence.heritages.map(function (heritage) {
            return {
              key: heritage.key,
              name: heritage.name,
              skillCount: heritage.skillCount,
              templateCount: heritage.templateCount,
              templateSamples: heritage.templateSamples,
              genders: heritage.genders.map(function (gender) {
                return {
                  key: gender.key,
                  name: gender.name,
                  counts: gender.counts,
                  styleSamples: gender.styleSamples,
                };
              }),
            };
          }),
        },
      });
      send({
        type: 'state',
        label: 'before_native_randomize',
        state: beforeRandomize,
      });

      if (beforeRandomize.createAsAdmin !== 0 ||
          beforeRandomize.createAsEnvoy !== 0) {
        throw new Error('privilege-only creation flags were nonzero');
      }

      previewEvidence = snapshotPreview(context.appearancePage);
      send({
        type: 'preview',
        label: 'before_native_randomize',
        preview: previewEvidence,
      });

      phase = 2;
      phaseFrames = 0;
      randomizeCharacter(context.state, 0);
      return;
    }

    if (phase === 2) {
      if (phaseFrames < 3) return;
      const after = snapshotState(context.state);
      send({
        type: 'state',
        label: 'after_native_randomize',
        state: after,
      });
      if (!stateChanged(beforeRandomize, after)) {
        throw new Error('native randomize did not change client state');
      }
      if (after.createAsAdmin !== 0 || after.createAsEnvoy !== 0) {
        throw new Error('native randomize changed privilege-only flags');
      }
      const afterPreview = snapshotPreview(context.appearancePage);
      send({
        type: 'preview',
        label: 'after_native_randomize',
        preview: afterPreview,
      });
      if (afterPreview.playerObject !== previewEvidence.playerObject ||
          afterPreview.setupId === 0 ||
          afterPreview.liveGfxParts === 0) {
        throw new Error('native preview object did not remain authoritative');
      }
      phase = 3;
      phaseFrames = 0;
      queueUiMode(MODE.characterManagement);
      return;
    }

    if (phase === 3) {
      if (context.mode !== MODE.characterManagement ||
          context.currentUi.isNull()) {
        if (phaseFrames > 600) {
          throw new Error('cleanup did not return to character management');
        }
        return;
      }
      completed = true;
      send({
        type: 'verdict',
        ok: true,
        gate: 'catalog_and_preview',
        catalogLoaded: catalogEvidence !== null,
        totalOptions: catalogEvidence.totalOptions,
        nativeRandomizeChangedState: true,
        privilegeFlagsZero: true,
        preview: previewEvidence,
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
    gate: 'catalog_and_preview',
    endScene: endScene.toString(),
    endSceneRva: endSceneRva(endScene),
  });
} catch (error) {
  completed = true;
  fail('resolve_endscene', error);
}
