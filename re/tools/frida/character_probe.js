// Read-only character-sheet source and advancement-path probe (ADR 0018).
//
// Run with the ac-bridge `run_frida_probe` MCP tool. The initial event is a complete
// source snapshot. Passive hooks then report retail cost queries, native dispatch
// attempts, and advancement-class notices made by the client during the collection
// window. This probe never writes qualities and never calls an advancement event.
'use strict';

const m = Process.getModuleByName('acclient.exe');

const RVA = {
  playerObject: 0x444D68,
  playerSystem: 0x47119C,
  inqInt: 0x190C20,
  inqInt64: 0x190C70,
  inqAttribute: 0x192700,
  inqSkillRecord: 0x192AF0,
  inqSkillClass: 0x192B70,
  inqAttribute2nd: 0x192D20,
  inqSkillBase: 0x192E60,
  inqSkill: 0x193380,
  resourceGet: 0x015730,
  skillBaseGet: 0x09B8B0,
  xpAttribute: 0x1C9330,
  xpVital: 0x1C9370,
  xpSkill: 0x1C93B0,
  maxSpecializedSkill: 0x1C9550,
  maxTrainedSkill: 0x1C9580,
  maxAttribute: 0x1C95B0,
  maxVital: 0x1C95E0,
};

const OFF = {
  playerIid: 0x1E8,
  physicsWeenie: 300,
  weenieIid: 8,
  weenieQualities: 0x14C,
  qualitiesBase: 0x38,
  attributeCache: 0x60,
  levelFromXp: 4,
  initialLevel: 8,
  xpSpent: 12,
  currentLevel: 16,
};

const PRIMARY = [
  { id: 1, name: 'Strength', off: 0x04 },
  { id: 2, name: 'Endurance', off: 0x08 },
  { id: 3, name: 'Quickness', off: 0x0C },
  { id: 4, name: 'Coordination', off: 0x10 },
  { id: 5, name: 'Focus', off: 0x14 },
  { id: 6, name: 'Self', off: 0x18 },
];

const VITAL = [
  { id: 1, name: 'Health', off: 0x1C, maxType: 1, currentType: 2 },
  { id: 3, name: 'Stamina', off: 0x20, maxType: 3, currentType: 4 },
  { id: 5, name: 'Mana', off: 0x24, maxType: 5, currentType: 6 },
];

// Stable catalog id -> client integer property. Id 41 is unused in the target enum.
const AUGMENTATION_PROPERTIES = [
  218, 219, 220, 221, 222, 223, 224, 225, 226, 227, 228, 229, 230, 231,
  232, 233, 234, 235, 236, 237, 238, 240, 241, 242, 243, 244, 245, 246,
  294, 295, 296, 297, 298, 299, 300, 301, 302, 309, 310, 326, 328,
];

