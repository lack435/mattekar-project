// radar_probe.js -- passive live probe for the retail gmRadarUI contact model.
//
// Finds the already-created gmRadarUI instance by its three final vtable pointers
// and samples the client-owned RadarInfo array. Run through the ac-bridge
// run_frida_probe MCP tool.
'use strict';

const MOD = Process.getModuleByName('acclient.exe');
const BASE = MOD.base;

// Ghidra addresses for the no-ASLR 2015 client build.
const RVA_DRAW_OBJECTS = 0x0D9FE0; // gmRadarUI::DrawObjects
const RVA_USE_TIME = 0x0DA500;     // gmRadarUI::UseTime
const RVA_DRAW_BLIP = 0x0D9690;    // gmRadarUI::DrawBlip
const RVA_TO_PLAYER = 0x052DE0;    // SmartBox::convert_to_player_space
const RVA_GET_OBJECT = 0x108890;   // CObjectMaint::GetObjectA
const RVA_GET_HEADING = 0x112010;  // CPhysicsObj::get_heading
const RVA_SMARTBOX = 0x43DA58;     // SmartBox* global
const RVA_OBJECT_MAINT = 0x442ADC; // CObjectMaint* global
const RVA_SELECTED = 0x471E54;     // selected object iid global

// gmRadarUI's three final vtable pointers, assigned by its constructor. The
// hosted client creates the UI before bridge injection and can skip DrawObjects
// while hidden, so hot-reload-safe discovery needs a bootstrap path.
// Matching all three pointers plus the bounded SmartArray shape makes the heap
// lookup specific to the one live gmRadarUI object.
const RVA_RADAR_PRIMARY_VTABLE = 0x3BED30;
const RVA_RADAR_NOTICE_VTABLE = 0x3BEA88;
const RVA_RADAR_QUALITY_VTABLE = 0x3BEA7C;

// PDB layout baseline (verified against existing live bridge offsets):
// gmRadarUI.m_aRadarInfos @ +0x604, SmartArray {data, capacity, count}.
const UI_RANGE = 0x600;
const UI_RADAR_INFOS = 0x604;
const UI_HOVER_IID = 0x610;
const UI_HEADING = 0x614;
const UI_CENTER = 0x618;
const UI_RADIUS = 0x620;

const RADAR_INFO_SIZE = 24;
const RI_OBJECT = 0;
const RI_COLOR = 4;
const RI_SHAPE = 20;

// ACCWeenieObject: inherited iid @ +8, _phys_obj @ +0x94, pwd @ +0x98.
// PublicWeenieDesc: bitfield/color/radar behavior @ +0x68/+0x6c/+0x70.
const W_IID = 0x08;
const W_PHYS = 0x94;
const W_PWD_BITFIELD = 0x100;
const W_PWD_BLIP_COLOR = 0x104;
const W_PWD_RADAR_ENUM = 0x108;

// CPhysicsObj guards used by retail DrawObjects before player-space conversion.
const PHYS_POSITION_CELL_ID = 0x4C;
const PHYS_CELL = 0x90;
const SMARTBOX_PLAYER_IID = 0xF4;
const SMARTBOX_PLAYER_PHYS = 0xF8;

const MAX_CONTACTS = 1024;
const MAX_EMITTED_CONTACTS = 128;
const SAMPLE_INTERVAL_MS = 500;
const MAX_SAMPLES = 100;
const ENABLE_TO_PLAYER = true;

const fToPlayer = new NativeFunction(
  BASE.add(RVA_TO_PLAYER), 'int', ['pointer', 'pointer', 'pointer'], 'thiscall');
const fGetObject = new NativeFunction(
  BASE.add(RVA_GET_OBJECT), 'pointer', ['pointer', 'uint32'], 'thiscall');
const fGetHeading = new NativeFunction(
  BASE.add(RVA_GET_HEADING), 'float', ['pointer'], 'thiscall');
const relOut = Memory.alloc(12);

let radarUi = ptr(0);
let radarSource = null;
let lastSampleMs = 0;
let sampleCount = 0;
let endSceneCalls = 0;
let invalidSamples = 0;
let highWater = 0;
let highWaterVisible = 0;

function round4(v) {
  return Math.round(v * 10000) / 10000;
}

