// cast.js -- PoC: make the local player cast a spell by calling the client's own
// magic routines.
//
// AC magic casting from the UI walks: input action -> ClientCombatSystem::HandleMagicAction
// -> CM_Magic_SendNotice_CastCurrentSpell -> [UI resolves the SELECTED spell] ->
// ClientMagicSystem::CastSpell(spell_id) -> ClientMagicSystem::FreeHandsAndCastSpell
// -> CM_Magic_Event_Cast{Targeted,Untargeted}Spell.
//
// The SendNotice_* layer only exists to resolve WHICH spell the spellbook UI has
// highlighted, so a programmatic caster skips it and enters at CastSpell with an
// explicit spell id -- no UI state, no spell selection, no quickslot. CastSpell is
// the client's own resolution point and is the path we default to, because it does
// three things the raw leaves do not (verified statically, 0x568DE0):
//
//   1. looks the spell up in the spell table -- an unknown id returns silently
//   2. checks spell components against the ComponentTracker when they're required
//   3. resolves the TARGET:
//        - CSpellBase._bitfield & 8  (self-targeted)  -> target = local player iid
//        - InqTargetType() == 0      (untargeted)     -> CastUntargetedSpell(spell)
//        - otherwise                 (targeted)       -> requires a selected object,
//          runs ObjectCompatibleWithSpell, then CastTargetedSpell(target, spell)
//
// That target resolution is why a self-buff must NOT be sent as an untargeted cast:
// the client sends it as CastTargetedSpell(playerIid, spell). We keep the raw leaves
// exposed (cast_targeted/cast_untargeted) so the prototype can drive them directly,
// but `cast_spell` is what the UI actually does.
//
// STANCE: the CLIENT does not require SetCombatMode(MAGIC) -- the MagicSystem code never reads
// the combat mode, and CastSpell happily emits a 0x4A from peace stance. The SERVER does:
// a cast from a non-magic stance is silently refused server-side, which looks exactly
// like a working cast from the client's point of view. So set_mode(MAGIC) is required in
// practice, and the harness polls ClientCombatSystem.combatMode (+0x1C) to confirm the
// transition rather than sleeping and hoping. "CAST FIRED" means the cast LEFT the
// client; it does not mean the server accepted it.
//
// Ground truth: we hook Proto_UI_SendToWeenie and DECODE the order, so a real cast
// message leaving for the server is observable regardless of how it was triggered,
// and is distinguishable from the movement/other orders that also flow through here.
//
// ---------------------------------------------------------------------------
// Addresses (acclient.exe base 0x400000; prologue-verified at run time). Every one
// cross-checked by static analysis of acclient.exe; the RVA column of
// re/chorizite/magic-combat.md agrees.
//
//   ClientMagicSystem::CastSpell         0x00568DE0  void(spell_id, bool)   __cdecl (static)
//   ClientMagicSystem::ObjectCompatibleWithSpell
//                                        0x005689D0  bool(target_iid, spell_id, quiet, msg) __cdecl
//   ClientMagicSystem::FreeHandsAndCastSpell
//                                        0x00567C90  void(this, spell_id, target_iid) __thiscall
//   CM_Magic_Event_CastTargetedSpell     0x006A3E60  bool(target_iid, spell_id)  __cdecl
//   CM_Magic_Event_CastUntargetedSpell   0x006A3F70  bool(spell_id)             __cdecl
//   Proto_UI_SendToWeenie                0x005473D0  bool(blob, len)            __cdecl
//   ClientCombatSystem::GetCombatSystem  0x0056B210  ClientCombatSystem* ()     __cdecl
//   ClientCombatSystem::SetCombatMode    0x0056CB80  void(this, COMBAT_MODE, bool) __thiscall
//   ACCWeenieObject::SetSelectedObject   0x0058D110  void(iid, force)           __cdecl (static)
//   GetWeenieObject (static)             0x005583F0  ACCWeenieObject*(iid)      __cdecl
//
// NOTE on the two "static" cdecl entries: Ghidra types SetSelectedObject / CastSpell /
// ObjectCompatibleWithSpell with a leading `void *self`. That receiver is INVENTED --
// the entry code proves there is no ECX `this` (entry stack +4 is the
// first real argument, and the body ignores `self`). They are plain cdecl. Same
// convention as GetWeenieObject, already used this way by attack.js.
//
// Globals (DATA, not code -- never prologue-checked):
//   ClientMagicSystem*  0x0087144C   singleton; CastSpell no-ops when null
//   selected object id  0x00871E54   what CastSpell reads to resolve a targeted spell
//   SmartBox*           0x0083DA58   +0xF4 = local player iid (the client's own path)
//   CPlayerSystem       0x0087119C   +488 = player iid (fallback)
//   EndScene  d3d9.dll, resolved AT RUN TIME -- per-frame, MAIN THREAD; queued calls run
//             here. Never hardcode its RVA: it is a system dll and Windows Update moves
//             it (see the note by the hook). Resolution mirrors present_hook.cpp: device
//             -free via `Inject.dll!EndSceneO` when Decal is loaded (creating a throwaway
//             device would blank its overlay -- ADR 0008 B0(a)), else throwaway HAL
//             device -> vtbl[42].
//
// GOTCHA (cost hours; live-verified): drain the main-thread queue from
// Interceptor.replaceFast, NOT Interceptor.attach. Frida does not re-enter Interceptor
// hooks for calls issued from inside another hook on the same thread. With an `attach`
// on EndScene, every hook in this file went silent for the calls WE make -- CastSpell
// ran, the client reacted on screen, and the harness reported "no cast observed".
//
// Spellbook walk (offsets from the PDB's struct definitions):
//   ACCWeenieObject +0x14C -> PlayerDesc* (== CACQualities)
//   CACQualities    +0x6C  -> CSpellBook*      (SerializeUsingPackDBObj 56 + CBaseQualities 40
//                                               + _attribCache/_skillStatsTable/_body)
//   CSpellBook      +0x0C  -> _buckets, +0x10 -> _table_size   (PackObj 4 + PackObj 4 + int 4)
//   node: _key @0, _next @0x0C  (PackableHashData: key 4 + SpellBookPage 8 + next)
//
// Spell-table walk (names + the self-target bit), all read-only:
//   ClientMagicSystem +0x10 -> CSpellTable*
//   CSpellTable       +0x40 -> _buckets, +0x44 -> _table_size
//   node (160 bytes): _key @0, CSpellBase _data @0x08 (by value), _next @0x98
//   CSpellBase: _name @+0x04, _bitfield @+0x18 (bit 3 = self-targeted)
//   _name -> PSRefBuffer_char*: m_len @+0x08, chars @+0x14, stored NIBBLE-SWAPPED.
//
// The spellbook only stores ids; the names live here. Live-verified ids for the test
// character: 0x0005 Heal Other I, 0x0006 Heal Self I, 0x001C Frost Bolt I.
'use strict';
const m = Process.getModuleByName('acclient.exe');

