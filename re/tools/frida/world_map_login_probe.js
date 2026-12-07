// world_map_login_probe.js -- ADR 0026 P0 login and character-change proof.
//
// Starts on the native character list, selects one authoritative roster GID,
// enters through the client's own UI functions, and observes gmMapUI acquisition.
// The target is an existing disposable test character. Run through ac-bridge
// run_frida_probe for at least 20 s while launch_preworld_client is active.
'use strict';

// #include _endscene.js

const MOD = Process.getModuleByName('acclient.exe');
const BASE = MOD.base;
const RVA = {
  uiFlowGlobal: 0x43e72c,
  playerGlobal: 0x444d68,
  selectCharacter: 0x0ecdf0,
  enterGame: 0x0ee0d0,
  getPlayerSystem: 0x15e1d0,
  mapPrimaryVtable: 0x3abfc0,
  mapSecondaryVtable: 0x3abd18,
  mapUpdate: 0x0a21e0,
  inqPlayerCoords: 0x160e00,
  isOutside: 0x15e5c0,
};

const TARGET_GID = 0x50000012;
const TARGET_NAME = '+Re';
const CHARACTER_LIST_MODE = 0x1000000a;
const CHARACTER_MANAGEMENT_VTABLE = BASE.add(0x3c3fb0);
const MAP_SIZE = 0x670;
const MAP_SECONDARY_VTABLE = 0x5f8;
const MAP_PLAYER_ICON = 0x604;
const MAP_MARKER_AREA = 0x610;
const UI_REGION_FLAGS = 0xa4;
const PLAYER_CELL = 76;
const DISPATCH_DELAY_MS = 1000;
const SCAN_INTERVAL_MS = 1000;
const SAMPLE_INTERVAL_MS = 100;
const PROBE_MS = 60000;

const fSelectCharacter = new NativeFunction(
  BASE.add(RVA.selectCharacter), 'void', ['pointer', 'uint32'], 'thiscall');
const fEnterGame = new NativeFunction(
  BASE.add(RVA.enterGame), 'void', ['pointer'], 'thiscall');
const fGetPlayerSystem = new NativeFunction(
  BASE.add(RVA.getPlayerSystem), 'pointer', [], 'mscdecl');
const fMapUpdate = new NativeFunction(
  BASE.add(RVA.mapUpdate), 'int', ['pointer'], 'thiscall');
const fInqPlayerCoords = new NativeFunction(
  BASE.add(RVA.inqPlayerCoords), 'int', ['pointer', 'pointer', 'pointer'], 'thiscall');
const fIsOutside = new NativeFunction(
  BASE.add(RVA.isOutside), 'int', ['pointer'], 'thiscall');
const eastWestOut = Memory.alloc(8);
const northSouthOut = Memory.alloc(8);

function readable(p, bytes) {
  if (p.isNull()) return false;
  const range = Process.findRangeByAddress(p);
  if (range === null || range.protection.indexOf('r') < 0) return false;
  return p.add(bytes - 1).compare(range.base.add(range.size)) < 0;
}