const fn = {
  inqInt: new NativeFunction(m.base.add(RVA.inqInt), 'int',
    ['pointer', 'uint32', 'pointer', 'int32', 'int32'], { abi: 'thiscall' }),
  inqInt64: new NativeFunction(m.base.add(RVA.inqInt64), 'int',
    ['pointer', 'uint32', 'pointer'], { abi: 'thiscall' }),
  inqAttribute: new NativeFunction(m.base.add(RVA.inqAttribute), 'int',
    ['pointer', 'uint32', 'pointer', 'int32'], { abi: 'thiscall' }),
  inqAttribute2nd: new NativeFunction(m.base.add(RVA.inqAttribute2nd), 'int',
    ['pointer', 'uint32', 'pointer', 'int32'], { abi: 'thiscall' }),
  inqSkillRecord: new NativeFunction(m.base.add(RVA.inqSkillRecord), 'int',
    ['pointer', 'uint32', 'pointer'], { abi: 'thiscall' }),
  inqSkillClass: new NativeFunction(m.base.add(RVA.inqSkillClass), 'int',
    ['pointer', 'uint32', 'pointer'], { abi: 'thiscall' }),
  inqSkillBase: new NativeFunction(m.base.add(RVA.inqSkillBase), 'int',
    ['pointer', 'uint32', 'pointer', 'int32'], { abi: 'thiscall' }),
  inqSkill: new NativeFunction(m.base.add(RVA.inqSkill), 'int',
    ['pointer', 'uint32', 'pointer', 'int32'], { abi: 'thiscall' }),
  resourceGet: new NativeFunction(m.base.add(RVA.resourceGet), 'pointer',
    ['uint32', 'uint32', 'uint32']),
  skillBaseGet: new NativeFunction(m.base.add(RVA.skillBaseGet), 'pointer',
    ['pointer', 'uint32'], { abi: 'thiscall' }),
  xpAttribute: new NativeFunction(m.base.add(RVA.xpAttribute), 'uint32', ['uint32']),
  xpVital: new NativeFunction(m.base.add(RVA.xpVital), 'uint32', ['uint32']),
  xpSkill: new NativeFunction(m.base.add(RVA.xpSkill), 'uint32',
    ['uint32', 'uint32']),
  maxSpecializedSkill: new NativeFunction(m.base.add(RVA.maxSpecializedSkill),
    'uint32', []),
  maxTrainedSkill: new NativeFunction(m.base.add(RVA.maxTrainedSkill), 'uint32', []),
  maxAttribute: new NativeFunction(m.base.add(RVA.maxAttribute), 'uint32', []),
  maxVital: new NativeFunction(m.base.add(RVA.maxVital), 'uint32', []),
};

const out4 = Memory.alloc(4);
const out8 = Memory.alloc(8);
const skillRecord = Memory.alloc(32);

function readPointer(address) {
  try {
    const value = address.readPointer();
    return value.isNull() ? null : value;
  } catch (_) {
    return null;
  }
}

function playerSource() {
  let system = m.base.add(RVA.playerSystem);
  let iid = system.add(OFF.playerIid).readU32();
  if (iid < 0x50000000 || iid >= 0x60000000) {
    system = readPointer(system);
    if (!system) throw new Error('player system is unavailable');
    iid = system.add(OFF.playerIid).readU32();
  }
  const physics = readPointer(m.base.add(RVA.playerObject));
  if (!physics) throw new Error('player physics is unavailable');
  const weenie = readPointer(physics.add(OFF.physicsWeenie));
  if (!weenie || weenie.add(OFF.weenieIid).readU32() !== iid) {
    throw new Error('player identity changed while resolving qualities');
  }
  const qualities = readPointer(weenie.add(OFF.weenieQualities));
  if (!qualities) throw new Error('player qualities are unavailable');
  const cache = readPointer(qualities.add(OFF.attributeCache));
  if (!cache) throw new Error('player attribute cache is unavailable');
  return { iid, qualities, baseQualities: qualities.add(OFF.qualitiesBase), cache };
}

function queryInt(baseQualities, id) {
  out4.writeU32(0);
  const ok = fn.inqInt(baseQualities, id, out4, 0, 0);
  return { present: ok !== 0, value: ok !== 0 ? out4.readS32() : 0 };
}

function queryInt64(baseQualities, id) {
  out8.writeU32(0);
  out8.add(4).writeU32(0);
  const ok = fn.inqInt64(baseQualities, id, out8);
  const lo = out8.readU32();
  const hi = out8.add(4).readU32();
  return {
    present: ok !== 0,
    lo,
    hi,
    value: ok !== 0 ? hi * 4294967296 + lo : 0,
  };
}

function queryValue(call, qualities, id) {
  out4.writeU32(0);
  const ok = call(qualities, id, out4, 0);
  return { present: ok !== 0, value: ok !== 0 ? out4.readU32() : 0 };
}