// Code addresses -- these get a prologue sanity check before we call anything.
const FUNCS = {
  CastSpell: 0x168DE0,
  ObjectCompatible: 0x1689D0,
  ComponentsRequired: 0x168930,
  InqSpellBase: 0x167E50,
  FreeHandsAndCast: 0x167C90,
  CastTargeted: 0x2A3E60,
  CastUntargeted: 0x2A3F70,
  SendToWeenie: 0x1473D0,
  DisplayStringInfo: 0x293500,
  GetCombatSystem: 0x16B210,
  SetCombatMode: 0x16CB80,
  SetSelectedObject: 0x18D110,
  GetWeenieObject: 0x1583F0,
};
// Data addresses -- a pointer global legitimately starts with a 00 byte, so running
// these through looks_like_code() would abort the harness on a perfectly good address.
const GLOBALS = {
  MagicSystem: 0x47144C,
  SelectedObjectId: 0x471E54,
  SmartBox: 0x43DA58,
  PlayerSystem: 0x47119C,
};

// ClientMagicSystem: ClientSystem(8) + Turbine_RefCount(8) then the tables.
const MS_SPELLTABLE = 0x10;
const MS_COMPONENTTABLE = 0x14;
const MS_SELECTEDSPELL = 0x18;

// CSpellTable: SerializeUsingPackDBObj(56) then _spellBaseHash (PackObj 4 + int 4 + ...).
// Its nodes embed the CSpellBase BY VALUE, so spell names are reachable with pure memory
// reads -- no ctor, no InqSpellBase, nothing that can deadlock a frame. Calling into the
// client to build a CSpellBase instead (ctor + InqSpellBase + dtor) FROZE the render
// thread live: it never returned from EndScene and spun at 100% CPU. Do not reintroduce it.
const ST_BUCKETS = 0x40;      // CSpellTable -> _spellBaseHash._buckets
const ST_TABLESIZE = 0x44;    // CSpellTable -> _spellBaseHash._table_size
// PackableHashData<ulong, CSpellBase> (160): _key@0, pad@4, _data@8, _next@0x98.
const STNODE_DATA = 0x08;
const STNODE_NEXT = 0x98;

// CSpellBase (144 bytes): PackObj(4), _name, _desc, _school, _iconID, _category, _bitfield.
// _name is an AC1Legacy_PStringBase_char -- a PSRefBuffer_char* whose chars live at +0x14
// (ReferenceCountTemplate 8 + m_len/m_size/m_hash 12).
const SB_NAME = 0x04;
const SB_BITFIELD = 0x18;
const REFBUF_LEN = 0x08;
const REFBUF_DATA = 0x14;
// CastSpell takes the self-cast branch on this bit: target becomes the local player.
const SPELLBIT_SELF_TARGETED = 8;

// ClientCombatSystem.combatMode -- confirmed by SetCombatMode's own prologue
// (`8b f1 8b 46 1c` = mov esi,ecx; mov eax,[esi+0x1C]). pendingCombatMode follows it.
// COMBAT_MODE: NONCOMBAT=1, MELEE=2, MISSILE=4, MAGIC=8.
const CS_COMBATMODE = 0x1C;
const CS_PENDINGMODE = 0x20;

const SMARTBOX_PLAYERID = 0xF4;
const PLAYERSYS_PLAYERID = 488;
const WEENIE_QUALITIES = 0x14C;  // ACCWeenieObject.m_pQualities
const QUAL_SPELLBOOK = 0x6C;     // CACQualities._spell_book
const SB_BUCKETS = 0x0C;         // CSpellBook -> table _buckets
const SB_TABLESIZE = 0x10;       // CSpellBook -> table _table_size
const NODE_NEXT = 0x0C;          // PackableHashData._next

