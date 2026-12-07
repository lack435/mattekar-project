// ui_events_probe.js -- P0 spike for ADR 0013 (Phase 7 semantic UI event mirror).
//
// PROVES (or refutes) that the client's typed game-event handlers are hookable
// upstream of combat-log string composition, i.e. that the bridge can publish
// { Source, Target, Magnitude, DamageType } instead of parsing rendered text.
//
// Passive hooks (Interceptor.attach, enter-only, prologue-checked -- candidates
// from re/chorizite/magic-combat.md, SECONDARY source, which is exactly what
// this spike live-verifies):
//   ClientCombatSystem::HandleAttackerNotificationEvent   0x16C160  thiscall
//     (this; PStringBase<char>* defenders_name, DAMAGE_TYPE dtype,
//      long double php, int hp, int critical, __int64 attack_conditions)
//   ClientCombatSystem::HandleDefenderNotificationEvent   0x16D670  thiscall
//     (this; PStringBase<char>* attackers_name, DAMAGE_TYPE dtype,
//      long double php, int hp, int part, int critical, __int64 conditions)
//   ClientCombatSystem::HandleEvasionAttackerNotificationEvent 0x16D4F0 thiscall
//   ClientCombatSystem::HandleEvasionDefenderNotificationEvent 0x16D370 thiscall
//   ClientCombatSystem::HandleVictimNotificationEvent     0x16D160  thiscall
//     (this; void* buff, uint size) -- raw message; capture a bounded hex head
//   ClientCombatSystem::HandlePlayerDeathEvent            0x16D070  thiscall
//   ClientCombatSystem::Handle_Combat__QueryHealthResponse 0x16B2A0 thiscall
//     (this; uint target, float health) -- the selected-target health push
//   ClientCombatSystem::RecvNotice_SelectionChanged       0x16CAD0  thiscall
//   gm*UI::RecvNotice_SelectionChanged (same-named dup)   0x0C7E60  thiscall
//     -- static analysis lists BOTH; this spike disambiguates which fires on a
//        world-object selection change (ADR 0013 open question)
//   CM_Examine::SendNotice_SetAppraiseInfo                0x2B05B0  UNKNOWN sig
//     -- appraisal-response candidate; capture args[0..3] + backtrace + guarded
//        derefs so the real signature can be worked out from live hits
//
// Driver exports (main-thread EndScene queue, same pattern/RVAs as attack.js /
// use.js -- those RVAs are already live-verified):
//   select(iid) / autoTarget() / setCombatMode(m) / attack(height, power) /
//   examine(iid)  -- examine calls ClientUISystem::ExamineObject 0x1657B0 on
//   the GetUISystem singleton (documented in re/offsets/object-selection-use.md
//   as NOT yet live-verified; this spike verifies it as a byproduct)
//
// Events stream out via send() (the loadcomplete_probe.js pattern); combat/UI
// events are low-rate so no ring buffer is needed.
'use strict';

const m = Process.getModuleByName('acclient.exe');
const MOD_BASE = m.base;
const MOD_END = m.base.add(m.size);

// Passive hook targets (RVAs; chorizite secondary source -- verify by firing).
const HOOKS = {
  AttackerNotify: 0x16C160,
  DefenderNotify: 0x16D670,
  EvasionAttackerNotify: 0x16D4F0,
  EvasionDefenderNotify: 0x16D370,
  VictimNotify: 0x16D160,
  PlayerDeath: 0x16D070,
  QueryHealthResponse: 0x16B2A0,
  SelChanged_Combat: 0x16CAD0,
  SelChanged_SpellUI: 0x0C7E60,
  SetAppraiseInfo: 0x2B05B0,
  // Ground truth that an attack actually LEFT for the server (live-verified
  // RVAs from attack.js) -- distinguishes "no swing sent" from "handler
  // RVA wrong" when the notification hooks stay silent.
  MeleeSendLeaf: 0x2AAB70,
  MissileSendLeaf: 0x2AACC0,
};

