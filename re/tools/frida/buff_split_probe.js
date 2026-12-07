// Helpful/harmful buff split probe (#1926). Driven by ac_buff_split_probe.py.
//
// The client's own getters (InqAttribute, InqAttribute2nd, InqSkill; raw=0) are run on a
// SCRATCH copy of the player's CACQualities whose enchantment-registry pointer (+0x70) is
// swapped for a fake registry built in probe memory. Each scratch copy sits at the end of
// a read-only page followed by a no-access page, and each fake registry, its lists and its
// copied nodes live on a read-only page: a getter that writes to `this`, reads past 0x90
// or writes into the registry faults (Frida turns the fault into a JS error) instead of
// corrupting anything.
//
// IDENTITY pass: an unfiltered fake registry must reproduce the real values exactly, 200
// repeats, with the real registry bytes and list counts unchanged. Only then do the
// filtered passes (neutral / helpful / harmful) run.
//
// Every client call happens on the game thread, in the onLeave of CACQualities::InqSkill
// (the bridge's character capture calls it every 250 ms), guarded against re-entry.
'use strict';

const m = Process.getModuleByName('acclient.exe');
const B = m.base;

const RVA = {
  playerObject: 0x444D68,
  playerSystem: 0x47119C,
  magicSystem: 0x47144C,
  inqAttribute: 0x192700,
  inqAttribute2nd: 0x192D20,
  inqSkill: 0x193380,
  inqSkillClass: 0x192B70,
};

// First eight bytes of each function in the supported 2015 acclient.exe.
const PROLOGUE = {
  inqAttribute: '538bd98b4b6085c9',
  inqAttribute2nd: '515355578b7c2414',
  inqSkill: '8b44240c83ec0c53',
};

const QUALITIES_SIZE = 0x90;
const REGISTRY_OFFSET = 0x70;
const REGISTRY_SIZE = 0x1C;
const NODE_SIZE = 0x58;
const NODE_NEXT = 0x50;
const NODE_PREV = 0x54;
const PAGE = Process.pageSize;

function hex(bytes) {
  return Array.from(new Uint8Array(bytes)).map((b) => ('0' + b.toString(16)).slice(-2)).join('');
}

function checkPrologues() {
  const bad = [];
  for (const name of Object.keys(PROLOGUE)) {
    const live = hex(B.add(RVA[name]).readByteArray(8));
    if (live !== PROLOGUE[name]) bad.push({ name, live, expected: PROLOGUE[name] });
  }
  return bad;
}

const fn = {
  inqAttribute: new NativeFunction(B.add(RVA.inqAttribute), 'int',
    ['pointer', 'uint32', 'pointer', 'int32'], { abi: 'thiscall' }),
  inqAttribute2nd: new NativeFunction(B.add(RVA.inqAttribute2nd), 'int',
    ['pointer', 'uint32', 'pointer', 'int32'], { abi: 'thiscall' }),
  inqSkill: new NativeFunction(B.add(RVA.inqSkill), 'int',
    ['pointer', 'uint32', 'pointer', 'int32'], { abi: 'thiscall' }),
  inqSkillClass: new NativeFunction(B.add(RVA.inqSkillClass), 'int',
    ['pointer', 'uint32', 'pointer'], { abi: 'thiscall' }),
};

const out4 = Memory.alloc(4);

function readPointer(address) {
  const value = address.readPointer();
  return value.isNull() ? null : value;
}

function playerQualities() {
  let system = B.add(RVA.playerSystem);
  let iid = system.add(0x1E8).readU32();
  if (iid < 0x50000000 || iid >= 0x60000000) {
    system = readPointer(system);
    if (!system) throw new Error('player system is unavailable');
    iid = system.add(0x1E8).readU32();
  }
  const physics = readPointer(B.add(RVA.playerObject));
  const weenie = physics ? readPointer(physics.add(300)) : null;
  if (!weenie || weenie.add(8).readU32() !== iid) throw new Error('player identity unavailable');
  const qualities = readPointer(weenie.add(0x14C));
  if (!qualities) throw new Error('player qualities unavailable');
  return { iid, qualities };
}