// Weenie order wire format, straight out of OrderHdr_Pack (0x6B4010): it writes the
// magic at +0 and the UI counter stamp at +4, then returns 8. Both cast events pack
// their opcode immediately after that header.
const ORDER_MAGIC = 0xF7B1;
const ORDER_HDR_LEN = 8;
const OP_CAST_UNTARGETED = 0x48;  // +12 spell                  (len 16)
const OP_CAST_TARGETED = 0x4A;    // +12 target, +16 spell      (len 20)

const fCastSpell      = new NativeFunction(m.base.add(FUNCS.CastSpell), 'void', ['uint32', 'int'], 'mscdecl');
const fComponentsReq  = new NativeFunction(m.base.add(FUNCS.ComponentsRequired), 'bool', ['pointer'], 'thiscall');
const fObjectCompat   = new NativeFunction(m.base.add(FUNCS.ObjectCompatible), 'bool', ['uint32', 'uint32', 'int', 'int'], 'mscdecl');
const fCastTargeted   = new NativeFunction(m.base.add(FUNCS.CastTargeted), 'bool', ['uint32', 'uint32'], 'mscdecl');
const fCastUntargeted = new NativeFunction(m.base.add(FUNCS.CastUntargeted), 'bool', ['uint32'], 'mscdecl');
const fGetCombatSystem = new NativeFunction(m.base.add(FUNCS.GetCombatSystem), 'pointer', [], 'mscdecl');
const fSetCombatMode  = new NativeFunction(m.base.add(FUNCS.SetCombatMode), 'void', ['pointer', 'int', 'int'], 'thiscall');
const fSetSelected    = new NativeFunction(m.base.add(FUNCS.SetSelectedObject), 'void', ['uint32', 'int'], 'mscdecl');
const fGetWeenie      = new NativeFunction(m.base.add(FUNCS.GetWeenieObject), 'pointer', ['uint32'], 'mscdecl');

// #531: SetCombatMode is NOT safe to drive via a frida NativeFunction. Its path raises a
// benign first-chance exception (defensive __try reads in the sound/cursor path) that the
// client handles internally when called natively, but frida's exceptor -- armed during a
// frida NativeFunction call -- intercepts it as a fatal "system error" and aborts the call.
// (The doubled-drainPending stack this surfaces as is a frida artifact; there is no real
// re-entrancy.) So route set_mode through the bridge: post a request via the exported
// AcBridge_RequestSetCombatMode, and the bridge runs SetCombatMode NATIVELY on its render
// tick (AcBridge_SetCombatModeTick, no exceptor) -- exactly how ac.Combat.Toggle works.
// Resolved FRESH per call (never cached): rebuild_bridge ejects+reinjects acbridge.dll while
// the client keeps running, so a pointer cached at load would dangle into the old (unmapped)
// DLL -- and a null cached before the bridge injected would pin the fallback forever. Cheap
// enough for a user-driven action. Returns the request NativeFunction, or null ONLY when the
// bridge module or its export is genuinely ABSENT (the sole legitimate reason to use the
// #531-unsafe direct fallback). Any OTHER error propagates -- we must not silently drop to the
// direct frida call and reintroduce #531. extern "C" cdecl; returns the posted seq (unused
// here -- completion is confirmed by reading the client's own combat mode below).
// Classify the bridge's native set-combat-mode availability:
//   {kind:'ready', req, cancel} -- the DoFrameSleep hook is installed+enabled; use the native path.
//   {kind:'no-bridge'}          -- acbridge.dll is not loaded at all (legacy/standalone RE use);
//                                  the direct frida path is the only option (carries the #531 risk,
//                                  but there is no native tick to drive here).
//   {kind:'not-ready'}          -- bridge loaded but its hook is missing/disabled (too-old build,
//                                  prologue drift, or install failure). MUST NOT fall back to the
//                                  direct frida path -- that reintroduces #531; fail clearly instead.
function resolveBridgeCombat() {
  const bridge = Process.findModuleByName('acbridge.dll');
  if (bridge === null) return { kind: 'no-bridge' };
  const reqExp = bridge.findExportByName('AcBridge_RequestSetCombatMode');
  const readyExp = bridge.findExportByName('AcBridge_SetCombatModeReady');
  const cancelExp = bridge.findExportByName('AcBridge_CancelSetCombatMode');
  if (reqExp === null || readyExp === null || cancelExp === null) return { kind: 'not-ready' };
  if ((new NativeFunction(readyExp, 'int', [])() >>> 0) === 0) return { kind: 'not-ready' };
  return { kind: 'ready', req: new NativeFunction(reqExp, 'uint', ['int']),
           cancel: new NativeFunction(cancelExp, 'void', ['uint']) };
}

// main-thread call queue, drained inside EndScene (game functions must run there)
const g_pending = [];
function onMainThread(fn) {
  return new Promise((resolve, reject) => {
    // No pump means nothing will ever drain this queue, so the caller would block until
    // its watchdog fired and then be told the client "is not rendering" -- a lie that
    // sent us hunting the wrong fault. Reject immediately with the real reason.
    if (g_pumpError !== null) {
      reject(new Error('no main-thread pump: ' + g_pumpError));
      return;
    }
    g_pending.push(() => {
      // Reject with a real Error: rejecting with a bare string surfaces on the Python
      // side as an empty `RPCException: None`, which hides the actual fault.
      try { resolve(fn()); } catch (e) { reject(new Error(e && e.stack ? e.stack : String(e))); }
    });
  });
}

