// Read-only discovery probe for the retail melee/missile combat bar.
//
// Run through the ac-bridge `run_frida_probe` MCP tool. This script validates the
// existing action-bar container, resolves gmCombatUI's retail controls, snapshots
// ClientCombatSystem, and records the native UI/combat notifications. It never
// changes combat mode, options, attack height, desired power, selection, or input.
// Controlled mutation belongs in a separate driver after these read paths and
// handler signatures have been live-verified.
'use strict';

const m = Process.getModuleByName('acclient.exe');
const B = m.base;

const G = {
  UiElementManager: 0x43E03C,
  PlayerSystem: 0x47119C,
  CombatSystem: 0x47166C,
};

const RVA = {
  GetChildRecursive: 0x063C00,
  GmAttackHeightChanged: 0x0CCC70,
  GmSetPowerbarLevel: 0x0CCCD0,
  GmDesiredAttackPowerChanged: 0x0CCD00,
  GmListenToElementMessage: 0x0CD020,
  GmSetCombatMode: 0x0CD210,
  SetPowerBarLevel: 0x16B5D0,
  HidePowerBar: 0x16B5F0,
  StartPowerBarBuild: 0x16BAF0,
  ExecuteAttack: 0x16C8C0,
  EndAttackRequest: 0x16CE30,
  SetRequestedAttackHeight: 0x16D640,
  NoticeAttackHeightChanged: 0x2AAE10,
  NoticeDesiredAttackPowerChanged: 0x2AAE60,
  NoticeSetPowerbarLevel: 0x2A36D0,
  AutoRepeatAttack: 0x1D3A90,
  UseChargeAttack: 0x1D4250,
};

const VT = {
  CombatPanel: 0x3C5FB8,
  FloatyCombatPanel: 0x3BDC98,
  CombatUi: 0x3B9770,
  SpellUi: 0x3B7298,
};

const OFF = {
  UiManagerElements: 0x14,
  SmartData: 0x00,
  SmartNum: 0x08,
  PanelChildren: 0x5FC,
  PanelCurrent: 0x608,
  PanelDefault: 0x60C,
  PanelChildSize: 12,
  PlayerModule: 0x34,
};

const PANEL_COMBAT_ID = 17;
const PANEL_SPELL_ID = 22;
const MAX_UI_ELEMENTS = 65536;
const MAX_EVENTS = 512;
const QUIET = globalThis.COMBAT_BAR_QUIET === true;

const ELEMENTS = {
  RootCombat: 0x1000004B,
  PowerSlider: 0x1000004F,
  PowerMeter: 0x10000050,
  HighAttack: 0x10000057,
  MediumAttack: 0x10000058,
  LowAttack: 0x10000059,
};

let eventCount = 0;
let lastGmPowerBarMode = null;
let lastClientPowerLevel = null;

function ptext(value) {
  return value && !value.isNull() ? value.toString() : '0x0';
}

function readPtr(address) {
  try { return address.readPointer(); } catch (e) { return ptr(0); }
}

function readU32(address) {
  try { return address.readU32() >>> 0; } catch (e) { return null; }
}

function readU8(address) {
  try { return address.readU8() >>> 0; } catch (e) { return null; }
}

function readF32(address) {
  try {
    const value = address.readFloat();
    return Number.isFinite(value) ? value : null;
  } catch (e) { return null; }
}

function readF64(address) {
  try {
    const value = address.readDouble();
    return Number.isFinite(value) ? value : null;
  } catch (e) { return null; }
}

function stackU32(context, index) {
  try { return context.esp.add(4 + index * 4).readU32() >>> 0; }
  catch (e) { return null; }
}

function bitsToFloat(bits) {
  if (bits === null) return null;
  const bytes = new ArrayBuffer(4);
  new Uint32Array(bytes)[0] = bits >>> 0;
  const value = new Float32Array(bytes)[0];
  return Number.isFinite(value) ? value : null;
}

function bytesAt(rva, count) {
  try {
    return Array.from(new Uint8Array(B.add(rva).readByteArray(count)))
      .map(value => value.toString(16).padStart(2, '0')).join(' ');
  } catch (e) { return null; }
}