// Driver targets (live-verified RVAs from attack.js / use.js / selection docs).
const DRV = {
  GetCombatSystem: 0x16B210,      // cdecl: ClientCombatSystem*()
  SetCombatMode: 0x16CB80,        // thiscall(this, COMBAT_MODE, bool)
  SetRequestedAttackHeight: 0x16D640, // thiscall(this, ATTACK_HEIGHT)
  EndAttackRequest: 0x16CE30,     // thiscall(this, ATTACK_HEIGHT, float power)
  AutoTarget: 0x16C9D0,           // thiscall(this)
  GetDefaultCombatMode: 0x16C050, // thiscall(this, quiet) -> COMBAT_MODE for equipped weapon
  SetSelectedObject: 0x18D110,    // cdecl(iid, reselect)
  GetUISystem: 0x164D30,          // cdecl: ClientUISystem* (mov eax,[0x871354])
  ExamineObject: 0x1657B0,        // thiscall(this, uint iid) -> appraise request
};

const G_SELECTED = 0x471E54;      // selected-object iid global (live-verified)
const HEAD_CAP = 96;
const BT_DEPTH = 16;

function rvaOf(addr) {
  return addr.compare(MOD_BASE) >= 0 && addr.compare(MOD_END) < 0
    ? '0x' + addr.sub(MOD_BASE).toString(16)
    : addr.toString();
}

function hexBytes(ptr, n) {
  try {
    const b = new Uint8Array(ptr.readByteArray(n));
    return Array.from(b).map((x) => x.toString(16).padStart(2, '0')).join(' ');
  } catch (e) { return null; }
}

function backtrace(context) {
  let frames;
  try { frames = Thread.backtrace(context, Backtracer.ACCURATE); }
  catch (e) { return []; }
  const out = [];
  for (let i = 0; i < frames.length && i < BT_DEPTH; i++) out.push(rvaOf(frames[i]));
  return out;
}

function readSelected() {
  try { return MOD_BASE.add(G_SELECTED).readU32() >>> 0; } catch (e) { return 0; }
}

// PStringBase<char>* argument. LIVE-VERIFIED (2026-07-11, combat notifs): the
// arg is a smart pointer to a refcounted data block whose char buffer is INLINE
// at (*arg) + 0x14 (verified: reading there yields the mob name; a wrong offset
// yields control-char garbage). Header fields before it, from one capture
// (34 ae 7c 00|01 00 00 00|0f 00 00 00|11 00 00 00|ff ff ff ff|"Drudge..."):
//   +0 vtable, +4 refcount(1), +8 0x0F=capacity(strlen+1), +0xC 0x11 (unconfirmed),
//   +0x10 0xFFFFFFFF sentinel, +0x14 char buffer. Only +0x14 is relied on.
// The chars are NEVER inline at arg+0 (that dword is the data pointer).
const PSTR_BUF = 0x14;
function readPString(p) {
  const out = { name: null, hex: null, innerHex: null };
  if (!p || p.isNull()) return out;
  out.hex = hexBytes(p, 32);
  let inner = null;
  try { inner = p.readPointer(); } catch (e) {}
  if (inner && !inner.isNull()) {
    out.innerHex = hexBytes(inner, 32);
    // read-to-NUL (no length arg): a fixed length re-reads trailing non-UTF8
    // slop past the terminator and throws, hiding the real string.
    try { out.name = inner.add(PSTR_BUF).readUtf8String(); } catch (e) {}
  }
  return out;
}

// Reconstruct an 8-byte double from two 32-bit stack slots (lo, hi).
function readDouble(loArg, hiArg) {
  try {
    const buf = new ArrayBuffer(8);
    const u32 = new Uint32Array(buf);
    u32[0] = loArg.toUInt32() >>> 0;
    u32[1] = hiArg.toUInt32() >>> 0;
    return new Float64Array(buf)[0];
  } catch (e) { return null; }
}