// We must drain the queue on the main thread, but NOT from inside an Interceptor
// callback: Frida does not re-enter Interceptor hooks for calls made from within
// another hook on the same thread. Draining from an `attach` on EndScene therefore
// made every hook below blind to the very calls we issue -- CastSpell would run, the
// client would react, and our "ground truth" would report nothing at all.
//
// Interceptor.replaceFast gives us the original function pointer and runs our
// replacement as ordinary code, so nested hooks fire normally.
//
// EndScene is a COM vtable method: HRESULT __stdcall EndScene(IDirect3DDevice9 *this).
//
// NEVER hardcode a d3d9.dll RVA here -- resolve it at run time. That rule, the Decal
// guard that comes with it (ADR 0008 B0(a)), and the incident that taught us both now
// live in ONE place: _endscene.js, which the line below pulls in. It defines
// resolveEndScene(), getEndSceneAddr(), endSceneLooksSane() and endSceneRva().
//
// The bridge (present_hook.cpp GetEndSceneAddr) never had the stale-RVA bug because it
// resolves from a throwaway HAL device's vtbl[42]; _endscene.js mirrors it.
//
// If a loader does not substitute this marker, the line stays a comment, resolveEndScene
// is undefined, and the try/catch below records the ReferenceError as g_pumpError -- no
// hook installed, main-thread exports reject with a reason, client alive. Never "fix"
// that by patching a guessed address: that is what killed acclient.
// #include _endscene.js

function drainPending() {
  while (g_pending.length) {
    const job = g_pending.shift();
    try { job(); } catch (e) { send({ type: 'js_err', err: String(e) }); }
  }
}

// fOrigEndScene MUST be forward-declared with `let`, not a const below the hook:
// replaceFast installs the replacement the instant it returns, and the render thread
// calls EndScene ~60x/s on its own thread. Any frame that fires in the window before
// the next line runs would hit a temporal-dead-zone ReferenceError inside the callback
// -- an unhandled throw on the render thread, exactly what we must not do. Until it is
// wired up, return D3D_OK (0) so a racing frame is a no-op present, not a crash.
let fOrigEndScene = null;
// Held in a module-level const so the callback's lifetime is explicit and survives any
// future re-hook refactor (Interceptor also retains it internally today).
//
// RE-ENTRANCY GUARD. A game function we run from inside drainPending can itself drive a
// NESTED present on this same render thread, re-entering this callback. SetCombatMode
// entering the magic stance is the one that bit us (issue #453, ADR 0024 C1c-1): with a
// caster wielded and a stationary spell cursor, the stance change can present mid-call.
// Two hooks sit on the real d3d9!EndScene -- our replaceFast trampoline (outermost) and
// the injected bridge's MinHook present hook -- so a nested present re-runs the bridge's
// whole per-frame tick (world publish, and legacy-input dispatch that calls back into
// the client via AcBridge_LegacyInputTick -> ProcessEvent / PublishCursorModeTransition)
// against a client only half-way through the stance change. That re-entrant call into
// transient client state faults, surfacing to the caller as a frida "system error" with
// a DOUBLED drainPending in the stack. It is intermittent: it needs the client to
// present mid-transition AND the bridge's ~100 Hz publish throttle to open in the same
// window, which is why the same stimulus usually succeeds.
//
// Guarding only the nested DRAIN did not help (tried and reverted): the fault is in the
// nested pass-through, not the drain. So on re-entry we do the only safe thing -- return
// D3D_OK for the nested present WITHOUT draining and WITHOUT passing it down the hook
// chain, so the bridge's tick never runs re-entrantly. The OUTER call still drains the
// queue and presents the frame; nothing queued is lost, the nested sub-present is simply
// dropped. The `finally` is load-bearing: if the outer fOrigEndScene ever throws, it
// still clears the flag (and lets the throw propagate as before), so one bad present
// can never latch the guard and wedge the pump into a no-op every frame. Only the one
// render thread ever calls EndScene (present_hook.cpp relies on the same single-writer
// fact), so a plain boolean needs no synchronization.
let g_inEndScene = false;
const endSceneCb = new NativeCallback(function (device) {
  if (g_inEndScene) return 0;  // nested present on the render thread: no-op (see above)
  g_inEndScene = true;
  try {
    drainPending();
    return fOrigEndScene ? fOrigEndScene(device) : 0;
  } finally {
    g_inEndScene = false;
  }
}, 'int', ['pointer'], 'stdcall');

// null once the pump is live; otherwise the reason we refused to install it. Every
// main-thread export checks this, so a failed resolve degrades to an honest error
// instead of a hang (or, as before, a dead client).
let g_pumpError = 'EndScene not resolved';
let g_endScene = null;
try {
  // Resolves (with the retry CreateDevice needs over RDP) and sanity-checks, or throws.
  const addr = resolveEndScene();
  g_endScene = addr;
  const origEndScene = Interceptor.replaceFast(addr, endSceneCb);
  fOrigEndScene = new NativeFunction(origEndScene, 'int', ['pointer'], 'stdcall');
  g_pumpError = null;
  send({ type: 'pump', ok: true, endScene: addr.toString(), rva: endSceneRva(addr) });
} catch (e) {
  // Deliberately NOT fatal, and deliberately no fallback RVA: patching a guessed
  // address is what killed the client. Read-only exports still work; main-thread ones
  // reject with this reason.
  g_pumpError = String(e && e.message ? e.message : e);
  send({ type: 'pump', ok: false, error: g_pumpError });
}