// Spell table: CMagicSystem +0x10 -> hash (buckets +0x40, size +0x44); node id +0,
// CSpellBase data +8, next +0x98; CSpellBase _bitfield +0x18, category +0x14.
function spellBase(spellId) {
  const magic = readPointer(B.add(RVA.magicSystem));
  if (!magic) return null;
  const table = readPointer(magic.add(0x10));
  if (!table) return null;
  const buckets = readPointer(table.add(0x40));
  const size = table.add(0x44).readU32();
  if (!buckets || !size) return null;
  let node = buckets.add((spellId % size) * 4).readPointer();
  let guard = 0;
  while (!node.isNull() && guard++ < 4096) {
    if (node.readU32() === spellId) return node.add(8);
    node = node.add(0x98).readPointer();
  }
  return null;
}

function readList(list) {
  if (list.isNull()) return { list: list, nodes: [], count: 0, head: ptr(0), tail: ptr(0) };
  const count = list.add(0xC).readU32();
  const head = list.add(4).readPointer();
  const tail = list.add(8).readPointer();
  const nodes = [];
  let node = head;
  let guard = 0;
  while (!node.isNull() && guard++ < 512) {
    nodes.push(node);
    node = node.add(NODE_NEXT).readPointer();
  }
  return { list, nodes, count, head, tail };
}

function describeNode(node) {
  const rawId = node.add(4).readU32();
  const spellId = rawId & 0xFFFF;
  const spell = spellBase(spellId);
  const bitfield = spell ? spell.add(0x18).readU32() : null;
  const type = node.add(0x44).readU32();
  return {
    raw_id: '0x' + rawId.toString(16),
    spell_id: spellId,
    category: node.add(0xC).readU32(),
    power: node.add(0x10).readS32(),
    caster: '0x' + node.add(0x28).readU32().toString(16),
    smod_type: '0x' + type.toString(16),
    smod_key: node.add(0x48).readU32(),
    smod_val: node.add(0x4C).readFloat(),
    spell_found: spell !== null,
    helpful: bitfield === null ? null : (bitfield & 0x04) !== 0,
    beneficial_type_bit: (type & 0x02000000) !== 0,
  };
}

function registrySnapshot(qualities) {
  const registry = qualities.add(REGISTRY_OFFSET).readPointer();
  if (registry.isNull()) return { registry, bytes: null, mult: readList(ptr(0)), add: readList(ptr(0)), vitae: ptr(0) };
  return {
    registry,
    bytes: hex(registry.readByteArray(REGISTRY_SIZE)),
    mult: readList(registry.add(4).readPointer()),
    add: readList(registry.add(8).readPointer()),
    vitae: registry.add(0x10).readPointer(),
  };
}

function listFingerprint(snapshot) {
  return JSON.stringify({
    bytes: snapshot.bytes,
    mult: [snapshot.mult.count, snapshot.mult.head.toString(), snapshot.mult.tail.toString(), snapshot.mult.nodes.length],
    add: [snapshot.add.count, snapshot.add.head.toString(), snapshot.add.tail.toString(), snapshot.add.nodes.length],
  });
}