function readFloatBits(arg) {
  try {
    const buf = new ArrayBuffer(4);
    new Uint32Array(buf)[0] = arg.toUInt32() >>> 0;
    return new Float32Array(buf)[0];
  } catch (e) { return null; }
}

function readI64(loArg, hiArg) {
  try {
    const lo = loArg.toUInt32() >>> 0;
    const hi = hiArg.toUInt32() >>> 0;
    return '0x' + hi.toString(16).padStart(8, '0') + lo.toString(16).padStart(8, '0');
  } catch (e) { return null; }
}

function prologue(rva) {
  const p = MOD_BASE.add(rva);
  const inMod = p.compare(MOD_BASE) >= 0 && p.compare(MOD_END) < 0;
  const hex = hexBytes(p, 8);
  const first = hex ? parseInt(hex.split(' ')[0], 16) : 0xFF;
  return { hex, ok: inMod && hex !== null && [0x00, 0xCC].indexOf(first) < 0 };
}

const g_prologues = {};
const g_installed = {};

function checked(name, rva) {
  const pro = prologue(rva);
  g_prologues[name] = pro;
  if (!pro.ok) {
    send({ type: 'install_skip', name, reason: 'bad prologue', hex: pro.hex });
    return null;
  }
  g_installed[name] = true;
  return MOD_BASE.add(rva);
}

// ---- passive hooks -------------------------------------------------------

// AttackerNotify: thiscall stack args
//   [0]=defenders_name [1]=dtype [2..3]=php(double) [4]=hp [5]=critical [6..7]=cond
(function hookAttacker() {
  const addr = checked('AttackerNotify', HOOKS.AttackerNotify);
  if (!addr) return;
  Interceptor.attach(addr, {
    onEnter(args) {
      send({
        type: 'attacker_notify', tid: this.threadId,
        name: readPString(args[0]),
        dtype: args[1].toUInt32() >>> 0,
        php: readDouble(args[2], args[3]),
        hp: args[4].toInt32(),
        critical: args[5].toUInt32() >>> 0,
        conditions: readI64(args[6], args[7]),
        selected: readSelected(),
        bt: backtrace(this.context),
      });
    },
  });
})();

// DefenderNotify: [0]=attackers_name [1]=dtype [2..3]=php [4]=hp [5]=part
//   [6]=critical [7..8]=cond
(function hookDefender() {
  const addr = checked('DefenderNotify', HOOKS.DefenderNotify);
  if (!addr) return;
  Interceptor.attach(addr, {
    onEnter(args) {
      send({
        type: 'defender_notify', tid: this.threadId,
        name: readPString(args[0]),
        dtype: args[1].toUInt32() >>> 0,
        php: readDouble(args[2], args[3]),
        hp: args[4].toInt32(),
        part: args[5].toInt32(),
        critical: args[6].toUInt32() >>> 0,
        conditions: readI64(args[7], args[8]),
        selected: readSelected(),
        bt: backtrace(this.context),
      });
    },
  });
})();

function hookNameOnly(key, evType) {
  const addr = checked(key, HOOKS[key]);
  if (!addr) return;
  Interceptor.attach(addr, {
    onEnter(args) {
      send({ type: evType, tid: this.threadId, name: readPString(args[0]),
             selected: readSelected(), bt: backtrace(this.context) });
    },
  });
}
hookNameOnly('EvasionAttackerNotify', 'evasion_attacker');
hookNameOnly('EvasionDefenderNotify', 'evasion_defender');

function hookBuffSize(key, evType) {
  const addr = checked(key, HOOKS[key]);
  if (!addr) return;
  Interceptor.attach(addr, {
    onEnter(args) {
      const buff = args[0];
      const size = args[1].toUInt32() >>> 0;
      send({ type: evType, tid: this.threadId, size,
             head: buff.isNull() ? null : hexBytes(buff, Math.min(size, HEAD_CAP)),
             selected: readSelected(), bt: backtrace(this.context) });
    },
  });
}
hookBuffSize('VictimNotify', 'victim_notify');
hookBuffSize('PlayerDeath', 'player_death');

