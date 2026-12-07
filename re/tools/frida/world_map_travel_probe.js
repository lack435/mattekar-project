// world_map_travel_probe.js -- ADR 0026 P0 continuous surface-travel proof.
//
// Starting from an outdoor position near a landblock edge, walks forward through
// the client's own ACCmdInterp::SetMotion path, samples the retail map decision,
// coordinates, cell, and marker every 250 ms, then releases movement. Run on a
// disposable test character through ac-bridge run_frida_probe for at least 16 s.
'use strict';

// #include _endscene.js

const MOD = Process.getModuleByName('acclient.exe');
const BASE = MOD.base;
const RVA = {
  playerGlobal: 0x444d68,
  mapPrimaryVtable: 0x3abfc0,
  mapSecondaryVtable: 0x3abd18,
  mapUpdate: 0x0a21e0,
  getPlayerSystem: 0x15e1d0,
  inqPlayerCoords: 0x160e00,
  isOutside: 0x15e5c0,
  setMotion: 0x18c140,
};

const CMD_INTERP_VTABLE = BASE.add(0x3e4bd0);
const WALK_FORWARD = 0x45000005;
const READY_STAND = 0x41000003;
const MAP_SIZE = 0x670;
const MAP_SECONDARY_VTABLE = 0x5f8;
const MAP_PLAYER_ICON = 0x604;
const MAP_MARKER_AREA = 0x610;
const UI_REGION_FLAGS = 0xa4;
const PLAYER_CELL = 76;
const PLAYER_ORIGIN = 132;
const SAMPLE_INTERVAL_MS = 250;
const WALK_MS = 12000;

const fMapUpdate = new NativeFunction(
  BASE.add(RVA.mapUpdate), 'int', ['pointer'], 'thiscall');
const fGetPlayerSystem = new NativeFunction(
  BASE.add(RVA.getPlayerSystem), 'pointer', [], 'mscdecl');
const fInqPlayerCoords = new NativeFunction(
  BASE.add(RVA.inqPlayerCoords), 'int', ['pointer', 'pointer', 'pointer'], 'thiscall');
const fIsOutside = new NativeFunction(
  BASE.add(RVA.isOutside), 'int', ['pointer'], 'thiscall');
const fSetMotion = new NativeFunction(
  BASE.add(RVA.setMotion), 'void', ['pointer', 'uint32', 'int'], 'thiscall');
const eastWestOut = Memory.alloc(8);
const northSouthOut = Memory.alloc(8);

function readable(p, bytes) {
  if (p.isNull()) return false;
  const range = Process.findRangeByAddress(p);
  if (range === null || range.protection.indexOf('r') < 0) return false;
  return p.add(bytes - 1).compare(range.base.add(range.size)) < 0;
}

function player() {
  try {
    return BASE.add(RVA.playerGlobal).readPointer();
  } catch (e) {
    return ptr(0);
  }
}

function validMapUi(p) {
  try {
    if (!readable(p, MAP_SIZE)) return false;
    if (!p.readPointer().equals(BASE.add(RVA.mapPrimaryVtable))) return false;
    if (!p.add(MAP_SECONDARY_VTABLE).readPointer().equals(
        BASE.add(RVA.mapSecondaryVtable))) return false;
    const x0 = p.add(MAP_MARKER_AREA).readS32();
    const y0 = p.add(MAP_MARKER_AREA + 4).readS32();
    const x1 = p.add(MAP_MARKER_AREA + 8).readS32();
    const y1 = p.add(MAP_MARKER_AREA + 12).readS32();
    return !p.add(MAP_PLAYER_ICON).readPointer().isNull() &&
      x0 >= 0 && y0 >= 0 && x1 >= x0 && y1 >= y0 &&
      x1 - x0 < 4096 && y1 - y0 < 4096;
  } catch (e) {
    return false;
  }
}

function findUniquePointer(vtable, validator) {
  const matches = [];
  for (const range of Process.enumerateRanges('rw-')) {
    let hits = [];
    try {
      hits = Memory.scanSync(range.base, range.size, vtable.toMatchPattern());
    } catch (e) {
      continue;
    }
    for (const hit of hits) {
      if (validator(hit.address)) matches.push(hit.address);
    }
  }
  return matches;
}

function findMapUi() {
  return findUniquePointer(BASE.add(RVA.mapPrimaryVtable), validMapUi);
}