function readable(p, bytes) {
  if (p.isNull()) return false;
  const r = Process.findRangeByAddress(p);
  if (r === null || r.protection.indexOf('r') < 0) return false;
  return p.add(bytes - 1).compare(r.base.add(r.size)) < 0;
}

function rememberUi(p, source) {
  if (p.isNull() || !readable(p.add(UI_RADAR_INFOS), 12)) return;
  radarUi = p;
  radarSource = source;
}

function forgetUi() {
  radarUi = ptr(0);
  radarSource = null;
}

function validateRadarUi(p) {
  try {
    if (!readable(p, 1664)) return false;
    if (!p.readPointer().equals(BASE.add(RVA_RADAR_PRIMARY_VTABLE))) return false;
    if (!p.add(1528).readPointer().equals(BASE.add(RVA_RADAR_NOTICE_VTABLE))) return false;
    if (!p.add(1532).readPointer().equals(BASE.add(RVA_RADAR_QUALITY_VTABLE))) return false;
    const range = p.add(UI_RANGE).readFloat();
    const infos = p.add(UI_RADAR_INFOS);
    const data = infos.readPointer();
    const count = infos.add(8).readU32() >>> 0;
    if (!Number.isFinite(range) || range < 1 || range > 500 || count > MAX_CONTACTS) return false;
    return count === 0 || readable(data, count * RADAR_INFO_SIZE);
  } catch (e) {
    return false;
  }
}

function findRadarUi() {
  const primary = BASE.add(RVA_RADAR_PRIMARY_VTABLE);
  const matches = [];
  const ranges = Process.enumerateRanges('rw-');
  for (const range of ranges) {
    let hits = [];
    try { hits = Memory.scanSync(range.base, range.size, primary.toMatchPattern()); }
    catch (e) { continue; }
    for (const hit of hits) {
      if (validateRadarUi(hit.address)) matches.push(hit.address);
    }
  }
  send({ type: 'radar_scan', ranges: ranges.length, matches: matches.map(p => p.toString()) });
  if (matches.length === 1) rememberUi(matches[0], 'VtableScan');
  return matches.length;
}

function collectDirectCalls(start, maxBytes) {
  const out = [];
  const end = start.add(maxBytes);
  let p = start;
  let guard = 0;
  while (p.compare(end) < 0 && guard++ < 1024) {
    let ins;
    try { ins = Instruction.parse(p); } catch (e) { break; }
    if (ins.mnemonic === 'call') {
      out.push({ at: p.toString(), rva: p.sub(BASE).toString(), op: ins.opStr });
    }
    if (ins.next.compare(p) <= 0) break;
    p = ins.next;
  }
  return out;
}