function costPair(kind, advancementClass, levelFromXp, spent) {
  let maximum = 0;
  let cumulative = null;
  if (kind === 'attribute') {
    maximum = fn.maxAttribute();
    cumulative = fn.xpAttribute;
  } else if (kind === 'vital') {
    maximum = fn.maxVital();
    cumulative = fn.xpVital;
  } else if (kind === 'skill') {
    maximum = advancementClass === 2 ? fn.maxTrainedSkill() :
      advancementClass === 3 ? fn.maxSpecializedSkill() : 0;
    cumulative = function (level) { return fn.xpSkill(advancementClass, level); };
  }
  if (!cumulative || levelFromXp >= maximum) {
    return { maximum, plus1: 0, plus10: 0, capped: true };
  }
  const next10 = Math.min(maximum, levelFromXp + 10);
  return {
    maximum,
    plus1: cumulative(levelFromXp + 1) - spent,
    plus10: cumulative(next10) - spent,
    capped: false,
  };
}

function readAttribute(cache, qualities, definition) {
  const record = readPointer(cache.add(definition.off));
  if (!record) return { id: definition.id, name: definition.name, present: false };
  const levelFromXp = record.add(OFF.levelFromXp).readU32();
  const initial = record.add(OFF.initialLevel).readU32();
  const spent = record.add(OFF.xpSpent).readU32();
  const effective = queryValue(fn.inqAttribute, qualities, definition.id);
  return {
    id: definition.id,
    name: definition.name,
    present: effective.present,
    initial,
    level_from_xp: levelFromXp,
    base: initial + levelFromXp,
    effective: effective.value,
    invested_xp: spent,
    costs: costPair('attribute', 0, levelFromXp, spent),
  };
}

function readVital(cache, qualities, definition) {
  const record = readPointer(cache.add(definition.off));
  if (!record) return { id: definition.id, name: definition.name, present: false };
  const levelFromXp = record.add(OFF.levelFromXp).readU32();
  const initial = record.add(OFF.initialLevel).readU32();
  const spent = record.add(OFF.xpSpent).readU32();
  const maximum = queryValue(fn.inqAttribute2nd, qualities, definition.maxType);
  const current = queryValue(fn.inqAttribute2nd, qualities, definition.currentType);
  return {
    id: definition.id,
    name: definition.name,
    present: maximum.present && current.present,
    initial,
    level_from_xp: levelFromXp,
    base_component: initial + levelFromXp,
    effective: maximum.value,
    current: current.value,
    invested_xp: spent,
    costs: costPair('vital', 0, levelFromXp, spent),
  };
}

function readSkill(qualities, table, id) {
  const definition = fn.skillBaseGet(table, id);
  const defined = !definition.isNull();
  skillRecord.writeByteArray(new Uint8Array(32));
  const haveRecord = fn.inqSkillRecord(qualities, id, skillRecord) !== 0;
  out4.writeU32(0);
  const haveClass = fn.inqSkillClass(qualities, id, out4) !== 0;
  const advancementClass = haveClass ? out4.readU32() : 0;
  const effective = queryValue(fn.inqSkill, qualities, id);
  const base = queryValue(fn.inqSkillBase, qualities, id);
  const invested = haveRecord ? skillRecord.add(8).readU32() : 0;
  const levelFromXp = haveRecord ? skillRecord.add(16).readU32() : 0;
  const trainedCost = defined ? definition.add(0x10).readS32() : 0;
  const specializedCost = defined ? definition.add(0x14).readS32() : 0;
  return {
    id,
    defined,
    have_record: haveRecord,
    advancement_class: advancementClass,
    base: base.present ? base.value : 0,
    effective: effective.present ? effective.value : 0,
    invested_xp: invested,
    level_from_xp: levelFromXp,
    train_cost: advancementClass < 2 && trainedCost >= 0 ? trainedCost : 0,
    specialized_cost_static_evidence_only: specializedCost,
    category: defined ? definition.add(0x18).readU32() : 0,
    minimum_class: defined ? definition.add(0x20).readU32() : 0,
    formula: defined ? {
      divisor: definition.add(0x34).readU32(),
      attribute1: definition.add(0x38).readU32(),
      attribute2: definition.add(0x3C).readU32(),
    } : null,
    costs: costPair('skill', advancementClass, levelFromXp, invested),
  };
}