function readPointer(rva) {
  try {
    return BASE.add(rva).readPointer();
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

function findMapUi() {
  const matches = [];
  const vtable = BASE.add(RVA.mapPrimaryVtable);
  for (const range of Process.enumerateRanges('rw-')) {
    let hits = [];
    try {
      hits = Memory.scanSync(range.base, range.size, vtable.toMatchPattern());
    } catch (e) {
      continue;
    }
    for (const hit of hits) {
      if (validMapUi(hit.address)) matches.push(hit.address);
    }
  }
  return matches;
}

function characterUi() {
  const flow = readPointer(RVA.uiFlowGlobal);
  if (flow.isNull() || !readable(flow, 0x98)) {
    throw new Error('UI flow is unavailable');
  }
  const mode = flow.add(0x8c).readU32();
  const ui = flow.add(0x94).readPointer();
  if (mode !== CHARACTER_LIST_MODE) {
    throw new Error('expected character-list mode, got 0x' + mode.toString(16));
  }
  if (ui.isNull() || !ui.readPointer().equals(CHARACTER_MANAGEMENT_VTABLE)) {
    throw new Error('character-management UI failed validation');
  }
  return ui;
}

let hook = null;
let mapUi = ptr(0);
let playerIcon = ptr(0);
let startedMs = 0;
let lastScanMs = 0;
let lastSampleMs = 0;
let dispatched = false;
let done = false;
let sampleCount = 0;

function sample(now) {
  const p = readPointer(RVA.playerGlobal);
  const playerSystem = fGetPlayerSystem();
  const mapValid = validMapUi(mapUi);
  const record = {
    type: 'world_map_login_sample',
    sample: ++sampleCount,
    elapsed_ms: now - startedMs,
    dispatched: dispatched,
    map_ui: mapUi.toString(),
    map_ui_valid: mapValid,
    player: p.toString(),
    player_system: playerSystem.toString(),
  };
  if (!p.isNull() && readable(p, PLAYER_CELL + 4)) {
    const cell = p.add(PLAYER_CELL).readU32();
    record.cell = '0x' + cell.toString(16).padStart(8, '0');
  }
  if (mapValid && !playerSystem.isNull()) {
    eastWestOut.writeDouble(0);
    northSouthOut.writeDouble(0);
    record.outside = (fIsOutside(playerSystem) & 0xff) !== 0;
    record.coordinates_valid =
      (fInqPlayerCoords(playerSystem, eastWestOut, northSouthOut) & 0xff) !== 0;
    record.east_west = eastWestOut.readDouble();
    record.north_south = northSouthOut.readDouble();
    record.player_icon_flags_before = playerIcon.add(UI_REGION_FLAGS).readU32();
    record.update_return = (fMapUpdate(mapUi) & 0xff) !== 0;
    record.player_icon_flags_after = playerIcon.add(UI_REGION_FLAGS).readU32();
  }
  send(record);
}

function finish(reason) {
  if (done) return;
  done = true;
  send({
    type: 'world_map_login_complete',
    reason: reason,
    target_gid: '0x' + TARGET_GID.toString(16),
    target_name: TARGET_NAME,
    samples: sampleCount,
    map_ui: mapUi.toString(),
    map_ui_valid: validMapUi(mapUi),
  });
  if (hook !== null) {
    hook.detach();
    hook = null;
  }
}

try {
  const before = findMapUi();
  if (before.length !== 0) {
    throw new Error('expected no gmMapUI on character list, found ' + before.length);
  }
  const endScene = resolveEndScene();
  hook = Interceptor.attach(endScene, {
    onEnter() {
      if (done) return;
      const now = Date.now();
      if (startedMs === 0) {
        startedMs = now;
        send({
          type: 'world_map_login_started',
          target_gid: '0x' + TARGET_GID.toString(16),
          target_name: TARGET_NAME,
          owner_matches_before: before.length,
          end_scene: endScene.toString(),
          end_scene_rva: endSceneRva(endScene),
        });
        }
        if (!dispatched && now - startedMs >= DISPATCH_DELAY_MS) {
          try {
            const ui = characterUi();
            fSelectCharacter(ui, TARGET_GID);
            fEnterGame(ui);
            dispatched = true;
            send({
              type: 'world_map_login_dispatched',
              target_gid: '0x' + TARGET_GID.toString(16),
              target_name: TARGET_NAME,
              ui: ui.toString(),
            });
          } catch (e) {
            send({
              type: 'world_map_login_error',
              error: String(e && e.stack ? e.stack : e),
            });
            finish('dispatch_error');
            return;
          }
        }
      // A whole-heap vtable scan takes long enough to starve cold-load progress
      // when repeated on EndScene. The player global is the cheap acquisition
      // edge: only begin scanning once the client has created the in-world player.
      const livePlayer = readPointer(RVA.playerGlobal);
      if (mapUi.isNull() && !livePlayer.isNull() &&
          now - lastScanMs >= SCAN_INTERVAL_MS) {
        lastScanMs = now;
        const matches = findMapUi();
        send({
          type: 'world_map_login_scan',
          elapsed_ms: now - startedMs,
          matches: matches.map(p => p.toString()),
        });
        if (matches.length === 1) {
          mapUi = matches[0];
          playerIcon = mapUi.add(MAP_PLAYER_ICON).readPointer();
        }
      }
      if (now - lastSampleMs >= SAMPLE_INTERVAL_MS) {
        lastSampleMs = now;
        sample(now);
      }
      if (now - startedMs >= PROBE_MS) finish('bounded_probe_complete');
    },
  });
} catch (e) {
  send({
    type: 'world_map_login_error',
    error: String(e && e.stack ? e.stack : e),
  });
  finish('setup_error');
}
