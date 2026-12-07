// social_allegiance_profile_probe.js -- ADR 0034 bounded Allegiance owner/layout proof.
'use strict';

// #include _endscene.js

const MOD = Process.getModuleByName('acclient.exe');
const BASE = MOD.base;
const getSystem = new NativeFunction(
  BASE.add(0x16ad30), 'pointer', [], 'mscdecl');
const getTitle = new NativeFunction(
  BASE.add(0x1b7620), 'int', ['pointer', 'pointer'], 'thiscall');
const pstringCtor = new NativeFunction(
  BASE.add(0x08c3e0), 'pointer', ['pointer', 'pointer'], 'thiscall');
const pstringDtor = new NativeFunction(
  BASE.add(0x0011b0), 'void', ['pointer'], 'thiscall');
let fired = false;

function copyPString(field) {
  const buffer = field.readPointer();
  if (buffer.isNull()) return null;
  const length = buffer.add(8).readU32();
  if (length < 1 || length > 256) return null;
  return buffer.add(0x14).readUtf8String(length - 1);
}

function titleFor(data) {
  const value = Memory.alloc(Process.pointerSize);
  value.writePointer(NULL);
  const empty = Memory.allocUtf8String('');
  try {
    pstringCtor(value, empty);
    if (!getTitle(data, value)) return null;
    return copyPString(value);
  } finally {
    if (!value.readPointer().isNull()) pstringDtor(value);
  }
}

function readNode(node) {
  const data = node.add(0x10);
  return {
    address: node.toString(),
    patron: node.add(4).readPointer().toString(),
    peer: node.add(8).readPointer().toString(),
    vassal: node.add(12).readPointer().toString(),
    id: data.add(4).readU32(),
    name: copyPString(data.add(8)),
    gender: data.add(12).readU32(),
    heritage: data.add(16).readU32(),
    rank: data.add(20).readU32(),
    level: data.add(24).readU32(),
    bitfield: data.add(28).readU32(),
    xpProduced: data.add(32).readU32(),
    xpCached: data.add(36).readU32(),
    title: titleFor(data),
  };
}

function walk(root) {
  const rows = [];
  const seen = new Set();
  function visit(node, depth) {
    if (node.isNull() || rows.length >= 64) return;
    const key = node.toString();
    if (seen.has(key)) throw new Error('allegiance node cycle');
    seen.add(key);
    const row = readNode(node);
    row.depth = depth;
    rows.push(row);
    let child = node.add(12).readPointer();
    let siblings = 0;
    while (!child.isNull() && siblings++ < 64) {
      const next = child.add(8).readPointer();
      visit(child, depth + 1);
      child = next;
    }
  }
  visit(root, 0);
  return rows;
}

const endScene = resolveEndScene();
Interceptor.attach(endScene, {
  onEnter() {
    if (fired) return;
    fired = true;
    try {
      const system = getSystem();
      const profile = system.add(0x10);
      const root = system.add(0x1c).readPointer();
      const playerSystem = BASE.add(0x47119c).readPointer();
      send({
        type: 'social_allegiance_profile',
        system: system.toString(),
        playerIid: playerSystem.isNull() ? 0 : playerSystem.add(488).readU32(),
        oldVersion: system.add(0x18).readU32(),
        treeCount: system.add(0x20).readU32(),
        totalMembers: system.add(0x120).readU32(),
        totalFollowers: system.add(0x124).readU32(),
        allegianceName: copyPString(system.add(0x3c)),
        rows: walk(root),
      });
    } catch (error) {
      send({type: 'social_allegiance_profile_error', error: String(error)});
    }
  },
});
send({type: 'social_allegiance_profile_ready'});