// Attack send-leaves: (target, height, power) -- witness the outbound swing.
function hookAttackSend(key, evType) {
  const addr = checked(key, HOOKS[key]);
  if (!addr) return;
  Interceptor.attach(addr, {
    onEnter(args) {
      send({ type: evType, tid: this.threadId,
             target: args[0].toUInt32() >>> 0,
             height: args[1].toUInt32() >>> 0,
             power: readFloatBits(args[2]),
             selected: readSelected(), bt: backtrace(this.context) });
    },
  });
}
hookAttackSend('MeleeSendLeaf', 'attack_sent_melee');
hookAttackSend('MissileSendLeaf', 'attack_sent_missile');

// QueryHealthResponse: thiscall(this; uint target, float health)
(function hookHealth() {
  const addr = checked('QueryHealthResponse', HOOKS.QueryHealthResponse);
  if (!addr) return;
  Interceptor.attach(addr, {
    onEnter(args) {
      send({ type: 'query_health', tid: this.threadId,
             target: args[0].toUInt32() >>> 0,
             health: readFloatBits(args[1]),
             selected: readSelected(), bt: backtrace(this.context) });
    },
  });
})();

// Both same-named RecvNotice_SelectionChanged candidates: log selected global
// on enter (post-write value -- SetSelectedObject runs before the notice).
function hookSelChanged(key, which) {
  const addr = checked(key, HOOKS[key]);
  if (!addr) return;
  Interceptor.attach(addr, {
    onEnter() {
      send({ type: 'selection_changed', which, tid: this.threadId,
             selected: readSelected(), bt: backtrace(this.context) });
    },
  });
}
hookSelChanged('SelChanged_Combat', 'combat_0x16CAD0');
hookSelChanged('SelChanged_SpellUI', 'spellui_0xC7E60');

// SetAppraiseInfo: signature UNKNOWN. Capture the first 4 stack slots raw plus
// guarded interpretations (u32, and a hex head if it looks like a pointer into
// readable memory) so the live hit reveals the shape.
(function hookAppraise() {
  const addr = checked('SetAppraiseInfo', HOOKS.SetAppraiseInfo);
  if (!addr) return;
  Interceptor.attach(addr, {
    onEnter(args) {
      const slots = [];
      for (let i = 0; i < 4; i++) {
        const a = args[i];
        const slot = { u32: null, head: null };
        try { slot.u32 = a.toUInt32() >>> 0; } catch (e) {}
        try {
          if (slot.u32 !== null && slot.u32 > 0x10000) slot.head = hexBytes(a, 16);
        } catch (e) {}
        slots.push(slot);
      }
      send({ type: 'appraise_info', tid: this.threadId,
             ecx: this.context.ecx ? rvaOf(this.context.ecx) : null,
             slots, selected: readSelected(), bt: backtrace(this.context) });
    },
  });
})();

// ---- driver (main-thread EndScene queue; attack.js / use.js pattern) ------

const fGetCombatSystem = new NativeFunction(MOD_BASE.add(DRV.GetCombatSystem), 'pointer', [], 'mscdecl');
const fSetCombatMode = new NativeFunction(MOD_BASE.add(DRV.SetCombatMode), 'void', ['pointer', 'int', 'int'], 'thiscall');
const fSetHeight = new NativeFunction(MOD_BASE.add(DRV.SetRequestedAttackHeight), 'void', ['pointer', 'int'], 'thiscall');
const fEndAttack = new NativeFunction(MOD_BASE.add(DRV.EndAttackRequest), 'void', ['pointer', 'int', 'float'], 'thiscall');
const fAutoTarget = new NativeFunction(MOD_BASE.add(DRV.AutoTarget), 'void', ['pointer'], 'thiscall');
const fDefaultMode = new NativeFunction(MOD_BASE.add(DRV.GetDefaultCombatMode), 'int', ['pointer', 'int'], 'thiscall');
const fSetSelected = new NativeFunction(MOD_BASE.add(DRV.SetSelectedObject), 'void', ['uint32', 'int'], 'mscdecl');
const fGetUISystem = new NativeFunction(MOD_BASE.add(DRV.GetUISystem), 'pointer', [], 'mscdecl');
const fExamineObject = new NativeFunction(MOD_BASE.add(DRV.ExamineObject), 'void', ['pointer', 'uint32'], 'thiscall');

