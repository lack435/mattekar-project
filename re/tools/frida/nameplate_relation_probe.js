// nameplate_relation_probe.js -- S0 probe for floating nameplates (#2340).
//
// For every creature the client keeps in CObjectMaint's object table, on the render
// thread (EndScene entry listener), this samples:
//   * the player-relative position (SmartBox::convert_to_player_space, as gmRadarUI does)
//     and so the distance -- the question is how far the client keeps creature objects;
//   * ClientCombatSystem::ObjectIsAttackable(GetCombatSystem(), iid)   (Hostile)
//   * ACCWeenieObject::IsPlayer(weenie) and the pwd bitfield bit 3 it returns (Player)
//   * ACCWeenieObject::GetObjectName(weenie, 0, 0)                     (the name source)
// and reports per-sample class counts, the max distance seen, and whether every iid kept
// one class across samples. Self is skipped (ObjectIsAttackable(self) returns true).
//
// Read-only: the four client calls are queries (no wire traffic, no state change).
// Every call address is prologue-checked first; a mismatch disables the calls.
// Run through the ac-bridge run_frida_probe MCP tool (collect_seconds >= 12).
'use strict';

const MOD = Process.getModuleByName('acclient.exe');
const BASE = MOD.base;

const RVA_SMARTBOX = 0x43DA58;          // SmartBox* global
const RVA_OBJECT_MAINT = 0x442ADC;      // CObjectMaint* global
const RVA_TO_PLAYER = 0x052DE0;         // SmartBox::convert_to_player_space
const RVA_GET_COMBAT_SYSTEM = 0x16B210; // cdecl ClientCombatSystem*()  (returns [0x87166C])
const RVA_OBJECT_IS_ATTACKABLE = 0x16B340; // thiscall bool(this, uint iid)
const RVA_IS_PLAYER = 0x18D6C0;         // thiscall int(ACCWeenieObject*): pwd._bitfield >> 3 & 1
const RVA_GET_OBJECT_NAME = 0x18F510;   // thiscall char*(weenie, NameType, int)

// Object table (bridge/src/object_walk.cpp): CObjectMaint.object_table HashBase @ +132.
const OBJMAINT_TABLE = 132;
const HB_MASK = 4, HB_BUCKETS = 12, HB_SIZE = 16;
const N_NEXT = 4, N_ID = 8;
const PHYS_POSITION_CELL_ID = 0x4C;
const PHYS_CELL = 0x90;
const P_WEENIE = 300;
const W_IID = 0x08;
const W_ITEMTYPE = 0xD0;
const W_PWD_BITFIELD = 0x100;
const W_PWD_RADAR_ENUM = 0x108;      // RadarEnum: 2/3/4 showable (InqShowableOnRadar)
const ITEM_TYPE_CREATURE = 0x10;
const SMARTBOX_PLAYER_IID = 0xF4;
const SMARTBOX_PLAYER_PHYS = 0xF8;

const SAMPLE_INTERVAL_MS = 1000;
const MAX_SAMPLES = 10;
const MAX_EMITTED = 40;

// Known prologue (re/offsets/ui-semantic-events.md, the bridge's v115 world-name check).
const NAME_PROLOGUE = '83ec0c8b44241485c05355568bf15789';

function hexBytes(p, n) {
  const b = new Uint8Array(p.readByteArray(n));
  let s = '';
  for (let i = 0; i < b.length; ++i) s += (b[i] < 16 ? '0' : '') + b[i].toString(16);
  return s;
}

function disasm(p, count) {
  const out = [];
  let cur = p;
  for (let i = 0; i < count; ++i) {
    let ins;
    try { ins = Instruction.parse(cur); } catch (e) { break; }
    out.push(ins.mnemonic + ' ' + ins.opStr);
    cur = ins.next;
  }
  return out;
}

function readable(p, bytes) {
  if (p.isNull()) return false;
  const r = Process.findRangeByAddress(p);
  if (r === null || r.protection.indexOf('r') < 0) return false;
  return p.add(bytes - 1).compare(r.base.add(r.size)) < 0;
}