// Build one guarded scratch qualities copy whose registry keeps only the nodes `keep`
// accepts (and the vitae when keepVitae). Returns the scratch `this` pointer.
function buildScratch(qualities, snapshot, keep, keepVitae) {
  // Registry block: registry + two lists + nodes, one read-only region.
  const nodes = [];
  for (const node of snapshot.mult.nodes) if (keep(node)) nodes.push({ node, list: 0 });
  const multCount = nodes.length;
  for (const node of snapshot.add.nodes) if (keep(node)) nodes.push({ node, list: 1 });
  const bytes = 0x40 + nodes.length * NODE_SIZE;
  const regionSize = Math.ceil(bytes / PAGE) * PAGE;
  const region = Memory.alloc(regionSize);
  const fakeRegistry = region;
  const fakeMult = region.add(0x20);
  const fakeAdd = region.add(0x30);
  const nodeBase = region.add(0x40);
  if (snapshot.registry.isNull()) {
    fakeRegistry.writeByteArray(new Uint8Array(REGISTRY_SIZE));
  } else {
    Memory.copy(fakeRegistry, snapshot.registry, REGISTRY_SIZE);
  }
  const listVtable = snapshot.mult.list.isNull()
    ? (snapshot.add.list.isNull() ? ptr(0) : snapshot.add.list.readPointer())
    : snapshot.mult.list.readPointer();
  const lists = [
    { fake: fakeMult, members: nodes.slice(0, multCount) },
    { fake: fakeAdd, members: nodes.slice(multCount) },
  ];
  let slot = 0;
  for (const entry of lists) {
    entry.fake.writePointer(listVtable);
    let prev = ptr(0);
    let head = ptr(0);
    for (const member of entry.members) {
      const copy = nodeBase.add(slot++ * NODE_SIZE);
      Memory.copy(copy, member.node, 0x50);
      copy.add(NODE_PREV).writePointer(prev);
      copy.add(NODE_NEXT).writePointer(ptr(0));
      if (!prev.isNull()) prev.add(NODE_NEXT).writePointer(copy);
      if (head.isNull()) head = copy;
      prev = copy;
    }
    entry.fake.add(4).writePointer(head);
    entry.fake.add(8).writePointer(prev);
    entry.fake.add(0xC).writeU32(entry.members.length);
  }
  fakeRegistry.add(4).writePointer(fakeMult);
  fakeRegistry.add(8).writePointer(fakeAdd);
  fakeRegistry.add(0x10).writePointer(keepVitae ? snapshot.vitae : ptr(0));
  Memory.protect(region, regionSize, 'r--');

  // Qualities copy at the end of a read-only page, followed by a no-access page.
  const pages = Memory.alloc(2 * PAGE);
  const scratch = pages.add(PAGE - QUALITIES_SIZE);
  Memory.copy(scratch, qualities, QUALITIES_SIZE);
  scratch.add(REGISTRY_OFFSET).writePointer(snapshot.registry.isNull() && nodes.length === 0 && !keepVitae
    ? ptr(0) : fakeRegistry);
  Memory.protect(pages, PAGE, 'r--');
  Memory.protect(pages.add(PAGE), PAGE, '---');
  return { scratch, region, pages, nodeCount: nodes.length, keepRefs: [region, pages] };
}

function statList(qualities) {
  const stats = [];
  for (let id = 1; id <= 6; ++id) stats.push({ kind: 'primary', id, call: fn.inqAttribute, query: id });
  for (const v of [[1, 1], [3, 3], [5, 5]]) stats.push({ kind: 'vital', id: v[0], call: fn.inqAttribute2nd, query: v[1] });
  for (let id = 1; id <= 54; ++id) {
    out4.writeU32(0);
    if (fn.inqSkillClass(qualities, id, out4) === 0) continue;
    const cls = out4.readU32();
    if (cls < 2) continue;
    stats.push({ kind: 'skill', id, call: fn.inqSkill, query: id, cls });
  }
  return stats;
}

function sweep(thisPtr, stats) {
  const values = [];
  for (const stat of stats) {
    out4.writeU32(0xDEADBEEF);
    const ok = stat.call(thisPtr, stat.query, out4, 0);
    values.push(ok !== 0 ? out4.readU32() : null);
  }
  return values;
}

// ---------------------------------------------------------------------------
let state = { phase: 'idle' };
let busy = false;
let finished = false;
const keepAlive = [];

function isHelpfulNode(node) {
  const d = describeNode(node);
  return d.helpful === true;
}