function sample(source, allowClientCalls) {
  if (radarUi.isNull()) return;
  try {
    // UI teardown leaves the primary vtable in place while destroying members,
    // then replaces the secondary vtables. Revalidate the complete signature and
    // array on every sample so a cached pointer never survives lifecycle churn.
    if (!validateRadarUi(radarUi)) {
      forgetUi();
      findRadarUi();
      if (radarUi.isNull()) return;
    }

    const range = radarUi.add(UI_RANGE).readFloat();
    const infos = radarUi.add(UI_RADAR_INFOS);
    const data = infos.readPointer();
    const capacityWord = infos.add(4).readU32() >>> 0;
    const count = infos.add(8).readU32() >>> 0;
    const hoverIid = radarUi.add(UI_HOVER_IID).readU32() >>> 0;
    const cachedHeading = radarUi.add(UI_HEADING).readFloat();
    const centerX = radarUi.add(UI_CENTER).readFloat();
    const centerY = radarUi.add(UI_CENTER + 4).readFloat();
    const radius = radarUi.add(UI_RADIUS).readS32();
    const selectedIid = BASE.add(RVA_SELECTED).readU32() >>> 0;
    const smartbox = BASE.add(RVA_SMARTBOX).readPointer();
    const objectMaint = BASE.add(RVA_OBJECT_MAINT).readPointer();
    let playerIid = 0;
    let headingDegrees = null;
    if (allowClientCalls && readable(smartbox, SMARTBOX_PLAYER_PHYS + 4)) {
      playerIid = smartbox.add(SMARTBOX_PLAYER_IID).readU32() >>> 0;
      const playerPhys = smartbox.add(SMARTBOX_PLAYER_PHYS).readPointer();
      if (readable(playerPhys, PHYS_CELL + 4)) {
        try {
          const heading = fGetHeading(playerPhys);
          if (Number.isFinite(heading)) headingDegrees = round4(heading);
        } catch (e) {}
      }
    }

    if (!Number.isFinite(range) || range < 1 || range > 500 ||
        !Number.isFinite(cachedHeading) || count > MAX_CONTACTS ||
        (count !== 0 && !readable(data, count * RADAR_INFO_SIZE))) {
      invalidSamples++;
      send({ type: 'radar_invalid', source: source, ui: radarUi.toString(),
             range: range, cachedHeading: cachedHeading, count: count,
             data: data.toString(), invalidSamples: invalidSamples });
      forgetUi();
      return;
    }

    highWater = Math.max(highWater, count);
    const contacts = [];
    const focusedContacts = [];
    let convertedCount = 0;
    let visibleCount = 0;
    let verticallyDimmedCount = 0;
    const shapeCounts = {};
    const rawColorCounts = {};
    for (let i = 0; i < count; ++i) {
      const ri = data.add(i * RADAR_INFO_SIZE);
      const object = ri.add(RI_OBJECT).readPointer();
      if (object.isNull() || !readable(object, W_PWD_RADAR_ENUM + 4)) continue;

      const iid = object.add(W_IID).readU32() >>> 0;
      const cachedPhys = object.add(W_PHYS).readPointer();
      let phys = ptr(0);
      let relative = null;
      // Match retail DrawObjects: reacquire physics by iid, then reject objects
      // without a live cell/Position before invoking the client conversion.
      if (ENABLE_TO_PLAYER && allowClientCalls &&
          readable(smartbox, SMARTBOX_PLAYER_PHYS + 4) && readable(objectMaint, 4)) {
        try {
          phys = fGetObject(objectMaint, iid);
          if (readable(phys, PHYS_CELL + 4) &&
              !phys.add(PHYS_CELL).readPointer().isNull() &&
              phys.add(PHYS_POSITION_CELL_ID).readU32() !== 0 &&
              fToPlayer(smartbox, phys, relOut)) {
            relative = [round4(relOut.readFloat()), round4(relOut.add(4).readFloat()),
                        round4(relOut.add(8).readFloat())];
          }
        } catch (e) {}
      }

      let distance = null;
      let visible = null;
      let alpha = null;
      let screenUnrounded = null;
      if (relative !== null) {
        convertedCount++;
        const distanceSq = relative[0] * relative[0] + relative[1] * relative[1];
        distance = round4(Math.sqrt(distanceSq));
        visible = distanceSq < (range - 1.0) * (range - 1.0);
        alpha = Math.abs(relative[2]) < 5.0 ? 1.0 : 0.65;
        if (visible) visibleCount++;
        if (alpha < 1.0) verticallyDimmedCount++;
        const scale = radius / range;
        screenUnrounded = [round4(centerX + relative[0] * scale),
                           round4(centerY - relative[1] * scale)];
      }

      const shape = ri.add(RI_SHAPE).readU32() >>> 0;
      const rawColor = object.add(W_PWD_BLIP_COLOR).readU32() >>> 0;
      shapeCounts[String(shape)] = (shapeCounts[String(shape)] || 0) + 1;
      rawColorCounts[String(rawColor)] = (rawColorCounts[String(rawColor)] || 0) + 1;

      const contact = {
        index: i,
        iid: '0x' + iid.toString(16).padStart(8, '0'),
        object: object.toString(),
        phys: phys.toString(),
        cachedPhys: cachedPhys.toString(),
        rawBitfield: '0x' + (object.add(W_PWD_BITFIELD).readU32() >>> 0).toString(16),
        rawColor: rawColor,
        radarEnum: object.add(W_PWD_RADAR_ENUM).readU32() >>> 0,
        color: [round4(ri.add(RI_COLOR).readFloat()),
                round4(ri.add(RI_COLOR + 4).readFloat()),
                round4(ri.add(RI_COLOR + 8).readFloat()),
                round4(ri.add(RI_COLOR + 12).readFloat())],
        shape: shape,
        relative: relative,
        distance: distance,
        visible: visible,
        alpha: alpha,
        screenUnrounded: screenUnrounded,
        selected: iid === selectedIid,
        hovered: iid === hoverIid,
      };
      if (contacts.length < MAX_EMITTED_CONTACTS) contacts.push(contact);
      if (contact.selected || contact.hovered) focusedContacts.push(contact);
    }

    highWaterVisible = Math.max(highWaterVisible, visibleCount);
    const fullSnapshot = sampleCount === 0;
    const emittedContacts = fullSnapshot
      ? contacts
      : focusedContacts;
    sampleCount++;
    send({
      type: 'radar_snapshot',
      sample: sampleCount,
      source: source,
      ui: radarUi.toString(),
      pointerSize: Process.pointerSize,
      data: data.toString(),
      capacityWord: '0x' + capacityWord.toString(16),
      count: count,
      highWater: highWater,
      visibleCount: visibleCount,
      highWaterVisible: highWaterVisible,
      convertedCount: convertedCount,
      verticallyDimmedCount: verticallyDimmedCount,
      shapeCounts: shapeCounts,
      rawColorCounts: rawColorCounts,
      fullSnapshot: fullSnapshot,
      emitted: emittedContacts.length,
      truncatedForProbe: count > MAX_EMITTED_CONTACTS,
      range: round4(range),
      playerIid: '0x' + playerIid.toString(16).padStart(8, '0'),
      headingDegrees: headingDegrees,
      cachedUiHeadingDegrees: round4(cachedHeading),
      center: [round4(centerX), round4(centerY)],
      radius: radius,
      selectedIid: '0x' + selectedIid.toString(16).padStart(8, '0'),
      hoverIid: '0x' + hoverIid.toString(16).padStart(8, '0'),
      contacts: emittedContacts,
      hooks: { endScene: endSceneCalls },
    });
  } catch (e) {
    invalidSamples++;
    send({ type: 'radar_error', source: source, ui: radarUi.toString(),
           error: String(e && e.stack ? e.stack : e), invalidSamples: invalidSamples });
    forgetUi();
  }
}