// Ground truth: decode the order the cast events pack into. Movement and many other
// actions also ride Proto_UI_SendToWeenie, so matching on the opcode (rather than
// counting every outbound order) is what makes "a cast left for the server" a real
// observation instead of a coincidence.
Interceptor.attach(m.base.add(FUNCS.SendToWeenie), {
  onEnter(args) {
    const blob = args[0];
    const len = args[1].toUInt32();
    if (blob.isNull() || len < ORDER_HDR_LEN + 4 || len > 4096) return;
    if ((blob.readU32() >>> 0) !== ORDER_MAGIC) return;
    const opcode = blob.add(ORDER_HDR_LEN).readU32() >>> 0;

    if (opcode === OP_CAST_UNTARGETED && len >= 16) {
      send({ type: 'cast_sent', targeted: false, len, opcode,
             spell: blob.add(12).readU32() >>> 0, target: 0 });
    } else if (opcode === OP_CAST_TARGETED && len >= 20) {
      send({ type: 'cast_sent', targeted: true, len, opcode,
             target: blob.add(12).readU32() >>> 0,
             spell: blob.add(16).readU32() >>> 0 });
    } else {
      send({ type: 'weenie_order', len, opcode });
    }
  },
});

// --- Trace the client's own path, so a silent CastSpell is diagnosable ---------
//
// CastSpell has three early exits that send nothing and only print to chat (unknown
// spell / missing components / no valid target). Watching FreeHandsAndCastSpell and
// the two leaves tells us exactly how far it got:
//
//   nothing at all           -> CastSpell bailed on the spell table or components
//   freehands, no leaf       -> impossible in principle; would mean a bad static read
//   freehands + leaf + order -> full cast, and we get to compare the args to the wire
//
// The leaf hooks also read the client's OWN argument order when a cast is triggered
// from the game UI, which is the ground truth for the (target, spell) fix.

// CastSpell has TWO exits that reach no leaf and print nothing on channel 0x1A:
// the spell-table lookup, and a targeted spell whose selection fails
// ObjectCompatibleWithSpell (which prints its own message elsewhere). Hook both so
// the harness can say which one happened instead of guessing.
//
// Did our own CastSpell call actually land, and did the spell id arrive in the slot we
// think it does? Ghidra types this with a leading `void *self` that its own REPAIR note
// calls invented; dumping the raw stack settles it. If arg0 is our spell id, the cdecl
// (spellID, bool) declaration is right.
Interceptor.attach(m.base.add(FUNCS.CastSpell), {
  onEnter(args) {
    send({ type: 'castspell_enter',
           arg0: args[0].toUInt32() >>> 0,
           arg1: args[1].toUInt32() >>> 0,
           arg2: args[2].toUInt32() >>> 0,
           ecx: this.context.ecx.toUInt32() >>> 0 });
  },
});

// __thiscall CSpellTable::InqSpellBase(this, spell_id, out) -- stack args at args[0..].
Interceptor.attach(m.base.add(FUNCS.InqSpellBase), {
  onEnter(args) { this.spell = args[0].toUInt32() >>> 0; },
  onLeave(ret) {
    send({ type: 'inq_spell_base', spell: this.spell, found: !ret.isNull() });
  },
});

// __cdecl ObjectCompatibleWithSpell(target_iid, spell_id, quiet, displayCastMessage)
Interceptor.attach(m.base.add(FUNCS.ObjectCompatible), {
  onEnter(args) {
    this.target = args[0].toUInt32() >>> 0;
    this.spell = args[1].toUInt32() >>> 0;
  },
  onLeave(ret) {
    send({ type: 'object_compatible', target: this.target, spell: this.spell,
           ok: !ret.isNull() });
  },
});

// __thiscall: `this` is in ECX, so stack args start at args[0].
Interceptor.attach(m.base.add(FUNCS.FreeHandsAndCast), {
  onEnter(args) {
    send({ type: 'freehands', spell: args[0].toUInt32() >>> 0,
           target: args[1].toUInt32() >>> 0 });
  },
});

Interceptor.attach(m.base.add(FUNCS.CastTargeted), {
  onEnter(args) {
    // __cdecl(target_iid, spell_id) -- if this fix is wrong, a UI-driven cast will
    // show a spell id where `target` is and vice versa.
    send({ type: 'leaf_enter', leaf: 'CastTargetedSpell',
           target: args[0].toUInt32() >>> 0, spell: args[1].toUInt32() >>> 0 });
  },
});

Interceptor.attach(m.base.add(FUNCS.CastUntargeted), {
  onEnter(args) {
    send({ type: 'leaf_enter', leaf: 'CastUntargetedSpell',
           spell: args[0].toUInt32() >>> 0, target: 0 });
  },
});