function validatePanel(panel) {
  try {
    if (panel.isNull()) return null;
    const panelVt = panel.readPointer();
    if (!panelVt.equals(B.add(VT.CombatPanel)) &&
        !panelVt.equals(B.add(VT.FloatyCombatPanel))) return null;
    const children = panel.add(OFF.PanelChildren);
    const data = children.add(OFF.SmartData).readPointer();
    const count = children.add(OFF.SmartNum).readU32();
    if (data.isNull() || count !== 2) return null;
    let combatUi = ptr(0);
    let spellUi = ptr(0);
    const records = [];
    for (let index = 0; index < count; index++) {
      const record = data.add(index * OFF.PanelChildSize);
      const child = record.readPointer();
      const panelId = record.add(4).readU32() >>> 0;
      const childVt = child.isNull() ? ptr(0) : child.readPointer();
      records.push({ index, panelId, child: ptext(child), vtable: ptext(childVt),
                     vtableRva: childVt.isNull() ? null : childVt.sub(B).toString() });
      if (panelId === PANEL_COMBAT_ID && childVt.equals(B.add(VT.CombatUi))) combatUi = child;
      if (panelId === PANEL_SPELL_ID && childVt.equals(B.add(VT.SpellUi))) spellUi = child;
    }
    if (combatUi.isNull() || spellUi.isNull()) return null;
    const current = panel.add(OFF.PanelCurrent).readPointer();
    if (!current.isNull() && !current.equals(combatUi) && !current.equals(spellUi)) return null;
    return {
      panel, combatUi, spellUi, current,
      report: {
        panel: ptext(panel), panelVtable: ptext(panelVt),
        current: ptext(current), defaultPanel: ptext(panel.add(OFF.PanelDefault).readPointer()),
        records,
      },
    };
  } catch (e) { return null; }
}

function findPanel() {
  try {
    const manager = B.add(G.UiElementManager).readPointer();
    if (manager.isNull()) return null;
    const elements = manager.add(OFF.UiManagerElements);
    const data = elements.add(OFF.SmartData).readPointer();
    const count = elements.add(OFF.SmartNum).readU32();
    if (data.isNull() || count === 0 || count > MAX_UI_ELEMENTS) return null;
    let match = null;
    for (let index = 0; index < count; index++) {
      const candidate = data.add(index * 4).readPointer();
      if (candidate.isNull()) continue;
      let vt;
      try { vt = candidate.readPointer(); } catch (e) { continue; }
      if (!vt.equals(B.add(VT.CombatPanel)) && !vt.equals(B.add(VT.FloatyCombatPanel))) continue;
      const valid = validatePanel(candidate);
      if (!valid || match !== null) return null;
      match = valid;
    }
    return match;
  } catch (e) { return null; }
}

const fGetChildRecursive = new NativeFunction(B.add(RVA.GetChildRecursive),
  'pointer', ['pointer', 'uint32'], 'thiscall');
const fAutoRepeatAttack = new NativeFunction(B.add(RVA.AutoRepeatAttack),
  'bool', ['pointer'], 'thiscall');
const fUseChargeAttack = new NativeFunction(B.add(RVA.UseChargeAttack),
  'bool', ['pointer'], 'thiscall');

function combatState() {
  const cs = readPtr(B.add(G.CombatSystem));
  if (cs.isNull()) return { pointer: '0x0' };
  return {
    pointer: ptext(cs),
    combatMode: readU32(cs.add(0x1C)),
    pendingCombatMode: readU32(cs.add(0x20)),
    requestedAttackHeight: readU32(cs.add(0x24)),
    buildStartTime: readF64(cs.add(0x28)),
    buildInProgress: readU8(cs.add(0x30)),
    powerBarMode: readU32(cs.add(0x34)),
    latestPowerBarLevel: readF32(cs.add(0x38)),
    attackInProgress: readU8(cs.add(0x3C)),
    attackServerResponsePending: readU8(cs.add(0x3D)),
    attackRequestInProgress: readU8(cs.add(0x3E)),
    requestedAttackPower: readF32(cs.add(0x40)),
    repeatAttacking: readU8(cs.add(0x44)),
    currentBuildIsAutomatic: readU8(cs.add(0x45)),
    targetWillinglyLost: readU8(cs.add(0x46)),
    attackWhenResponseReceived: readU8(cs.add(0x47)),
    attackWhenResponseReceivedPower: readF32(cs.add(0x48)),
    uiRequestedPower: readF32(cs.add(0x4C)),
    advancedCombatModeField: readU8(cs.add(0x50)),
  };
}