// EndScene resolution -- the shared, Decal-safe resolver. Never hardcode a d3d9.dll RVA;
// see _endscene.js for the rule, the ADR 0008 B0(a) Decal guard this file never had, and
// the incident that taught us both. (This file used to hardcode 0x666d0; that RVA drifted
// mid-function, so the queue below was never drained and every driver export hung.)
//
// If a loader does not substitute this marker it stays a comment, resolveEndScene is
// undefined, and the try/catch below records the ReferenceError as g_pumpError: no pump,
// honest error, live client.
// #include _endscene.js

const g_pending = [];
// null once the pump is live; otherwise why we refused to install it.
let g_pumpError = 'EndScene not resolved';
try {
  // Resolves (with the retry CreateDevice needs over RDP) and sanity-checks, or throws.
  const es = resolveEndScene();
  Interceptor.attach(es, { onEnter() { while (g_pending.length) { const j = g_pending.shift();
    try { j(); } catch (e) { send({ type: 'callerr', msg: '' + e }); } } } });
  g_pumpError = null;
  send({ type: 'pump', ok: true, endScene: es.toString(), rva: endSceneRva(es) });
} catch (e) {
  // No fallback RVA on purpose: a guessed address is what broke this in the first place.
  // The passive hooks above are unaffected; only the driver exports need the pump.
  g_pumpError = String(e && e.message ? e.message : e);
  send({ type: 'pump', ok: false, error: g_pumpError });
}
function onMain(fn) {
  return new Promise((res, rej) => {
    // Without a pump nothing drains this queue, so the caller would block until its
    // watchdog fired and then be told the client "is not rendering" -- a misdiagnosis.
    if (g_pumpError !== null) { rej(new Error('no main-thread pump: ' + g_pumpError)); return; }
    g_pending.push(() => res(fn()));
  });
}

rpc.exports = {
  prologues() { return g_prologues; },
  meta() {
    return { base: MOD_BASE.toString(), size: m.size, hooks: HOOKS, drv: DRV,
             installed: g_installed };
  },
  selected() { return readSelected(); },
  select(iid) {
    return onMain(() => { fSetSelected(iid >>> 0, 0); return readSelected(); });
  },
  autoTarget() {
    return onMain(() => { fAutoTarget(fGetCombatSystem()); return readSelected(); });
  },
  setCombatMode(mode) {
    return onMain(() => { fSetCombatMode(fGetCombatSystem(), mode | 0, 1); return true; });
  },
  // COMBAT_MODE the equipped weapon implies (2=MELEE 4=MISSILE 8=MAGIC 1=NONCOMBAT);
  // quiet=1 suppresses the "you have no weapon" client message.
  defaultMode() {
    return onMain(() => fDefaultMode(fGetCombatSystem(), 1) | 0);
  },
  // Arm + release in one main-thread trip: SetRequestedAttackHeight starts the
  // request; EndAttackRequest(height, power) releases (power 0..1 explicit,
  // <0 = charged bar / simple-mode auto-fire; see attack.js).
  attack(height, power) {
    return onMain(() => {
      const cs = fGetCombatSystem();
      fSetHeight(cs, height | 0);
      fEndAttack(cs, height | 0, Math.fround(power));
      return true;
    });
  },
  examine(iid) {
    return onMain(() => {
      const ui = fGetUISystem();
      if (ui.isNull()) return 'no-uisystem';
      fExamineObject(ui, iid >>> 0);
      return true;
    });
  },
};

send({ type: 'ready', installed: g_installed, base: MOD_BASE.toString(),
       selected: readSelected() });