function snapshot() {
  const source = playerSource();
  const table = fn.resourceGet(4, 2, 0x10000004);
  if (table.isNull()) throw new Error('skill table is unavailable');
  try {
    const creditsTotal = queryInt(source.baseQualities, 23);
    const creditsAvailable = queryInt(source.baseQualities, 24);
    const level = queryInt(source.baseQualities, 25);
    const skills = [];
    for (let id = 1; id <= 54; ++id) skills.push(readSkill(source.qualities, table, id));
    const augmentations = [];
    for (let index = 0; index < AUGMENTATION_PROPERTIES.length; ++index) {
      const catalogId = index < 40 ? index + 1 : index + 2;
      const property = AUGMENTATION_PROPERTIES[index];
      const rank = queryInt(source.baseQualities, property);
      if (rank.present && rank.value > 0) {
        augmentations.push({ catalog_id: catalogId, property, rank: rank.value });
      }
    }
    return {
      type: 'character_snapshot',
      player_iid: '0x' + source.iid.toString(16),
      level,
      total_xp: queryInt64(source.baseQualities, 1),
      available_xp: queryInt64(source.baseQualities, 2),
      total_skill_credits: creditsTotal,
      available_skill_credits: creditsAvailable,
      primaries: PRIMARY.map((entry) =>
        readAttribute(source.cache, source.qualities, entry)),
      vitals: VITAL.map((entry) => readVital(source.cache, source.qualities, entry)),
      skills,
      active_skill_count: skills.filter((entry) => entry.defined).length,
      augmentations,
    };
  } finally {
    const vtable = table.readPointer();
    const release = new NativeFunction(vtable.add(0x14).readPointer(), 'void',
      ['pointer'], { abi: 'thiscall' });
    release(table);
  }
}

function hook(name, rva, readArgs) {
  Interceptor.attach(m.base.add(rva), {
    onEnter(args) {
      try {
        send({ type: 'character_path', name, args: readArgs(args) });
      } catch (error) {
        send({ type: 'character_path_error', name, error: String(error) });
      }
    },
  });
}

hook('gmSkillUI::GetCostToRaise10', 0x09B130,
  () => ({}));
hook('gmSkillUI::GetCostToRaise', 0x09B8F0,
  () => ({}));
hook('gmAttributeUI::GetCostToRaise', 0x09CDF0,
  () => ({}));
hook('gmAttributeUI::GetCostToRaise10', 0x09CEE0,
  () => ({}));
hook('CM_Train::Event_TrainAttribute', 0x2A8E90,
  (args) => ({ target: args[0].toUInt32(), cost: args[1].toUInt32() }));
hook('CM_Train::Event_TrainAttribute2nd', 0x2A8FA0,
  (args) => ({ target: args[0].toUInt32(), cost: args[1].toUInt32() }));
hook('CM_Train::Event_TrainSkill', 0x2A90B0,
  (args) => ({ target: args[0].toUInt32(), cost: args[1].toUInt32() }));
hook('CM_Train::Event_TrainSkillAdvancementClass', 0x2A91C0,
  (args) => ({ target: args[0].toUInt32(), cost: args[1].toUInt32() }));
hook('CM_Train::SendNotice_SkillAdvancementClassChanged', 0x2A92D0,
  (args) => ({ arg0: args[0].toUInt32(), arg1: args[1].toUInt32() }));

rpc.exports = {
  read() {
    return snapshot();
  },
};

try {
  send(snapshot());
} catch (error) {
  send({ type: 'character_probe_error', error: String(error), stack: error.stack || null });
}