function findCmdInterp(p) {
  return findUniquePointer(CMD_INTERP_VTABLE, candidate => {
    try {
      return readable(candidate, 12) &&
        candidate.readPointer().equals(CMD_INTERP_VTABLE) &&
        candidate.add(8).readPointer().equals(p);
    } catch (e) {
      return false;
    }
  });
}

let hook = null;
let mapUi = ptr(0);
let cmdInterp = ptr(0);
let startMs = 0;
let lastSampleMs = 0;
let firstCell = 0;
let lastCell = 0;
let sampleCount = 0;
let walking = false;
let done = false;

function stop(reason) {
  if (done) return;
  done = true;
  try {
    if (walking && !cmdInterp.isNull()) {
      fSetMotion(cmdInterp, WALK_FORWARD, 0);
      fSetMotion(cmdInterp, READY_STAND, 1);
    }
  } catch (e) {
    send({ type: 'world_map_travel_cleanup_error', error: String(e) });
  }
  walking = false;
  send({
    type: 'world_map_travel_complete',
    reason: reason,
    samples: sampleCount,
    first_cell: '0x' + firstCell.toString(16).padStart(8, '0'),
    last_cell: '0x' + lastCell.toString(16).padStart(8, '0'),
    crossed_landblock: (firstCell >>> 16) !== (lastCell >>> 16),
  });
  if (hook !== null) {
    hook.detach();
    hook = null;
  }
}

function sample(now, p) {
  const playerSystem = fGetPlayerSystem();
  if (playerSystem.isNull()) throw new Error('player system is null');
  eastWestOut.writeDouble(0);
  northSouthOut.writeDouble(0);
  const cell = p.add(PLAYER_CELL).readU32();
  if (sampleCount === 0) firstCell = cell;
  lastCell = cell;
  const icon = mapUi.add(MAP_PLAYER_ICON).readPointer();
  const record = {
    type: 'world_map_travel_sample',
    sample: ++sampleCount,
    elapsed_ms: now - startMs,
    cell: '0x' + cell.toString(16).padStart(8, '0'),
    landblock: '0x' + (cell >>> 16).toString(16).padStart(4, '0'),
    origin: [
      p.add(PLAYER_ORIGIN).readFloat(),
      p.add(PLAYER_ORIGIN + 4).readFloat(),
      p.add(PLAYER_ORIGIN + 8).readFloat(),
    ],
    outside: (fIsOutside(playerSystem) & 0xff) !== 0,
  };
  record.coordinates_valid =
    (fInqPlayerCoords(playerSystem, eastWestOut, northSouthOut) & 0xff) !== 0;
  record.east_west = eastWestOut.readDouble();
  record.north_south = northSouthOut.readDouble();
  record.player_icon_flags_before = icon.add(UI_REGION_FLAGS).readU32();
  record.update_return = (fMapUpdate(mapUi) & 0xff) !== 0;
  record.player_icon_flags_after = icon.add(UI_REGION_FLAGS).readU32();
  send(record);
}

try {
  const maps = findMapUi();
  const p = player();
  const interps = findCmdInterp(p);
  if (maps.length !== 1) throw new Error('expected one gmMapUI, found ' + maps.length);
  if (p.isNull()) throw new Error('local player is null');
  if (interps.length !== 1) {
    throw new Error('expected one ACCmdInterp, found ' + interps.length);
  }
  mapUi = maps[0];
  cmdInterp = interps[0];
  const endScene = resolveEndScene();
  hook = Interceptor.attach(endScene, {
    onEnter() {
      if (done) return;
      const now = Date.now();
      const livePlayer = player();
      if (livePlayer.isNull()) {
        stop('player_lost');
        return;
      }
      if (!walking) {
        startMs = now;
        fSetMotion(cmdInterp, WALK_FORWARD, 1);
        walking = true;
        send({
          type: 'world_map_travel_started',
          map_ui: mapUi.toString(),
          cmd_interp: cmdInterp.toString(),
          end_scene: endScene.toString(),
          end_scene_rva: endSceneRva(endScene),
        });
      }
      if (now - lastSampleMs >= SAMPLE_INTERVAL_MS) {
        lastSampleMs = now;
        sample(now, livePlayer);
      }
      if (now - startMs >= WALK_MS) stop('bounded_walk_complete');
    },
  });
} catch (e) {
  send({
    type: 'world_map_travel_error',
    error: String(e && e.stack ? e.stack : e),
  });
  stop('setup_error');
}
