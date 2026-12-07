// world_map_fellowship_probe.js -- ADR 0026 P6 retail authority probe.
//
// Samples the client-owned fellowship table and the retail world-map player
// position decision on EndScene. It also observes the client's fellowship
// full/update/delete handlers. The probe is read-only and bounded.
//
// Run through the ac-bridge run_frida_probe MCP tool.
'use strict';

// #include _endscene.js

const MOD = Process.getModuleByName('acclient.exe');
const BASE = MOD.base;

const RVA = {
  playerGlobal: 0x444d68,
  smartBoxGlobal: 0x43da58,
  getFellowshipSystem: 0x169e30,
  fellowshipUpdateFellow: 0x169e60,
  fellowshipFullUpdate: 0x16a160,
  fellowshipDelete: 0x16ab50,
  getPlayerSystem: 0x15e1d0,
  inqPlayerCoords: 0x160e00,
  isOutside: 0x15e5c0,
};

const LIMIT = {
  buckets: 64,
  members: 16,
  stringBytes: 256,
};
const SAMPLE_INTERVAL_MS = 250;
const HEARTBEAT_SAMPLES = 20;
const MAX_SAMPLES = 240;
const PLAYER_CELL = 76;
const SMARTBOX_CREATURE_MODE = 0xbc;
const SMARTBOX_PLAYER = 0xf8;

const fGetFellowshipSystem = new NativeFunction(
  BASE.add(RVA.getFellowshipSystem), 'pointer', [], 'mscdecl');
const fGetPlayerSystem = new NativeFunction(
  BASE.add(RVA.getPlayerSystem), 'pointer', [], 'mscdecl');
const fInqPlayerCoords = new NativeFunction(
  BASE.add(RVA.inqPlayerCoords), 'int', ['pointer', 'pointer', 'pointer'], 'thiscall');
const fIsOutside = new NativeFunction(
  BASE.add(RVA.isOutside), 'int', ['pointer'], 'thiscall');

const eastWestOut = Memory.alloc(8);
const northSouthOut = Memory.alloc(8);
let sampleCount = 0;
let lastSampleMs = 0;
let lastSignature = '';
let fellowshipEndScene = NULL;

function readableSpan(address, length) {
  if (!address || address.isNull() || length < 0) return false;
  if (length === 0) return true;
  const range = Process.findRangeByAddress(address);
  if (range === null || range.protection.indexOf('r') < 0) return false;
  return address.add(length).compare(range.base.add(range.size)) <= 0;
}

function readPointer(address) {
  try {
    return address.readPointer();
  } catch (_) {
    return NULL;
  }
}

function readU32(address, fallback) {
  try {
    return address.readU32() >>> 0;
  } catch (_) {
    return fallback === undefined ? 0 : fallback;
  }
}

function readPString(field) {
  const inner = readPointer(field);
  if (inner.isNull() || !readableSpan(inner, 0x15)) return '';
  const length = readU32(inner.add(8), LIMIT.stringBytes + 1);
  if (length === 0 || length > LIMIT.stringBytes ||
      !readableSpan(inner.add(0x14), length)) {
    return '';
  }
  try {
    return inner.add(0x14).readUtf8String(length - 1);
  } catch (_) {
    return '';
  }
}

function rawHex(address, length) {
  if (!readableSpan(address, length)) return '';
  try {
    const bytes = new Uint8Array(address.readByteArray(length));
    let value = '';
    for (let i = 0; i < bytes.length; ++i) {
      value += ('0' + bytes[i].toString(16)).slice(-2);
    }
    return value;
  } catch (_) {
    return '';
  }
}

function readMember(node) {
  // PackableHashTable<uint32,Fellow> nodes store the key first, followed by the
  // inline 0x30-byte Fellow. The next pointer is at node + 0x34.
  const fellow = node.add(4);
  return {
    id: readU32(node),
    name: readPString(fellow.add(4)),
    level: readU32(fellow.add(8)),
    cp_cache: readU32(fellow.add(0x0c)),
    lum_cache: readU32(fellow.add(0x10)),
    share_loot: readU32(fellow.add(0x14)),
    max_health: readU32(fellow.add(0x18)),
    max_stamina: readU32(fellow.add(0x1c)),
    max_mana: readU32(fellow.add(0x20)),
    current_health: readU32(fellow.add(0x24)),
    current_stamina: readU32(fellow.add(0x28)),
    current_mana: readU32(fellow.add(0x2c)),
    raw_fellow: rawHex(fellow, 0x30),
  };
}