// CastSpell's chat bails go out on channel 0x1A -- but so does the ordinary
// "You cast <spell> on <target>" message that ObjectCompatibleWithSpell emits when
// displayCastMessage is set. Live-verified: a successful Frost Bolt raises a 0x1A
// notice AND sends. So a notice is NOT evidence of refusal; it is only useful as
// context alongside whether a leaf was reached.
const CHAT_CHANNEL = 0x1A;
Interceptor.attach(m.base.add(FUNCS.DisplayStringInfo), {
  onEnter(args) {
    const channel = args[0].toUInt32() >>> 0;
    if (channel === CHAT_CHANNEL) send({ type: 'chat_notice', channel });
  },
});

function readGlobalPtr(name) {
  return m.base.add(GLOBALS[name]).readPointer();
}

function playerIid() {
  // The client itself resolves the local player as SmartBox+0xF4 (that is what
  // CastSpell uses for a self-targeted spell), so prefer it.
  const sb = readGlobalPtr('SmartBox');
  if (!sb.isNull()) {
    const iid = sb.add(SMARTBOX_PLAYERID).readU32() >>> 0;
    if (iid >= 0x50000000 && iid < 0x60000000) return iid;
  }
  const ps = m.base.add(GLOBALS.PlayerSystem);
  const direct = ps.add(PLAYERSYS_PLAYERID).readU32() >>> 0;
  if (direct >= 0x50000000 && direct < 0x60000000) return direct;
  const p = ps.readPointer();
  if (!p.isNull()) {
    const indirect = p.add(PLAYERSYS_PLAYERID).readU32() >>> 0;
    if (indirect >= 0x50000000 && indirect < 0x60000000) return indirect;
  }
  return 0;
}

function selectedIid() {
  return m.base.add(GLOBALS.SelectedObjectId).readU32() >>> 0;
}

// Read a CSpellBase's name out of its AC1Legacy_PStringBase_char (a PSRefBuffer_char*).
//
// The characters are stored NIBBLE-SWAPPED -- a light obfuscation over the dat strings.
// Spell 6's buffer reads `84 56 16 c6 ...`; swapping each byte's nibbles yields
// `48 65 61 6c` = "Heal". Verified live against Heal Self I and Invulnerability Other I.
function readSpellName(spellBase) {
  const buf = spellBase.add(SB_NAME).readPointer();
  if (buf.isNull()) return null;
  const len = buf.add(REFBUF_LEN).readU32();
  if (len === 0 || len > 256) return null;
  let bytes;
  try { bytes = new Uint8Array(buf.add(REFBUF_DATA).readByteArray(len)); }
  catch (e) { return null; }
  let s = '';
  for (const b of bytes) {
    const c = ((b >> 4) | (b << 4)) & 0xFF;
    if (c === 0) break;  // m_len includes the terminator
    s += String.fromCharCode(c);
  }
  return s.length ? s : null;
}

// Walk the client's spell table read-only and return { id: {name, selfTargeted} }.
// Pure memory reads: safe to run off the render thread.
function spellNames() {
  const ms = readGlobalPtr('MagicSystem');
  if (ms.isNull()) return {};
  const table = ms.add(MS_SPELLTABLE).readPointer();
  if (table.isNull()) return {};
  const buckets = table.add(ST_BUCKETS).readPointer();
  const size = table.add(ST_TABLESIZE).readU32();
  if (buckets.isNull() || size === 0 || size > 0x10000) return {};

  // Runs on the Frida JS thread while the render thread may swap the table out (logout,
  // world transition). A torn non-null-but-garbage pointer passes isNull() and then
  // faults on deref, so guard the whole walk -- read-only, but a fault would reject the
  // RPC. Return whatever we gathered before the fault.
  const out = {};
  try {
    for (let i = 0; i < size; i++) {
      let node = buckets.add(i * 4).readPointer();
      let guard = 0;
      while (!node.isNull() && guard++ < 4096) {
        const id = node.readU32() >>> 0;
        const base = node.add(STNODE_DATA);
        const bitfield = base.add(SB_BITFIELD).readU32() >>> 0;
        out[id] = { name: readSpellName(base), bitfield,
                    selfTargeted: (bitfield & SPELLBIT_SELF_TARGETED) !== 0 };
        node = node.add(STNODE_NEXT).readPointer();
      }
    }
  } catch (e) { /* torn read mid-walk; return the partial result */ }
  return out;
}

function spellbook() {
  const iid = playerIid();
  if (!iid) return { player: 0, spells: [] };
  const weenie = fGetWeenie(iid);
  if (weenie.isNull()) return { player: iid, spells: [] };
  const quals = weenie.add(WEENIE_QUALITIES).readPointer();
  if (quals.isNull()) return { player: iid, spells: [] };
  const book = quals.add(QUAL_SPELLBOOK).readPointer();
  if (book.isNull()) return { player: iid, spells: [] };
  const buckets = book.add(SB_BUCKETS).readPointer();
  const size = book.add(SB_TABLESIZE).readU32();
  if (buckets.isNull() || size === 0 || size > 0x10000) return { player: iid, spells: [] };
  const spells = [];
  for (let i = 0; i < size; i++) {
    let node = buckets.add(i * 4).readPointer();
    let guard = 0;
    while (!node.isNull() && guard++ < 4096) {
      spells.push(node.readU32() >>> 0);
      node = node.add(NODE_NEXT).readPointer();
    }
  }
  spells.sort((a, b) => a - b);
  return { player: iid, spells };
}