// ---- prologue checks -------------------------------------------------------------
const prologues = {};
function checkPrologues() {
  const gcs = BASE.add(RVA_GET_COMBAT_SYSTEM);
  const atk = BASE.add(RVA_OBJECT_IS_ATTACKABLE);
  const isp = BASE.add(RVA_IS_PLAYER);
  const nam = BASE.add(RVA_GET_OBJECT_NAME);
  prologues.getCombatSystem = { bytes: hexBytes(gcs, 16), asm: disasm(gcs, 2) };
  prologues.objectIsAttackable = { bytes: hexBytes(atk, 16), asm: disasm(atk, 6) };
  prologues.isPlayer = { bytes: hexBytes(isp, 16), asm: disasm(isp, 4) };
  prologues.getObjectName = { bytes: hexBytes(nam, 16), asm: disasm(nam, 3) };
  // GetCombatSystem must be `mov eax, [0x87166c]; ret`; IsPlayer must read pwd._bitfield
  // (+0x100); GetObjectName must match the bridge's recorded 16 bytes; ObjectIsAttackable
  // must start with a plausible entry (not padding).
  const gcsOk = prologues.getCombatSystem.bytes.indexOf('a16c168700c3') === 0;
  const ispOk = prologues.isPlayer.asm.join(';').indexOf('0x100') >= 0;
  const namOk = prologues.getObjectName.bytes === NAME_PROLOGUE;
  const atkFirst = atk.readU8();
  const atkOk = atkFirst !== 0xCC && atkFirst !== 0x90 && atkFirst !== 0x00;
  prologues.ok = { getCombatSystem: gcsOk, isPlayer: ispOk, getObjectName: namOk,
                   objectIsAttackable: atkOk };
  return gcsOk && ispOk && namOk && atkOk;
}
const callsAllowed = checkPrologues();

const fToPlayer = new NativeFunction(
  BASE.add(RVA_TO_PLAYER), 'int', ['pointer', 'pointer', 'pointer'], 'thiscall');
const fGetCombatSystem = new NativeFunction(BASE.add(RVA_GET_COMBAT_SYSTEM), 'pointer', [], 'mscdecl');
const fObjectIsAttackable = new NativeFunction(
  BASE.add(RVA_OBJECT_IS_ATTACKABLE), 'uint8', ['pointer', 'uint32'], 'thiscall');
const fIsPlayer = new NativeFunction(BASE.add(RVA_IS_PLAYER), 'int', ['pointer'], 'thiscall');
const fGetObjectName = new NativeFunction(
  BASE.add(RVA_GET_OBJECT_NAME), 'pointer', ['pointer', 'int', 'int'], 'thiscall');
const relOut = Memory.alloc(12);

// iid -> { name, classes: Set, maxDist }
const history = {};
let sampleCount = 0;
let lastSampleMs = 0;
let maxDistanceSeen = 0;
let maxHorizontalSeen = 0;
let endSceneCalls = 0;

function classify(attackable, isPlayer) {
  if (attackable) return 'HOSTILE';
  if (isPlayer) return 'PLAYER';
  return 'NPC';
}