function runPhase() {
  const player = playerQualities();
  const q = player.qualities;
  if (state.phase === 'idle') {
    // Prologues were checked before the hook was installed (ours now patches InqSkill).
    const snap = registrySnapshot(q);
    state = {
      phase: 'identity',
      repeats: 0,
      fingerprint: listFingerprint(snap),
      stats: statList(q),
    };
    const vitae = snap.vitae.isNull() ? null : {
      raw_id: '0x' + snap.vitae.add(4).readU32().toString(16),
      smod_type: '0x' + snap.vitae.add(0x44).readU32().toString(16),
      smod_val: snap.vitae.add(0x4C).readFloat(),
    };
    send({
      type: 'registry',
      player: '0x' + player.iid.toString(16),
      qualities: q.toString(),
      registry: snap.registry.toString(),
      registry_bytes: snap.bytes,
      mult_count: snap.mult.count, mult_walked: snap.mult.nodes.length,
      add_count: snap.add.count, add_walked: snap.add.nodes.length,
      mult: snap.mult.nodes.map(describeNode),
      add: snap.add.nodes.map(describeNode),
      vitae,
      stats: state.stats.map((s) => s.kind + ':' + s.id),
    });
    return;
  }
  if (state.phase === 'identity') {
    const snap = registrySnapshot(q);
    const t0 = Date.now();
    const built = buildScratch(q, snap, () => true, true);
    keepAlive.push(built.keepRefs);
    const batch = 25;
    const real = sweep(q, state.stats);
    const tSweep0 = Date.now();
    let mismatches = [];
    for (let i = 0; i < batch; ++i) {
      const scratchValues = sweep(built.scratch, state.stats);
      for (let j = 0; j < real.length; ++j) {
        if (scratchValues[j] !== real[j]) {
          mismatches.push({ stat: state.stats[j].kind + ':' + state.stats[j].id, real: real[j], scratch: scratchValues[j] });
        }
      }
    }
    const tSweep1 = Date.now();
    const after = listFingerprint(registrySnapshot(q));
    state.repeats += batch;
    const unchanged = after === state.fingerprint;
    send({
      type: 'identity_batch', repeats: state.repeats, mismatches: mismatches.slice(0, 20),
      mismatch_count: mismatches.length, registry_unchanged: unchanged,
      node_count: built.nodeCount, build_ms: tSweep0 - t0,
      batch_ms: tSweep1 - tSweep0, calls_per_sweep: state.stats.length,
    });
    if (mismatches.length || !unchanged) {
      finished = true;
      send({ type: 'abort', reason: 'identity pass failed' });
      return;
    }
    if (state.repeats >= 200) state.phase = 'filtered';
    return;
  }
  if (state.phase === 'filtered') {
    const snap = registrySnapshot(q);
    const helpful = (node) => isHelpfulNode(node);
    const attributeType = (node) => (node.add(0x44).readU32() & 0x1) !== 0;
    const passes = {
      stat_neutral: buildScratch(q, snap, () => false, false),
      stat_helpful: buildScratch(q, snap, helpful, false),
      stat_harmful: buildScratch(q, snap, (n) => !helpful(n), true),
      skill_neutral: buildScratch(q, snap, attributeType, false),
      skill_helpful: buildScratch(q, snap, (n) => attributeType(n) || helpful(n), false),
      skill_harmful: buildScratch(q, snap, (n) => attributeType(n) || !helpful(n), true),
    };
    for (const k of Object.keys(passes)) keepAlive.push(passes[k].keepRefs);
    const real = sweep(q, state.stats);
    const t0 = Date.now();
    const values = {};
    for (const k of Object.keys(passes)) values[k] = sweep(passes[k].scratch, state.stats);
    const t1 = Date.now();
    const rows = state.stats.map((stat, j) => {
      const prefix = stat.kind === 'skill' ? 'skill_' : 'stat_';
      const neutral = values[prefix + 'neutral'][j];
      const h = values[prefix + 'helpful'][j] - neutral;
      const x = values[prefix + 'harmful'][j] - neutral;
      return {
        stat: stat.kind + ':' + stat.id, effective: real[j], neutral,
        helpful_delta: h, harmful_delta: x, exact: neutral + h + x === real[j],
      };
    });
    const interesting = rows.filter((r) => r.helpful_delta !== 0 || r.harmful_delta !== 0 || !r.exact);
    send({ type: 'filtered', sweep_ms: t1 - t0, calls: 6 * state.stats.length, rows: interesting,
      zero_rows: rows.length - interesting.length,
      registry_unchanged: listFingerprint(registrySnapshot(q)) === state.fingerprint });
    finished = true;
    send({ type: 'done' });
  }
}

const prologueFailures = checkPrologues();
if (prologueFailures.length) {
  finished = true;
  send({ type: 'abort', reason: 'prologue mismatch', bad: prologueFailures });
} else Interceptor.attach(B.add(RVA.inqSkill), {
  onLeave() {
    if (busy || finished) return;
    busy = true;
    try {
      runPhase();
    } catch (error) {
      finished = true;
      send({ type: 'abort', reason: 'exception', error: String(error), stack: error.stack || null });
    } finally {
      busy = false;
    }
  },
});

rpc.exports = {
  restart() {
    if (busy) return false;
    state = { phase: 'idle' };
    finished = false;
    return true;
  },
};

send({ type: 'loaded', page: PAGE });