rpc.exports = {
  // Where EndScene actually resolved to, and whether the main-thread pump installed.
  // Callers can use this to explain a "no main-thread pump" rejection without guessing.
  pumpState() {
    return { ok: g_pumpError === null, error: g_pumpError,
             endScene: g_endScene ? g_endScene.toString() : null,
             rva: g_endScene ? endSceneRva(g_endScene) : null };
  },
  // Only the code addresses -- see the GLOBALS note above.
  prologues() {
    const out = {};
    for (const [name, rva] of Object.entries(FUNCS)) {
      const bytes = m.base.add(rva).readByteArray(8);
      out[name] = Array.from(new Uint8Array(bytes))
        .map((b) => b.toString(16).padStart(2, '0')).join(' ');
    }
    return out;
  },
  // State the caller needs to interpret a refusal: CastSpell silently no-ops when the
  // magic system singleton is null, and a targeted spell needs a selected object.
  magicState() {
    return onMainThread(() => {
      const ms = readGlobalPtr('MagicSystem');
      const out = {
        magicSystem: ms.toString(),
        magicSystemNull: ms.isNull(),
        // CastSpell only walks the ComponentTracker when this is true; when it is,
        // a missing component is the most likely reason for a silent no-send.
        componentsRequired: ms.isNull() ? null : !!fComponentsReq(ms),
        selected: selectedIid(),
        player: playerIid(),
      };
      if (!ms.isNull()) {
        // CastSpell lazily loads spellTable and returns silently if it stays null,
        // which is indistinguishable from a bad spell id unless we look.
        const st = ms.add(MS_SPELLTABLE).readPointer();
        out.spellTable = st.toString();
        out.spellTableNull = st.isNull();
        out.componentTable = ms.add(MS_COMPONENTTABLE).readPointer().toString();
        out.selectedSpell = ms.add(MS_SELECTEDSPELL).readU32() >>> 0;
      }
      return out;
    });
  },
  // Read-only spell-table walk. Deliberately NOT queued onto the main thread: these are
  // plain memory reads, and the call-based version froze the client's render thread.
  spellNames() { return spellNames(); },
  spellDump(spellId) {
    const ms = readGlobalPtr('MagicSystem');
    if (ms.isNull()) return null;
    const table = ms.add(MS_SPELLTABLE).readPointer();
    if (table.isNull()) return null;
    const buckets = table.add(ST_BUCKETS).readPointer();
    const size = table.add(ST_TABLESIZE).readU32();
    if (buckets.isNull() || size === 0 || size > 0x10000) return null;
    for (let i = 0; i < size; i++) {
      let node = buckets.add(i * 4).readPointer();
      let guard = 0;
      while (!node.isNull() && guard++ < 4096) {
        if ((node.readU32() >>> 0) === (spellId >>> 0)) {
          const base = node.add(STNODE_DATA);
          const out = { spell: spellId, node: node.toString(), base: base.toString() };
          out.nodeHead = Array.from(new Uint8Array(node.readByteArray(0x30)))
            .map((b) => b.toString(16).padStart(2, '0')).join(' ');
          const namePtr = base.add(SB_NAME).readPointer();
          out.namePtr = namePtr.toString();
          if (!namePtr.isNull()) {
            try {
              out.bufHead = Array.from(new Uint8Array(namePtr.readByteArray(0x28)))
                .map((b) => b.toString(16).padStart(2, '0')).join(' ');
            } catch (e) { out.bufErr = String(e); }
          }
          return out;
        }
        node = node.add(STNODE_NEXT).readPointer();
      }
    }
    return null;
  },
  playerIid() { return onMainThread(() => playerIid()); },
  selected() { return onMainThread(() => selectedIid()); },
  spellbook() { return onMainThread(() => spellbook()); },
  spellbookDebug() {
    return onMainThread(() => {
      const iid = playerIid();
      const out = { iid: iid >>> 0 };
      if (!iid) return out;
      const weenie = fGetWeenie(iid);
      out.weenie = weenie.toString();
      if (weenie.isNull()) return out;
      const quals = weenie.add(WEENIE_QUALITIES).readPointer();
      out.quals = quals.toString();
      if (quals.isNull()) return out;
      const book = quals.add(QUAL_SPELLBOOK).readPointer();
      out.book = book.toString();
      if (book.isNull()) return out;
      out.buckets = book.add(SB_BUCKETS).readPointer().toString();
      out.tableSize = book.add(SB_TABLESIZE).readU32();
      out.qualHead = Array.from(new Uint8Array(quals.readByteArray(0x80)))
        .map((b) => b.toString(16).padStart(2, '0')).join(' ');
      return out;
    });
  },
  setMode(mode) {
    // #531: prefer the bridge-native route. AcBridge_RequestSetCombatMode is a trivial,
    // exception-free interlocked publish, so the frida call to IT never trips the exceptor;
    // the bridge then runs SetCombatMode natively on its render tick. We WAIT (bounded) until
    // that tick has applied our posted seq, so set_mode does not resolve before the mode is
    // actually applied -- otherwise a caller that awaits set_mode then casts could send the
    // cast in the old stance.
    const b = resolveBridgeCombat();
    if (b.kind === 'not-ready') {
      // Bridge is loaded but its native SetCombatMode hook (DoFrameSleep) is not installed --
      // too-old build, prologue drift, or a hook-install failure. Do NOT silently fall back to the
      // direct frida call: that is exactly the #531-unsafe path and would reintroduce the abort the
      // native route exists to avoid. Fail loudly so the operator rebuilds/restarts the bridge.
      throw new Error('set_combat_mode(' + mode + '): acbridge.dll is loaded but its native ' +
                      'SetCombatMode hook is not installed (too-old build, prologue drift, or hook ' +
                      'failure). Refusing the direct frida path (it reintroduces #531) -- rebuild ' +
                      'and reload the bridge.');
    }
    if (b.kind === 'no-bridge') {
      // No bridge at all (legacy / standalone RE use of cast.js). There is no native tick to drive,
      // so the direct frida call is the only option here. It carries the #531 risk -- flagged via
      // the 'frida-direct' tag -- but this path is unreachable in the normal bridge-driven stack.
      return onMainThread(() => { fSetCombatMode(fGetCombatSystem(), mode, 1); return { requested: mode, via: 'frida-direct' }; });
    }
    // b.kind === 'ready':
    // Confirm the outcome by reading the client's ACTIVE combat mode -- combatMode (cs+0x1C), NOT
    // pendingCombatMode (cs+0x20, the QUEUED target): returning on pending would resolve before the
    // native SetCombatMode had even flipped the active field. IMPORTANT SEMANTICS (see
    // docs/harness.md "Stance"): "combatMode === mode" confirms only that the client's LOCAL active
    // stance has flipped to the requested mode -- i.e. that the bridge's native SetCombatMode
    // actually ran. It is NOT a server-settled assertion: the client does not gate cast sends on
    // combat mode, and the SERVER accepts a magic cast only once the stance has SETTLED server-side,
    // for which there is no automatic client-observable rule. A caller that needs a cast ACCEPTED
    // (not merely emitted) must still allow the stance to settle; this check is purely "did the
    // local SetCombatMode take effect". If the client is already in the mode we return at once.
    // Re-post every 500 ms so a transient not-in-world/not-rendering window (the bridge tick
    // DROPS a request while GetCombatSystem is null) still gets a fresh request applied once the
    // client is ready. Bounded; cancel + throw on timeout. Track the LAST posted seq so the
    // timeout cancel targets exactly our own request (never a newer writer's).
    const deadline = Date.now() + 4000;
    let cur = -1, pend = -1, attempts = 0, lastPost = 0, lastSeq = 0, posted = false;
    while (Date.now() < deadline) {
      if (Date.now() - lastPost >= 500) { lastSeq = b.req(mode) >>> 0; posted = true; attempts++; lastPost = Date.now(); }
      try {
        const cs = fGetCombatSystem();
        if (!cs.isNull()) {
          cur = cs.add(CS_COMBATMODE).readU32() >>> 0;
          pend = cs.add(CS_PENDINGMODE).readU32() >>> 0;
          if (cur === mode)
            return { requested: mode, via: 'bridge', combatMode: cur, pendingMode: pend, attempts: attempts };
        }
      } catch (e) { /* transient bad/stale combat-system pointer (teardown/visibility race): keep polling */ }
      Thread.sleep(0.02);
    }
    // Timeout: cancel OUR still-pending native request so a later render tick cannot apply a stale
    // stance change after we have given up (the bridge tick also drops requests posted while
    // out-of-world, but an in-flight seq could still land). Pass the exact seq we posted:
    // AcBridge_CancelSetCombatMode marks it applied ONLY if it is still the latest posted request,
    // so a newer writer's request is never canceled by our timeout. Best-effort.
    try { if (posted) b.cancel(lastSeq); } catch (e) {}  // `posted`, not `lastSeq`: a wrapped seq of 0 is still a real request
    throw new Error('set_combat_mode(' + mode + '): client combatMode did not settle to ' + mode +
                    ' after ' + attempts + ' attempts in 4s (combatMode=' + cur + ' pendingMode=' +
                    pend + ' -- client not in-world / not rendering, or mode invalid for the ' +
                    'equipped weapon?)');
  },
  // The server drives the actual stance, but the client's combatMode tells us whether the
  // transition was even requested/accepted -- enough to stop blind-sleeping after setMode.
  combatMode() {
    return onMainThread(() => {
      const cs = fGetCombatSystem();
      if (cs.isNull()) return null;
      return { mode: cs.add(CS_COMBATMODE).readU32() >>> 0,
               pending: cs.add(CS_PENDINGMODE).readU32() >>> 0 };
    });
  },
  select(iid) { return onMainThread(() => { fSetSelected(iid, 0); return selectedIid(); }); },
  // Pre-flight the same check CastSpell runs for a targeted spell. quiet=1 so the
  // probe does not spam the player's chat window.
  compatible(target, spell) {
    return onMainThread(() => !!fObjectCompat(target, spell, 1, 0));
  },
  // The UI's own entry point: resolves self/untargeted/targeted and checks components.
  castSpell(spell) { return onMainThread(() => { fCastSpell(spell, 0); return true; }); },
  // Raw leaves. Argument order matches the client's call sites: the targeted leaf takes the
  // TARGET first, then the spell (FreeHandsAndCastSpell calls it as (target, spell)).
  castTargeted(target, spell) { return onMainThread(() => !!fCastTargeted(target, spell)); },
  castUntargeted(spell) { return onMainThread(() => !!fCastUntargeted(spell)); },
};