function maybeSample(source, allowClientCalls) {
  const now = Date.now();
  if (sampleCount >= MAX_SAMPLES || now - lastSampleMs < SAMPLE_INTERVAL_MS) return;
  lastSampleMs = now;
  sample(source, allowClientCalls);
}

// Bootstrap the already-created hidden UI. Client function calls are made only
// from EndScene on the client's render thread; the timer is a passive fallback.
findRadarUi();
let pumpInstalled = false;

// Shared Decal-safe runtime EndScene resolver. Never hardcode a d3d9.dll RVA.
// #include _endscene.js
try {
  const endScene = resolveEndScene();
  Interceptor.attach(endScene, {
    onEnter() {
      endSceneCalls++;
      maybeSample('EndScene', true);
    },
  });
  pumpInstalled = true;
  send({ type: 'pump', ok: true, endScene: endScene.toString(), rva: endSceneRva(endScene) });
} catch (e) {
  send({ type: 'pump', ok: false, error: String(e && e.message ? e.message : e) });
}

const sampleTimer = setInterval(function () {
  if (radarUi.isNull()) findRadarUi();
  if (!pumpInstalled) maybeSample(radarSource || 'Timer', false);
  if (sampleCount >= MAX_SAMPLES) clearInterval(sampleTimer);
}, SAMPLE_INTERVAL_MS);

send({
  type: 'radar_ready',
  module: MOD.name,
  base: BASE.toString(),
  drawObjects: BASE.add(RVA_DRAW_OBJECTS).toString(),
  useTime: BASE.add(RVA_USE_TIME).toString(),
  drawBlip: BASE.add(RVA_DRAW_BLIP).toString(),
  toPlayer: BASE.add(RVA_TO_PLAYER).toString(),
  getObject: BASE.add(RVA_GET_OBJECT).toString(),
  getHeading: BASE.add(RVA_GET_HEADING).toString(),
  pdb: {
    gmRadarUiSize: 1664,
    radarInfos: UI_RADAR_INFOS,
    radarInfoSize: RADAR_INFO_SIZE,
    weeniePhys: W_PHYS,
    pwdBitfield: W_PWD_BITFIELD,
    pwdBlipColor: W_PWD_BLIP_COLOR,
    pwdRadarEnum: W_PWD_RADAR_ENUM,
  },
  drawObjectsCalls: collectDirectCalls(BASE.add(RVA_DRAW_OBJECTS), 0x3a0),
  projection: 'x=centerX+relativeX*(radius/range); y=centerY-relativeY*(radius/range); ftol2',
});