function sample() {
  const objectMaint = BASE.add(RVA_OBJECT_MAINT).readPointer();
  const smartbox = BASE.add(RVA_SMARTBOX).readPointer();
  if (!readable(objectMaint, OBJMAINT_TABLE + 20) || !readable(smartbox, SMARTBOX_PLAYER_PHYS + 4)) {
    send({ type: 'invalid', reason: 'globals' });
    return;
  }
  const hb = objectMaint.add(OBJMAINT_TABLE);
  const ts = hb.add(HB_SIZE).readU32() >>> 0;
  if (ts === 0 || ts > 65536 || (ts & (ts - 1)) !== 0 || (hb.add(HB_MASK).readU32() >>> 0) !== ts - 1) {
    send({ type: 'invalid', reason: 'table shape', ts: ts });
    return;
  }
  const buckets = hb.add(HB_BUCKETS).readPointer();
  if (!readable(buckets, ts * 4)) { send({ type: 'invalid', reason: 'buckets' }); return; }
  const playerIid = smartbox.add(SMARTBOX_PLAYER_IID).readU32() >>> 0;
  const combatSystem = callsAllowed ? fGetCombatSystem() : ptr(0);

  let objects = 0;
  let creatures = 0;
  const counts = { HOSTILE: 0, PLAYER: 0, NPC: 0 };
  let isPlayerMismatch = 0;
  let radarHidden = 0;
  let selfInfo = null;
  const rows = [];
  for (let i = 0; i < ts; ++i) {
    let node = buckets.add(i * 4).readPointer();
    let guard = 0;
    while (!node.isNull() && guard++ < 2000) {
      objects++;
      const next = node.add(N_NEXT).readPointer();
      const iid = node.add(N_ID).readU32() >>> 0;
      const weenie = node.add(P_WEENIE).readPointer();
      if (iid === playerIid && callsAllowed && readable(weenie, W_PWD_RADAR_ENUM + 4)) {
        // Self is never published; record what the classifiers say about it once.
        selfInfo = { iid: '0x' + iid.toString(16), attackable: fObjectIsAttackable(combatSystem, iid) !== 0,
                     isPlayer: fIsPlayer(weenie) !== 0 };
      }
      if (iid !== playerIid && readable(weenie, W_PWD_RADAR_ENUM + 4) &&
          (weenie.add(W_IID).readU32() >>> 0) === iid &&
          ((weenie.add(W_ITEMTYPE).readU32() >>> 0) & ITEM_TYPE_CREATURE) !== 0 &&
          node.add(PHYS_POSITION_CELL_ID).readU32() !== 0 &&
          !node.add(PHYS_CELL).readPointer().isNull()) {
        creatures++;
        let dist = null;
        let horiz = null;
        if (fToPlayer(smartbox, node, relOut)) {
          const x = relOut.readFloat(), y = relOut.add(4).readFloat(), z = relOut.add(8).readFloat();
          dist = Math.sqrt(x * x + y * y + z * z);
          horiz = Math.sqrt(x * x + y * y);
          if (dist > maxDistanceSeen) maxDistanceSeen = dist;
          if (horiz > maxHorizontalSeen) maxHorizontalSeen = horiz;
        }
        let attackable = null, isPlayer = null, name = null;
        const radarEnum = weenie.add(W_PWD_RADAR_ENUM).readS32();
        if (radarEnum < 2 || radarEnum > 4) radarHidden++;
        const bit = ((weenie.add(W_PWD_BITFIELD).readU32() >>> 0) >> 3) & 1;
        if (callsAllowed) {
          attackable = fObjectIsAttackable(combatSystem, iid) !== 0;
          isPlayer = fIsPlayer(weenie) !== 0;
          if (isPlayer !== (bit === 1)) isPlayerMismatch++;
          const np = fGetObjectName(weenie, 0, 0);
          name = np.isNull() ? null : np.readCString();
        }
        const cls = callsAllowed ? classify(attackable, isPlayer) : null;
        if (cls) counts[cls]++;
        const key = '0x' + iid.toString(16).padStart(8, '0');
        const h = history[key] || (history[key] = { name: name, classes: {}, maxDist: 0 });
        if (cls) h.classes[cls] = (h.classes[cls] || 0) + 1;
        if (dist !== null && dist > h.maxDist) h.maxDist = dist;
        rows.push({ iid: key, name: name, cls: cls, attackable: attackable, isPlayer: isPlayer,
                    bitfieldPlayer: bit, radarEnum: radarEnum, dist: dist === null ? null : Math.round(dist * 10) / 10,
                    horiz: horiz === null ? null : Math.round(horiz * 10) / 10 });
      }
      node = next;
    }
  }
  rows.sort((a, b) => (a.dist === null ? 1e9 : a.dist) - (b.dist === null ? 1e9 : b.dist));
  sampleCount++;
  send({
    type: 'sample', sample: sampleCount, tableSize: ts, objects: objects, creatures: creatures,
    self: selfInfo, counts: counts, radarHidden: radarHidden, isPlayerMismatch: isPlayerMismatch,
    maxDistanceSeen: Math.round(maxDistanceSeen * 10) / 10,
    maxHorizontalSeen: Math.round(maxHorizontalSeen * 10) / 10,
    combatSystem: combatSystem.toString(),
    rows: sampleCount === 1 || sampleCount === MAX_SAMPLES ? rows.slice(0, MAX_EMITTED) : undefined,
    farthest: rows.filter(r => r.dist !== null).slice(-5),
  });
  if (sampleCount === MAX_SAMPLES) {
    const unstable = [];
    let tracked = 0;
    for (const k in history) {
      tracked++;
      if (Object.keys(history[k].classes).length > 1) {
        unstable.push({ iid: k, name: history[k].name, classes: history[k].classes });
      }
    }
    send({ type: 'stability', samples: sampleCount, trackedIids: tracked, unstable: unstable,
           maxDistanceSeen: Math.round(maxDistanceSeen * 10) / 10,
           maxHorizontalSeen: Math.round(maxHorizontalSeen * 10) / 10 });
  }
}

// #include _endscene.js
send({ type: 'prologues', callsAllowed: callsAllowed, prologues: prologues });
try {
  const endScene = resolveEndScene();
  Interceptor.attach(endScene, {
    onEnter() {
      endSceneCalls++;
      const now = Date.now();
      if (sampleCount >= MAX_SAMPLES || now - lastSampleMs < SAMPLE_INTERVAL_MS) return;
      lastSampleMs = now;
      try { sample(); }
      catch (e) { send({ type: 'error', error: String(e && e.stack ? e.stack : e) }); }
    },
  });
  send({ type: 'pump', ok: true, endScene: endScene.toString(), rva: endSceneRva(endScene) });
} catch (e) {
  send({ type: 'pump', ok: false, error: String(e && e.message ? e.message : e) });
}