function optionState() {
  const playerSystem = readPtr(B.add(G.PlayerSystem));
  if (playerSystem.isNull()) return { playerSystem: '0x0' };
  const playerModule = playerSystem.add(OFF.PlayerModule);
  const out = { playerSystem: ptext(playerSystem), playerModule: ptext(playerModule) };
  try { out.autoRepeatAttack = !!fAutoRepeatAttack(playerModule); }
  catch (e) { out.autoRepeatError = String(e); }
  try { out.useChargeAttack = !!fUseChargeAttack(playerModule); }
  catch (e) { out.useChargeError = String(e); }
  return out;
}

function controlState(combatUi) {
  const controls = {};
  for (const [name, id] of Object.entries(ELEMENTS)) {
    try {
      const control = fGetChildRecursive(combatUi, id);
      controls[name] = {
        id: '0x' + id.toString(16).toUpperCase(),
        pointer: ptext(control),
        vtable: control.isNull() ? '0x0' : ptext(control.readPointer()),
      };
    } catch (e) {
      controls[name] = { id: '0x' + id.toString(16).toUpperCase(), error: String(e) };
    }
  }
  return controls;
}

function snapshot(reason) {
  const panel = findPanel();
  return {
    reason,
    moduleBase: ptext(B),
    panel: panel ? panel.report : null,
    controls: panel ? controlState(panel.combatUi) : null,
    combat: combatState(),
    options: optionState(),
  };
}

function emitEvent(name, details) {
  if (QUIET && (name === 'gmCombatUI.SetPowerbarLevel' ||
                name === 'ClientCombatSystem.SetPowerBarLevel' ||
                name === 'CM_Character.SetPowerbarLevel')) return;
  if (eventCount++ >= MAX_EVENTS) return;
  send({ type: 'combat_bar_event', name, details, state: combatState() });
}

function attach(name, rva, enter) {
  const address = B.add(rva);
  try {
    Interceptor.attach(address, { onEnter() { enter.call(this, this.context); } });
    return { name, rva: '0x' + rva.toString(16).toUpperCase(), address: ptext(address),
             prologue: bytesAt(rva, 12), installed: true };
  } catch (e) {
    return { name, rva: '0x' + rva.toString(16).toUpperCase(), address: ptext(address),
             prologue: bytesAt(rva, 12), installed: false, error: String(e) };
  }
}

const hooks = [];
hooks.push(attach('gmCombatUI.AttackHeightChanged', RVA.GmAttackHeightChanged, function(ctx) {
  emitEvent('gmCombatUI.AttackHeightChanged', { self: ptext(ctx.ecx), height: stackU32(ctx, 0) });
}));
hooks.push(attach('gmCombatUI.SetPowerbarLevel', RVA.GmSetPowerbarLevel, function(ctx) {
  const mode = stackU32(ctx, 0);
  if (mode !== lastGmPowerBarMode) {
    lastGmPowerBarMode = mode;
    emitEvent('gmCombatUI.SetPowerbarLevel', { self: ptext(ctx.ecx), mode });
  }
}));
hooks.push(attach('gmCombatUI.DesiredAttackPowerChanged', RVA.GmDesiredAttackPowerChanged,
  function(ctx) {
    const bits = stackU32(ctx, 0);
    emitEvent('gmCombatUI.DesiredAttackPowerChanged', { self: ptext(ctx.ecx), bits,
                                                        power: bitsToFloat(bits) });
  }));
