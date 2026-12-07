// vitals.js -- PROBE: read the local player's vitals (health/stamina/mana, current+max)
// by DIRECT memory walk, and cross-check against the client's own quality getter.
//
// Pointer chain (all offsets confirmed by static disassembly of acclient.exe --
// see re/offsets/player-vitals.md):
//   player_object global 0x00844D68  CPhysicsObj**
//   CPhysicsObj + 300           -> ACCWeenieObject*        (P_WEENIE, object_walk.cpp)
//   ACCWeenieObject + 8         =  LongHashData id (== player iid; validation anchor)
//   ACCWeenieObject + 0x14C     -> m_pQualities (CACQualities*)   [read at CanJump 0x18D23C]
//   CACQualities   + 0x60       -> _attribCache (AttributeCache*) [read at InqAttribute 0x192703]
//   AttributeCache + 0x1C/0x20/0x24 -> _health/_stamina/_mana (SecondaryAttribute*)
//   AttributeCache + 0x08/0x18      -> _endurance/_self (Attribute*, the vital's primary)
//   Attribute          + 4/8/0xC    =  _level_from_cp/_init_level/_cp_spent
//   SecondaryAttribute + 0x10       =  _current_level  (the live current vital)
//
// The buffed maximum is computed by the client, so we ALSO call the client's own
// getter CACQualities::InqAttribute2nd(stype, uint* out, int raw) (RVA 0x192D20,
// thiscall, ret 0xC) for stypes 1..6 to learn which stype yields current vs max.
// Pure reads + one pure Inq getter -- safe to run live.
'use strict';
const m = Process.getModuleByName('acclient.exe');
const PLAYER_PP = m.base.add(0x444D68);
const CPLAYERSYS = m.base.add(0x47119C);
const P_WEENIE = 300;
const W_ID = 8;
const W_QUALITIES = 0x14C;
const Q_ATTRIBCACHE = 0x60;
const AC_HEALTH = 0x1C, AC_STAMINA = 0x20, AC_MANA = 0x24;
const AC_ENDURANCE = 0x08, AC_SELF = 0x18;
const A_LEVEL_FROM_CP = 4, A_INIT_LEVEL = 8, A_CP_SPENT = 0xC;
const SEC_CURRENT = 0x10;

// STypeAttribute2nd values (retail): odd = Max*, even = current.
const STYPE = {
  MaxHealth: 1, Health: 2, MaxStamina: 3, Stamina: 4, MaxMana: 5, Mana: 6,
};

const InqAttribute2nd = new NativeFunction(
  m.base.add(0x192D20), 'int', ['pointer', 'uint32', 'pointer', 'int32'],
  { abi: 'thiscall' });

function rp(ptr) { try { const p = ptr.readPointer(); return p.isNull() ? null : p; } catch (e) { return null; } }
function u32(ptr, off) { try { return ptr.add(off).readU32(); } catch (e) { return null; } }

function localPlayerId() {
  // CPlayerSystem @ 0x47119c is either the instance base or a pointer to it; try both,
  // accept a 0x5xxxxxxx GUID (all-players range) -- matches object_walk ReadLocalPlayerId.
  try {
    const a = CPLAYERSYS.add(488).readU32();
    if (a >= 0x50000000 && a < 0x60000000) return a;
  } catch (e) { /* fall through */ }
  const p = rp(CPLAYERSYS);
  if (p) { try { const b = p.add(488).readU32(); if (b >= 0x50000000 && b < 0x60000000) return b; } catch (e) { /* */ } }
  return 0;
}

// Resolve the qualities object; returns null pre-world / mid-load.
function qualities() {
  const phys = rp(PLAYER_PP);
  if (!phys) return null;
  const weenie = rp(phys.add(P_WEENIE));
  if (!weenie) return null;
  const q = rp(weenie.add(W_QUALITIES));
  return { weenie: weenie, q: q };
}

function attr(ptr) {
  if (!ptr) return null;
  return {
    level_from_cp: u32(ptr, A_LEVEL_FROM_CP),
    init_level: u32(ptr, A_INIT_LEVEL),
    cp_spent: u32(ptr, A_CP_SPENT),
  };
}
function secattr(ptr) {
  if (!ptr) return null;
  const a = attr(ptr);
  a.current_level = u32(ptr, SEC_CURRENT);
  return a;
}

// Call the client getter for a stype into a scratch dword.
const scratch = Memory.alloc(4);
function inq(q, stype) {
  if (!q) return null;
  try {
    scratch.writeU32(0xFFFFFFFF);
    const ok = InqAttribute2nd(q, stype, scratch, 0);
    return { ok: ok, value: scratch.readU32() };
  } catch (e) { return { ok: -1, value: null, err: '' + e }; }
}

// One full snapshot: raw fields + getter cross-check for all three vitals.
function snapshot() {
  const qq = qualities();
  const out = { in_world: false, player_id: localPlayerId() };
  if (!qq || !qq.q) { out.reason = qq ? 'no qualities (pre-world/char-select)' : 'no player object'; return out; }
  const q = qq.q;
  out.in_world = true;
  out.weenie_id = u32(qq.weenie, W_ID);
  const cache = rp(q.add(Q_ATTRIBCACHE));
  if (!cache) { out.reason = 'no attribCache'; return out; }
  out.attrib_cache = cache.toString();

  const endurance = attr(rp(cache.add(AC_ENDURANCE)));
  const self = attr(rp(cache.add(AC_SELF)));
  out.primaries = { endurance: endurance, self: self };

  const vitals = [
    ['health', AC_HEALTH, endurance, STYPE.MaxHealth, STYPE.Health],
    ['stamina', AC_STAMINA, endurance, STYPE.MaxStamina, STYPE.Stamina],
    ['mana', AC_MANA, self, STYPE.MaxMana, STYPE.Mana],
  ];
  out.vitals = {};
  for (const [name, off, prim, maxS, curS] of vitals) {
    const sec = secattr(rp(cache.add(off)));
    const sec_base = sec ? (sec.init_level + sec.level_from_cp) : null;
    const prim_val = prim ? (prim.init_level + prim.level_from_cp) : null;
    // Unbuffed field-derived max candidate: floor(primary/2) + secondary base.
    const derived_max = (prim_val !== null && sec_base !== null)
      ? Math.floor(prim_val / 2) + sec_base : null;
    out.vitals[name] = {
      field_current_level: sec ? sec.current_level : null,
      sec_base: sec_base,
      primary_value: prim_val,
      derived_max_unbuffed: derived_max,
      getter_max_stype: inq(q, maxS),   // stype 1/3/5
      getter_cur_stype: inq(q, curS),   // stype 2/4/6
    };
  }
  return out;
}

rpc.exports = {
  read: function () { return snapshot(); },
  // Poll for `ms`, emitting a snapshot whenever a current_level changes (drive
  // damage/heal or drain/recovery during the window). Returns the distinct series.
  sample: function (ms, interval) {
    const series = [];
    let last = '';
    const t0 = Date.now();
    return new Promise((resolve) => {
      const timer = setInterval(function () {
        const s = snapshot();
        const key = s.in_world && s.vitals
          ? ['health', 'stamina', 'mana'].map((n) => s.vitals[n].field_current_level
              + '/' + (s.vitals[n].getter_max_stype && s.vitals[n].getter_max_stype.value)).join(',')
          : (s.reason || 'na');
        if (key !== last) { series.push({ t_ms: Date.now() - t0, snap: s }); last = key; }
        if (Date.now() - t0 >= ms) { clearInterval(timer); resolve(series); }
      }, interval || 100);
    });
  },
};