function readFellowship(fellowship) {
  if (fellowship.isNull()) {
    return { present: false, members: [] };
  }
  if (!readableSpan(fellowship, 0x44)) {
    throw new Error('fellowship object is not readable');
  }

  const buckets = readPointer(fellowship.add(0x0c));
  const bucketCount = readU32(fellowship.add(0x10), LIMIT.buckets + 1);
  const declaredCount = readU32(fellowship.add(0x14), LIMIT.members + 1);
  if (bucketCount > LIMIT.buckets) {
    throw new Error('fellowship bucket count exceeds bound: ' + bucketCount);
  }
  if (declaredCount > LIMIT.members) {
    throw new Error('fellowship member count exceeds bound: ' + declaredCount);
  }
  if (bucketCount !== 0 && !readableSpan(buckets, bucketCount * 4)) {
    throw new Error('fellowship bucket array is not readable');
  }

  const seen = {};
  const members = [];
  for (let bucket = 0; bucket < bucketCount; ++bucket) {
    let node = readPointer(buckets.add(bucket * 4));
    while (!node.isNull()) {
      const key = node.toString();
      if (seen[key]) throw new Error('fellowship node cycle');
      seen[key] = true;
      if (!readableSpan(node, 0x3c)) {
        throw new Error('fellowship node is not readable');
      }
      members.push(readMember(node));
      if (members.length > LIMIT.members || members.length > declaredCount) {
        throw new Error('fellowship traversal exceeds declared count');
      }
      node = readPointer(node.add(0x34));
    }
  }
  if (members.length !== declaredCount) {
    throw new Error(
      'fellowship traversal visited ' + members.length +
      ', expected ' + declaredCount);
  }
  members.sort((a, b) => a.id - b.id);
  return {
    present: true,
    address: fellowship.toString(),
    name: readPString(fellowship.add(0x18)),
    leader_id: readU32(fellowship.add(0x1c)),
    share_xp: readU32(fellowship.add(0x20)),
    even_xp_split: readU32(fellowship.add(0x24)),
    open_fellow: readU32(fellowship.add(0x28)),
    locked: readU32(fellowship.add(0x2c)),
    bucket_count: bucketCount,
    declared_member_count: declaredCount,
    members: members,
  };
}

function readPlayerMapPosition() {
  const player = fGetPlayerSystem();
  if (player.isNull()) return { in_world: false };
  const playerObject = readPointer(BASE.add(RVA.playerGlobal));
  const smartBox = readPointer(BASE.add(RVA.smartBoxGlobal));
  let creatureMode = null;
  if (!smartBox.isNull() && !playerObject.isNull() &&
      readableSpan(smartBox, SMARTBOX_PLAYER + 4) &&
      readPointer(smartBox.add(SMARTBOX_PLAYER)).equals(playerObject)) {
    creatureMode = readU32(smartBox.add(SMARTBOX_CREATURE_MODE));
  }
  eastWestOut.writeDouble(0);
  northSouthOut.writeDouble(0);
  const outside = (fIsOutside(player) & 0xff) !== 0;
  const queryValid =
    (fInqPlayerCoords(player, eastWestOut, northSouthOut) & 0xff) !== 0;
  return {
    in_world: true,
    cell: playerObject.isNull() ? 0 : readU32(playerObject.add(PLAYER_CELL)),
    creature_mode: creatureMode,
    outside: outside,
    query_valid: queryValid,
    east_west: eastWestOut.readDouble(),
    north_south: northSouthOut.readDouble(),
  };
}

function snapshot() {
  const system = fGetFellowshipSystem();
  if (system.isNull() || !readableSpan(system, 0x14)) {
    return {
      fellowship_system: system.toString(),
      fellowship: { present: false, members: [] },
      player_map: readPlayerMapPosition(),
    };
  }
  return {
    fellowship_system: system.toString(),
    fellowship: readFellowship(readPointer(system.add(0x10))),
    player_map: readPlayerMapPosition(),
  };
}

function sample() {
  sampleCount++;
  try {
    const state = snapshot();
    const signature = JSON.stringify(state);
    if (signature !== lastSignature || sampleCount % HEARTBEAT_SAMPLES === 0) {
      send({
        type: 'world_map_fellowship_sample',
        sample: sampleCount,
        changed: signature !== lastSignature,
        state: state,
      });
      lastSignature = signature;
    }
  } catch (error) {
    send({
      type: 'world_map_fellowship_error',
      sample: sampleCount,
      error: String(error && error.stack ? error.stack : error),
    });
  }
}

function observeHandler(name, rva) {
  Interceptor.attach(BASE.add(rva), {
    onEnter(args) {
      const event = {
        type: 'world_map_fellowship_handler',
        handler: name,
        this_pointer: this.context.ecx.toString(),
      };
      if (name === 'update_fellow') {
        event.member_id = args[0].toUInt32();
        event.update_type = args[2].toUInt32();
        event.raw_fellow = rawHex(args[1], 0x30);
      } else if (name === 'full_update') {
        event.incoming_fellowship = args[0].toString();
      }
      send(event);
    },
  });
}

observeHandler('update_fellow', RVA.fellowshipUpdateFellow);
observeHandler('full_update', RVA.fellowshipFullUpdate);
observeHandler('delete_fellowship', RVA.fellowshipDelete);

try {
  fellowshipEndScene = resolveEndScene();
  Interceptor.attach(fellowshipEndScene, {
    onEnter() {
      const now = Date.now();
      if (sampleCount >= MAX_SAMPLES || now - lastSampleMs < SAMPLE_INTERVAL_MS) return;
      lastSampleMs = now;
      sample();
    },
  });
  send({
    type: 'world_map_fellowship_probe_ready',
    end_scene: fellowshipEndScene.toString(),
    end_scene_rva: endSceneRva(fellowshipEndScene),
    sample_interval_ms: SAMPLE_INTERVAL_MS,
    max_samples: MAX_SAMPLES,
  });
} catch (error) {
  send({
    type: 'world_map_fellowship_probe_error',
    stage: 'pump',
    error: String(error && error.stack ? error.stack : error),
  });
}