hooks.push(attach('gmCombatUI.ListenToElementMessage', RVA.GmListenToElementMessage,
  function(ctx) {
    const message = ptr(stackU32(ctx, 0));
    if (message.isNull()) return;
    const element = readU32(message);
    if (element !== ELEMENTS.PowerSlider && element !== ELEMENTS.HighAttack &&
        element !== ELEMENTS.MediumAttack && element !== ELEMENTS.LowAttack) return;
    emitEvent('gmCombatUI.ListenToElementMessage', {
      self: ptext(ctx.ecx), message: ptext(message), element,
      messageType: readU32(message.add(8)), valueBits: readU32(message.add(12)),
    });
  }));
hooks.push(attach('gmCombatUI.SetCombatMode', RVA.GmSetCombatMode, function(ctx) {
  emitEvent('gmCombatUI.SetCombatMode', { self: ptext(ctx.ecx), mode: stackU32(ctx, 0) });
}));
hooks.push(attach('ClientCombatSystem.SetPowerBarLevel', RVA.SetPowerBarLevel, function(ctx) {
  const bits = stackU32(ctx, 0);
  const level = bitsToFloat(bits);
  if (lastClientPowerLevel === null || level === null ||
      Math.abs(level - lastClientPowerLevel) >= 0.1 || level === 0 || level === 1) {
    lastClientPowerLevel = level;
    emitEvent('ClientCombatSystem.SetPowerBarLevel', { self: ptext(ctx.ecx), bits, level });
  }
}));
hooks.push(attach('ClientCombatSystem.HidePowerBar', RVA.HidePowerBar, function(ctx) {
  emitEvent('ClientCombatSystem.HidePowerBar', { self: ptext(ctx.ecx) });
}));
hooks.push(attach('ClientCombatSystem.StartPowerBarBuild', RVA.StartPowerBarBuild, function(ctx) {
  emitEvent('ClientCombatSystem.StartPowerBarBuild', { self: ptext(ctx.ecx) });
}));
hooks.push(attach('ClientCombatSystem.SetRequestedAttackHeight', RVA.SetRequestedAttackHeight,
  function(ctx) {
    emitEvent('ClientCombatSystem.SetRequestedAttackHeight', {
      self: ptext(ctx.ecx), height: stackU32(ctx, 0),
    });
  }));
hooks.push(attach('ClientCombatSystem.EndAttackRequest', RVA.EndAttackRequest, function(ctx) {
  const bits = stackU32(ctx, 1);
  emitEvent('ClientCombatSystem.EndAttackRequest', {
    self: ptext(ctx.ecx), height: stackU32(ctx, 0), bits, power: bitsToFloat(bits),
  });
}));
hooks.push(attach('ClientCombatSystem.ExecuteAttack', RVA.ExecuteAttack, function(ctx) {
  emitEvent('ClientCombatSystem.ExecuteAttack', {
    self: ptext(ctx.ecx), height: stackU32(ctx, 0), expectServerResponse: stackU32(ctx, 1),
  });
}));
hooks.push(attach('CM_Combat.AttackHeightChanged', RVA.NoticeAttackHeightChanged, function(ctx) {
  emitEvent('CM_Combat.AttackHeightChanged', { args: [0, 1, 2].map(index => stackU32(ctx, index)) });
}));
hooks.push(attach('CM_Combat.DesiredAttackPowerChanged', RVA.NoticeDesiredAttackPowerChanged,
  function(ctx) {
    const bits = stackU32(ctx, 0);
    emitEvent('CM_Combat.DesiredAttackPowerChanged', { bits, power: bitsToFloat(bits) });
  }));
hooks.push(attach('CM_Character.SetPowerbarLevel', RVA.NoticeSetPowerbarLevel, function(ctx) {
  const levelBits = stackU32(ctx, 1);
  emitEvent('CM_Character.SetPowerbarLevel', {
    mode: stackU32(ctx, 0), levelBits, level: bitsToFloat(levelBits),
  });
}));

send({ type: 'combat_bar_ready', hooks, snapshot: snapshot('initial') });

rpc.exports = {
  snapshot() { return snapshot('rpc'); },
};
