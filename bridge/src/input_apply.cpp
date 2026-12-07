// input_apply.cpp -- drive the character from UE input by calling the client's own
// movement command interpreter. Mirror image of the read path (object_walk.cpp):
// addresses are the prologue-verified ones from re/offsets/client-functions.md, the
// exe has no ASLR (fixed base 0x400000), and every faultable game read/call happens
// under __try/__except with POD-only locals so a transient bad state can't crash AC.
//
// Mechanism (proven live, 2026-06-28): ACCmdInterp::SetMotion(this, motion, fOn)
// starts (fOn=1) / stops (fOn=0) an autonomous motion; the client's own physics +
// networking carry it. Keymap-independent and works while AC is backgrounded.
//
//   ACCmdInterp::SetMotion   RVA 0x18C140  void __thiscall(this, uint motion, int fOn)
//   player_object global     RVA 0x444D68  CPhysicsObj**
//   ACCmdInterp vtable        VA 0x7E4BD0  (RVA 0x3E4BD0); the instance has this at +0
//                                          and the player CPhysicsObj at +8.

#include <windows.h>
#include "client_module.h"
#include <stdint.h>
#include <string.h>
#include "input_apply.h"
#include "input_motion_policy.h"
#include "chat_command_wire.h"
#include "animation_emote_channel.h"
#include "magic_cast_channel.h"
#include "session_logoff_channel.h"
#include "spell_selection_channel.h"
#include "favorite_spell_cast_channel.h"
#include "action_bar_capture.h"
#include "loadcomplete_hook.h" // AcBridge_ResetLoadGate on character change
#include "inventory_operation.h"
#include "crafting_capture.h"
#include "client_capture.h"          // ADR 0043 CAPTURE_FRAME (also pulls in d3d9.h)
#include "client_lighting_phase.h"   // ADR 0043 SET_LIGHTING_PHASE
#include "client_weather.h"          // v137 SET_WEATHER_DAY_GROUP
#include "render_bypass.h"           // ADR 0044 SET_RENDER_POLICY (dev opt-in)
#include "window_hide.h"             // ADR 0044 SET_RENDER_POLICY (window hide)
#include "diag_log.h"                // #1443 transition breadcrumbs
#include "background_appraisal.h"     // ADR 0046 P3-14b: MCP appraise/command hold
#include "appraisal_channel.h"
#include "message_tap.h"
#include "ac_physics_shadow_ring.h"

// A stuck, unowned source can arm retail target mode, but ACE's UseWithTarget
// accepts only carried/equipped sources. Do not leave an undriveable cursor behind
// a bridge Use. Native/Original View input does not pass through this wrapper.
static void ClearUnownedTargetMode(uintptr_t Base, uint32_t UsedIid)
{
	using GetUiSystemFunction = void*(__cdecl*)();
	using GetWeenieFunction = void*(__cdecl*)(uint32_t);
	using IsOwnedByPlayerFunction = int(__thiscall*)(void*);
	using SetTargetModeFunction = void(__thiscall*)(void*, int);
	// Live-verified RVAs and conventions: re/offsets/object-selection-use.md.
	__try
	{
		void* Ui = reinterpret_cast<GetUiSystemFunction>(Base + 0x164D30)();
		if (!Ui || *reinterpret_cast<const uint32_t*>(static_cast<const uint8_t*>(Ui) + 0x2C) != 3u
			|| *reinterpret_cast<const uint32_t*>(Base + 0x471AE4) != UsedIid)
		{
			return;
		}
		void* Source = reinterpret_cast<GetWeenieFunction>(Base + 0x1583F0)(UsedIid);
		if (Source && !reinterpret_cast<IsOwnedByPlayerFunction>(Base + 0x18DF90)(Source))
		{
			reinterpret_cast<SetTargetModeFunction>(Base + 0x1656E0)(Ui, 0);
		}
	}
	__except (EXCEPTION_EXECUTE_HANDLER)
	{
		// Cleanup must not replace the native use result or fault the client.
	}
}

namespace {
    const uint32_t SETMOTION_RVA    = 0x18C140;
    const uint32_t SETHEADING_RVA   = 0x114C60; // CPhysicsObj::set_heading(float deg, int send_event)
    const uint32_t PLAYER_OBJ_RVA   = 0x444D68;
    const uint32_t CMDINTERP_VT_RVA = 0x3E4BD0; // ACCmdInterp vtable (VA 0x7E4BD0)
    const uint32_t CMDINTERP_PLAYER_OFFSET = 8; // instance+8 == player CPhysicsObj

    // Jump (ClientCombatSystem; Chorizite build-matched, prologue-verified live via
    // re/tools/frida/ac_jump.py). The local player's jump is the AUTONOMOUS path --
    // CommenceJump() arms it (charge starts), DoJump(autonomous=1) executes with the
    // built-up power; that path is client-predicted and the emulator handles it. The
    // NON-autonomous path (DoJump(0)/Event_Jump_NonAutonomous) sends GameAction 0xF7C9
    // which the emulator logs as "unhandled" and never moves the character.
    const uint32_t GETCOMBATSYS_RVA = 0x16B210; // ClientCombatSystem::GetCombatSystem (cdecl)
    const uint32_t COMMENCEJUMP_RVA = 0x16BCD0; // ClientCombatSystem::CommenceJump (thiscall)
    const uint32_t DOJUMP_RVA       = 0x16BE50; // ClientCombatSystem::DoJump(bool autonomous)

    // Object selection & use (re/offsets/object-selection-use.md; static-verified on-disk
    // 2026-07-02, live-verified 2026-07-06 on LAN ACE). Both are cdecl STATICS -- no instance needed.
    // SetSelectedObject(iid, reselect) mirrors retail selection state (combat/UI globals);
    // ItemHolder::UseObject(iid, 0, 0) is the real "use" workhorse both the legacy UI's
    // double-click and the built-in APIManager reduce to: client-side gating, then
    // CM_Inventory::Event_UseEvent -> GameAction 0x0036; the server does the rest.
    const uint32_t SETSELECTEDOBJ_RVA   = 0x18D110; // ACCWeenieObject::SetSelectedObject (cdecl)
    const uint32_t ITEMHOLDER_USE_RVA   = 0x1898B0; // ItemHolder::UseObject (cdecl)

    // Examine/identify (v19): ClientUISystem::ExamineObject(iid) is a THISCALL on the
    // UI-system singleton; GetUISystem (cdecl: mov eax,[0x871354]; ret) resolves the
    // instance. ExamineObject -> CM_Examine::SendNotice_ExamineObject (the appraise
    // request to the server); the appraisal response comes back on the normal message
    // path (legacy assess panel / Decal plugins). Same RE doc as the two above.
    const uint32_t GETUISYSTEM_RVA      = 0x164D30; // ClientUISystem::GetUISystem (cdecl)
    const uint32_t EXAMINEOBJ_RVA       = 0x1657B0; // ClientUISystem::ExamineObject (thiscall)

    // Combat (v21, retail input semantics corrected in v35; Chorizite build-matched,
    // prologue-verified live via
    // re/tools/frida/ac_attack.py -- the melee send-leaf was observed firing to the server,
    // and training-area enemies were killed by both melee and a crossbow). All are thiscalls
    // on the ClientCombatSystem singleton returned by GetCombatSystem (the same singleton jump
    // uses). Proven sequence:
    //   The combat-bar child exists only in an already-settled MELEE/MISSILE mode. Press calls
    //   SetRequestedAttackHeight(h), release calls EndAttackRequest(h, -1.0f), and the client
    //   chooses max(live charge, desired slider) plus its option-dependent repeat behavior.
    //   The bridge never calculates power and never changes stance from this pointer gesture.
    // Magic cast (v26; re/offsets/magic-cast.md, live-verified 2026-07-11). CastSpell is a
    // static cdecl void(spellID, targetIsSelected) -- NO `this` (the leading receiver some
    // static analysis shows is not real, ecx==0 at entry). It is the client's own resolution
    // point (the spellbook UI funnels into it): it looks the spell up (unknown -> silent
    // no-op, no send), checks components, resolves the target (self-targeted -> local
    // player; untargeted -> the untargeted leaf; else -> the selected object) and opens the
    // UI busy counter via FreeHandsAndCastSpell. The server's UseDone (0x1C7) closes it, so
    // the channel needs no busy balancing and must NEVER drive the raw leaves or m_cBusy.
    const uint32_t CASTSPELL_RVA        = 0x168DE0; // ClientMagicSystem::CastSpell (cdecl static)
    const uint32_t GETCOMM_RVA          = 0x16F230; // ClientCommunicationSystem singleton (cdecl)
    const uint32_t ONCHATCOMMAND_RVA    = 0x1821A0; // OnChatCommand(this, PString<ushort>*, window)
    const uint32_t PSTR_WIDE_CTOR_RVA   = 0x002730; // PStringBase<ushort>(wchar_t const*)
    const uint32_t PSTR_WIDE_DTOR_RVA   = 0x0011B0;
    const uint32_t SELECTEDOBJ_ID_RVA   = 0x471E54; // selected-object id global (u32; CastSpell's
                                                    // targeted branch resolves against this)
    const uint32_t SETATKHEIGHT_RVA  = 0x16D640; // SetRequestedAttackHeight(this, ATTACK_HEIGHT) -> StartAttackRequest
    const uint32_t ENDATKREQ_RVA     = 0x16CE30; // EndAttackRequest(this, ATTACK_HEIGHT, float power)
    const uint32_t POWER_CHANGED_RVA = 0x2AAE60; // CM_Combat::DesiredAttackPowerChanged(float), cdecl
    const uint32_t TOGGLECOMBAT_RVA  = 0x16D610; // ToggleCombatMode(this)
    const uint32_t SETCOMBATMODE_RVA = 0x16CB80; // ClientCombatSystem::SetCombatMode(this, COMBAT_MODE, send)

    // Session logoff (v54; re/offsets/globals.md "Input-idle auto-logout"). This is the
    // client's OWN deferred logoff -- the exact routine its 20-minute idle timer calls at
    // RVA 0x166049 with `push 0` (immediate=false) and ecx from the CPlayerSystem global.
    // LogOffCharacter prints "Logging off...\n", sets the loggingOff byte below, and returns;
    // CPlayerSystem::UseTime finalizes on a later client tick, so the bridge never drives the
    // teardown itself. Disassembly ground truth: 0x5642C0 ends in `ret 4`, i.e. ONE stack arg
    // -- calling it as a no-arg thiscall would leave the stack unbalanced (Chorizite's
    // LogOffCharacter(bool) signature is the correct one; globals.md's older "RequestLogOff()"
    // name/arity for this address was wrong and is corrected there).
    const uint32_t PLAYER_SYSTEM_RVA = 0x47119C; // CPlayerSystem* global (same one preworld reads)
    const uint32_t LOGOFFCHAR_RVA    = 0x1642C0; // CPlayerSystem::LogOffCharacter(bool immediate)
    const uint32_t PS_LOGGINGOFF_OFF = 0x220;    // CPlayerSystem.loggingOff (byte), set by the above
    const uint32_t COMBATMODE_OFF    = 0x1C;     // ClientCombatSystem.combatMode (int)
    const uint32_t DESIRED_POWER_OFF = 0x4C;     // ClientCombatSystem.uiRequestedPower (float)
    const int COMBAT_MODE_MELEE   = 2;           // AC COMBAT_MODE enum values
    const int COMBAT_MODE_MISSILE = 4;

    typedef void(__thiscall* SetMotionFn)(void* self, uint32_t motion, int fOn);
    typedef void(__thiscall* SetHeadingFn)(void* self, float degrees, int send_event);
    typedef void*(__cdecl*   GetCombatSysFn)();
    typedef void(__thiscall* CommenceJumpFn)(void* self);
    typedef void(__thiscall* DoJumpFn)(void* self, int autonomous);
    typedef void(__cdecl*    SetSelectedObjFn)(uint32_t iid, int reselect);
    typedef void(__cdecl*    UseObjectFn)(uint32_t iid, uint32_t a2, uint32_t a3);
    typedef void*(__cdecl*   GetUISystemFn)();
    typedef void(__thiscall* ExamineObjectFn)(void* self, uint32_t iid);
    typedef void(__cdecl*    CastSpellFn)(uint32_t spellID, int targetIsSelected);
    typedef void*(__cdecl*   GetCommunicationFn)();
    typedef int(__thiscall*  OnChatCommandFn)(void*, void*, int);
    typedef void(__thiscall* PStringWideCtorFn)(void*, const wchar_t*);
    typedef void(__thiscall* PStringWideDtorFn)(void*);
    typedef void(__thiscall* SetAtkHeightFn)(void* self, int height);
    typedef void(__thiscall* EndAtkReqFn)(void* self, int height, float power);
    typedef void(__cdecl*    DesiredPowerChangedFn)(float power);
    typedef void(__thiscall* ToggleCombatFn)(void* self);
    typedef void(__thiscall* SetCombatModeFn)(void* self, int mode, int send);
    typedef void(__thiscall* LogOffCharacterFn)(void* self, int immediate);

    // MotionCommand ids (Chorizite _AcClient.cs). Order matches g_active[] below.
    enum { N_CMD = 7 };
    const uint32_t kCmd[N_CMD] = {
        0x45000005, // [0] WalkForward
        0x44000007, // [1] RunForward (reserved/unused: forward is always sent as raw WalkForward and
                    //     the run HOLDKEY promotes it -> RunForward + speed scale; see ApplyRunMode)
        0x45000006, // [2] WalkBackwards
        0x6500000E, // [3] TurnLeft
        0x6500000D, // [4] TurnRight
        0x65000010, // [5] StrafeLeft
        0x6500000F, // [6] StrafeRight
    };

    // Sit stance ids (re/offsets/later-actions.md, live-verified). A single ON call
    // enters/holds each stance -- no heartbeat is needed. Leaving sit issues the Ready
    // stance; a sit-OFF (fOn=0 on MOTION_SIT) does NOT stand the character (item 3).
    const uint32_t MOTION_SIT   = 0x41000013; // sit stance
    const uint32_t MOTION_READY = 0x41000003; // neutral standing (Ready) stance

    void*    g_cmdInterp = nullptr;        // cached ACCmdInterp instance (per login)
    bool     g_active[N_CMD] = { false };  // which commands we currently have ON
    uint32_t g_lastSeq = 0;
    DWORD    g_lastSeqTick = 0;
    DWORD    g_lastScanTick = 0;
    float    g_lastHeading = 0.0f;     // last heading sent to set_heading (mouse-look)
    bool     g_headingValid = false;   // false => force a send on next mouse-look frame
    bool     g_jumpHeld = false;       // edge-detect AC_IN_JUMP: arm on press, fire on release
    bool     g_attackHeld = false;     // edge-detect combat-bar height press/release
    bool     g_attackArmed = false;    // StartAttackRequest issued, awaiting release
    int      g_attackHeight = 2;       // height the current attack was armed with (MEDIUM)
    uint32_t g_lastAttackPowerSeq = 0;
    bool     g_attackPowerSeqInit = false;
    bool     g_combatToggleHeld = false; // edge-detect AC_IN_COMBAT_TOGGLE (draw/sheathe)
    // #531: MCP set_combat_mode routed through the bridge so SetCombatMode runs NATIVELY on the
    // render tick, NOT via a frida NativeFunction. A frida-driven SetCombatMode aborts as a
    // frida "system error": its path raises a benign first-chance exception (defensive __try
    // reads in the sound/cursor path) that the client handles internally when called natively,
    // but frida's exceptor -- armed only during a frida NativeFunction call -- intercepts it as
    // fatal. ac.Combat.Toggle already works for exactly this reason (native ToggleCombatMode on
    // the render tick). RequestSetCombatMode (export, any thread) publishes mode+seq; the render
    // tick applies the LATEST request once, natively.
    // Packed request: high 32 bits = seq, low 32 bits = COMBAT_MODE, published as ONE atomic
    // 64-bit value so the render tick never observes a torn seq/mode pair (mirrors the v34
    // magic-cast channel's packed spell_id+seq). Initial seq 0 == applied 0 -> no phantom apply.
    __declspec(align(8)) volatile __int64 g_setModeReq = 0; // 8-aligned for the 64-bit interlocked ops
    volatile LONG    g_setModeApplied = 0;  // last dispatched seq (apply-once). Written by the render
                                            // tick and, on cancel, by the frida thread (Interlocked).
    bool     g_sitHeld = false;        // edge-detect AC_IN_SIT (toggle fires on press)
    bool     g_sitLatched = false;     // we believe the character is currently sitting
    uint32_t g_lastUseSeq = 0;         // last input.use_seq acted on (one-shot use command)
    bool     g_useSeqInit = false;     // latch the attach-time value first, so a pre-existing
                                       // count from an earlier UE session never fires a use
    uint32_t g_lastChatSeq = 0;
    bool     g_chatSeqInit = false;
    AnimationEmoteChannel g_animationEmoteChannel;
    MagicCastChannel g_magicCastChannel;
    SpellSelectionChannel g_spellSelectionChannel;
    MagicCastChannel g_favoriteCastChannel;
    SessionLogoffChannel g_sessionLogoffChannel;
    const DWORD STALE_MS = 500;        // UE must heartbeat (bump seq) faster than this
    const DWORD SCAN_COOLDOWN_MS = 250; // min gap between full-memory instance scans

    uintptr_t ModBase() { return reinterpret_cast<uintptr_t>(AcClientModule()); }

    // The live player CPhysicsObj (or null). POD-only; caller guards faults.
    void* ReadPlayerObj(uintptr_t base) {
        return *reinterpret_cast<void**>(base + PLAYER_OBJ_RVA);
    }

    // Is `inst` a live ACCmdInterp? vtable at +0 matches and +8 == the player object.
    bool ValidInstance(uintptr_t base, void* inst) {
        if (!inst) return false;
        __try {
            uintptr_t vt = *reinterpret_cast<uintptr_t*>(inst);
            if (vt != base + CMDINTERP_VT_RVA) return false;
            void* asPlayer = *reinterpret_cast<void**>(reinterpret_cast<uintptr_t>(inst) + CMDINTERP_PLAYER_OFFSET);
            return asPlayer != nullptr && asPlayer == ReadPlayerObj(base);
        } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
    }

    // Scan committed read/write memory for the ACCmdInterp instance: a slot holding
    // the vtable pointer whose +8 is the player object. Runs only when the cached
    // instance is invalid (login/relogin), so the full walk is rare.
    void* ScanForInstance(uintptr_t base) {
        const uintptr_t vtableVA = base + CMDINTERP_VT_RVA;
        void* player = nullptr;
        __try { player = ReadPlayerObj(base); } __except (EXCEPTION_EXECUTE_HANDLER) { return nullptr; }
        if (!player) return nullptr;

        MEMORY_BASIC_INFORMATION mbi;
        uintptr_t addr = 0x10000;
        const uintptr_t kMax = 0x7FFF0000;
        while (addr < kMax) {
            if (VirtualQuery(reinterpret_cast<void*>(addr), &mbi, sizeof(mbi)) == 0) break;
            uintptr_t next = reinterpret_cast<uintptr_t>(mbi.BaseAddress) + mbi.RegionSize;
            bool rw = (mbi.Protect == PAGE_READWRITE || mbi.Protect == PAGE_EXECUTE_READWRITE);
            if (mbi.State == MEM_COMMIT && rw && !(mbi.Protect & PAGE_GUARD)) {
                __try {
                    uintptr_t b = reinterpret_cast<uintptr_t>(mbi.BaseAddress);
                    uintptr_t e = next - 0x10; // need to read [p+8] within the region
                    for (uintptr_t p = b; p < e; p += 4) {
                        if (*reinterpret_cast<uintptr_t*>(p) != vtableVA) continue;
                        if (*reinterpret_cast<void**>(p + CMDINTERP_PLAYER_OFFSET) == player)
                            return reinterpret_cast<void*>(p);
                    }
                } __except (EXCEPTION_EXECUTE_HANDLER) { /* region torn mid-scan -- skip */ }
            }
            if (next <= addr) break; // guard against zero-size / wrap
            addr = next;
        }
        return nullptr;
    }

    // Drop every held/edge state that belonged to a now-gone character. Motions AND the
    // action edges (jump/attack/combat-toggle) must all clear: on logout AcBridge_ApplyInput
    // returns at the `!inst` guard BEFORE the stale/disabled ReleaseAllInput path, so this is
    // the only place these reset on a character change. We CANCEL (not fire) an armed attack
    // here -- the character it was armed on is gone, so firing would swing on the next one.
    void ClearCharacterState() {
        for (int i = 0; i < N_CMD; ++i) g_active[i] = false;
        g_jumpHeld = false;
        g_attackHeld = false;
        g_attackArmed = false;
        g_combatToggleHeld = false;
        g_sitHeld = false;
        g_sitLatched = false;  // stance resets with the new session (later-actions.md)
        g_animationEmoteChannel.Reset();
        g_magicCastChannel.Reset(); // re-latch the cast counter so a new character never
                                    // replays the previous session's last cast request
        g_spellSelectionChannel.Reset();
        g_favoriteCastChannel.Reset();
        g_sessionLogoffChannel.Reset(); // re-latch: the logoff that removed this character
                                        // must never replay onto the one that logs in next
        g_chatSeqInit = false;
        g_attackPowerSeqInit = false;
        // NOT AcBridge_ResetLoadGate() -- see EnsureInstance. This runs on BOTH the "character went
        // away" and the "a fresh one appeared" paths, and only the first may drop a hold.
    }

    // Cached, validated ACCmdInterp instance. When the cache is invalid (logout/
    // relogin) we drop it and clear the active set -- those motions belonged to a now-
    // gone character -- then rescan, but rate-limited so we never run a multi-megabyte
    // memory walk at render-frame rate while no instance exists.
    void* EnsureInstance(uintptr_t base) {
        if (ValidInstance(base, g_cmdInterp)) return g_cmdInterp;
        // The character GENUINELY went away: a teleport hold that belonged to it must not linger. This
        // is a best-effort EARLY notice only -- it cannot fire for a hold that began before the first
        // successful scan below, so the load gate also drops such a hold itself, on the confirmed
        // out-of-world boundary. Both are idempotent, and the gate's reset protects a withheld ack
        // from either of them (it runs before the gate's own tick, so that rule cannot live there).
        if (g_cmdInterp) { g_cmdInterp = nullptr; ClearCharacterState(); AcBridge_ResetLoadGate(); }
        DWORD now = GetTickCount();
        if ((now - g_lastScanTick) < SCAN_COOLDOWN_MS) return nullptr;
        g_lastScanTick = now;
        void* found = ScanForInstance(base);
        // A fresh character appeared -> clean edges, but do NOT reset the load gate: nothing stale can
        // belong to a character that just arrived, and this scan lands DURING login, where it would
        // destroy the entry hold the load gate has just legitimately begun at acclient's portal space.
        if (found) { g_cmdInterp = found; ClearCharacterState(); }
        return g_cmdInterp;
    }

    // Called by the guarded retail-input wrappers, after the retail call returns.
    void RecordPhysicsShadowInput(uintptr_t base, uint32_t kind, uint32_t command, bool down,
                                  float heading = 0.0f) {
        if (!AcBridge_PhysicsShadowEnabled()) {
            return;
        }
        const uintptr_t player = *reinterpret_cast<const uintptr_t*>(base + PLAYER_OBJ_RVA);
        if (player) {
            const uint32_t id = *reinterpret_cast<const uint32_t*>(player + 8); // LongHashData.id
            AcBridge_PhysicsShadowLocalInput({id, kind, command, down ? 1u : 0u, heading, 0, 0});
        }
    }

    // One guarded SetMotion call.
    void CallSetMotion(uintptr_t base, void* inst, uint32_t motion, int fOn) {
        SetMotionFn fn = reinterpret_cast<SetMotionFn>(base + SETMOTION_RVA);
        __try {
            fn(inst, motion, fOn);
            RecordPhysicsShadowInput(base, AC_PHYSICS_SHADOW_SET_MOTION, motion, fOn != 0);
        } __except (EXCEPTION_EXECUTE_HANDLER) { }
    }


    // WoW mouse-look: set the character's heading directly (1:1) and network it
    // (send_event=1). The player CPhysicsObj comes from the player_object global.
    void CallSetHeading(uintptr_t base, float degrees) {
        __try {
            void* player = *reinterpret_cast<void**>(base + PLAYER_OBJ_RVA);
            if (!player) return;
            SetHeadingFn fn = reinterpret_cast<SetHeadingFn>(base + SETHEADING_RVA);
            fn(player, degrees, 1);
            RecordPhysicsShadowInput(base, AC_PHYSICS_SHADOW_SET_HEADING, 0, true, degrees);
        } __except (EXCEPTION_EXECUTE_HANDLER) { }
    }

    // One guarded object command (verb = AcUseVerb). Runs on the main thread (we're
    // inside the EndScene hook). All verbs select first (retail parity; combat/UI
    // state) -- SELECT stops there and accepts iid 0 (deselect: click empty world);
    // USE adds ItemHolder::UseObject; EXAMINE adds ClientUISystem::ExamineObject (the
    // appraise request). The client + server handle everything past these calls,
    // including "too far away" (server-side move-to / chat error).
    void ApplyObjectCommand(uintptr_t base, uint32_t verb, uint32_t iid) {
        if (verb > AC_USE_VERB_EXAMINE) return; // unknown verb (corrupt/future writer): no-op,
                                                // don't fall through to a silent select
        if (verb != AC_USE_VERB_SELECT && iid == 0) return; // USE/EXAMINE need a target
        __try {
            AcBridge_SelectObject(base, iid);
            if (verb == AC_USE_VERB_USE) {
                reinterpret_cast<UseObjectFn>(base + ITEMHOLDER_USE_RVA)(iid, 0, 0);
                ClearUnownedTargetMode(base, iid);
            } else if (verb == AC_USE_VERB_EXAMINE) {
                void* ui = reinterpret_cast<GetUISystemFn>(base + GETUISYSTEM_RVA)();
                if (ui) reinterpret_cast<ExamineObjectFn>(base + EXAMINEOBJ_RVA)(ui, iid);
            }
        } __except (EXCEPTION_EXECUTE_HANDLER) { }
    }

    // Edge-triggered jump (verified live). On PRESS, CommenceJump() arms the autonomous
    // jump and starts the power-bar charge; on RELEASE, DoJump(1) executes it with the
    // built-up power (longer hold => higher hop, per the character's Jumping skill).
    // Direction / running-jump fall out of whatever motion is active when DoJump fires.
    // If the combat system isn't resolvable yet we DON'T latch the edge, so the press
    // retries next frame (a DoJump without a prior CommenceJump is a no-op).
    void ApplyJump(uintptr_t base, bool jumpNow) {
        if (jumpNow == g_jumpHeld) return;
        __try {
            GetCombatSysFn getcs = reinterpret_cast<GetCombatSysFn>(base + GETCOMBATSYS_RVA);
            void* cs = getcs();
            if (!cs) return;
            if (jumpNow) reinterpret_cast<CommenceJumpFn>(base + COMMENCEJUMP_RVA)(cs);
            else         reinterpret_cast<DoJumpFn>(base + DOJUMP_RVA)(cs, 1);
            g_jumpHeld = jumpNow;
            RecordPhysicsShadowInput(base, AC_PHYSICS_SHADOW_JUMP, 0, jumpNow);
        } __except (EXCEPTION_EXECUTE_HANDLER) { }
    }

    // The combat-system singleton (same one jump uses). POD return; caller guards faults.
    void* GetCombatSys(uintptr_t base) {
        __try { return reinterpret_cast<GetCombatSysFn>(base + GETCOMBATSYS_RVA)(); }
        __except (EXCEPTION_EXECUTE_HANDLER) { return nullptr; }
    }

    // Live combatMode (or -1 on fault): MELEE == COMBAT_MODE_MELEE.
    int ReadCombatMode(void* cs) {
        if (!cs) return -1;
        __try { return *reinterpret_cast<int*>(reinterpret_cast<uintptr_t>(cs) + COMBATMODE_OFF); }
        __except (EXCEPTION_EXECUTE_HANDLER) { return -1; }
    }

    // Fire (release) the armed attack, then clear the armed state. Power: an explicit
    // Retail height-button release. The -1.0f sentinel delegates the effective power to
    // ClientCombatSystem: max(live charge, desired slider), plus its native repeat rules.
    void FireArmedAttack(uintptr_t base, void* cs) {
        if (!cs) { g_attackArmed = false; return; }
        __try { reinterpret_cast<EndAtkReqFn>(base + ENDATKREQ_RVA)(cs, g_attackHeight, -1.0f); }
        __except (EXCEPTION_EXECUTE_HANDLER) { }
        g_attackArmed = false;
    }

    void ApplyDesiredAttackPower(uintptr_t base, float power) {
        if (!(power >= 0.0f && power <= 1.0f)) return; // finite range check; rejects NaN
        void* cs = GetCombatSys(base);
        if (!cs) return;
        __try {
            *reinterpret_cast<float*>(reinterpret_cast<uintptr_t>(cs) + DESIRED_POWER_OFF) = power;
            reinterpret_cast<DesiredPowerChangedFn>(base + POWER_CHANGED_RVA)(power);
        } __except (EXCEPTION_EXECUTE_HANDLER) { }
    }

    // Edge-triggered retail height control against the currently selected target. The
    // action-bar is only interactive in settled melee/missile, so this does not choose or
    // change combat mode. Holding may charge beyond the desired slider.
    void ApplyAttack(uintptr_t base, bool attackNow, int height) {
        void* cs = GetCombatSys(base);
        if (!cs) return;  // no combat system yet -- retry next frame (edge state unchanged)
        if (attackNow) {
            if (!g_attackHeld) {
                g_attackHeld = true;
                g_attackArmed = false;
            }
            const int mode = ReadCombatMode(cs);
            if (!g_attackArmed && (mode == COMBAT_MODE_MELEE || mode == COMBAT_MODE_MISSILE)) {
                g_attackHeight = height;
                __try { reinterpret_cast<SetAtkHeightFn>(base + SETATKHEIGHT_RVA)(cs, height); }
                __except (EXCEPTION_EXECUTE_HANDLER) { }
                g_attackArmed = true;
            }
        } else if (g_attackHeld) {  // falling edge: release
            g_attackHeld = false;
            if (g_attackArmed) FireArmedAttack(base, cs);
        }
    }

    // Edge-triggered combat/peace toggle (fires on press). Draw or sheathe the weapon.
    void ApplyCombatToggle(uintptr_t base, bool toggleNow) {
        if (toggleNow == g_combatToggleHeld) return;
        g_combatToggleHeld = toggleNow;
        if (!toggleNow) return;  // act on the rising edge only
        void* cs = GetCombatSys(base);
        if (!cs) return;
        __try { reinterpret_cast<ToggleCombatFn>(base + TOGGLECOMBAT_RVA)(cs); }
        __except (EXCEPTION_EXECUTE_HANDLER) { }
    }

    // Edge-triggered sit toggle (later-actions.md, live-verified). `moving` clears the
    // latch first: locomotion overrides sit and the client returns to Ready when it
    // stops, so we drop our sit belief and NEVER auto-re-sit after movement. On the
    // rising edge of the sit button: if we believe we are sitting, issue the Ready
    // stance to stand; otherwise issue the sit stance to sit. Leaving sit NEVER uses a
    // sit-OFF -- fOn=0 on MOTION_SIT does not stand (item 3). One ON call sustains sit.
    void ApplySit(uintptr_t base, void* inst, bool sitNow, bool moving) {
        if (moving) g_sitLatched = false;  // locomotion cancels the sit latch
        if (sitNow == g_sitHeld) return;   // no edge
        g_sitHeld = sitNow;
        if (!sitNow) return;               // act on the rising edge only (press = toggle)
        if (moving) return;                // movement owns the stance: consume the press but
                                           // don't sit mid-move, and leave the latch cleared
                                           // (so the belief never desyncs from a moving char)
        if (g_sitLatched) {
            CallSetMotion(base, inst, MOTION_READY, 1); // leave sit -> stand
            g_sitLatched = false;
        } else {
            CallSetMotion(base, inst, MOTION_SIT, 1);   // enter sit
            g_sitLatched = true;
        }
    }

    // Dedicated one-shot action channel. No OFF/Ready call and no active-state
    // tracking: verified KEY emotes self-drain while the sustained stance stays Ready.
    void ApplyAnimationEmote(uintptr_t base, void* inst, uint32_t motion) {
        if (!AcBridge_IsValidAnimationEmote(motion)) return;
        CallSetMotion(base, inst, motion, 1);
    }

    // Dedicated one-shot magic-cast channel (v26; re/offsets/magic-cast.md, live-verified
    // 2026-07-11). Call the client's OWN ClientMagicSystem::CastSpell exactly as the
    // spellbook UI does. We drive NEITHER the raw targeted/untargeted packet leaves NOR
    // m_cBusy: CastSpell -> FreeHandsAndCastSpell opens the busy counter and the server's
    // UseDone (0x1C7) closes it, so the counter self-balances for accepted AND refused
    // casts with no accumulation over repeats. An unknown spell id no-ops silently inside
    // CastSpell (no order leaves the client), so nonzero ids are passed straight through
    // and the client validates existence. targetIsSelected mirrors the live selection so a
    // genuinely targeted cast resolves against it; self-targeted and untargeted spells
    // ignore the flag (the proven self-buff path is unaffected). No busy balancing here:
    // the server owns the close (magic-cast.md "safe entrypoint / balancing rule").
    void ApplyMagicCast(uintptr_t base, uint32_t spell_id) {
        if (spell_id == 0) return; // defense in depth: the channel already rejects zero
        int targetIsSelected = 0;
        __try {
            uint32_t selected = *reinterpret_cast<uint32_t*>(base + SELECTEDOBJ_ID_RVA);
            targetIsSelected = selected != 0 ? 1 : 0;
        } __except (EXCEPTION_EXECUTE_HANDLER) { targetIsSelected = 0; }
        __try {
            reinterpret_cast<CastSpellFn>(base + CASTSPELL_RVA)(spell_id, targetIsSelected);
        } __except (EXCEPTION_EXECUTE_HANDLER) { }
    }

    void ApplyChatCommand(uintptr_t base, const char* command) {
        // v110 (#2096): up to AC_CHAT_COMMAND_MAX - 1 UTF-8 bytes; empty, unterminated and
        // invalid UTF-8 commands are refused. Static: only the client thread sends chat, and a
        // 4 KB UTF-16 buffer is kept off that thread's stack.
        static uint16_t wide[AcChatCommandWire::WideCapacity];
        if (AcChatCommandWire::ToWide(command, wide) == 0) return;
        uint32_t pstring = 0;
        bool constructed = false;
        __try {
            void* communication = reinterpret_cast<GetCommunicationFn>(base + GETCOMM_RVA)();
            if (!communication) return;
            reinterpret_cast<PStringWideCtorFn>(base + PSTR_WIDE_CTOR_RVA)(
                &pstring, reinterpret_cast<const wchar_t*>(wide));
            constructed = true;
            reinterpret_cast<OnChatCommandFn>(base + ONCHATCOMMAND_RVA)(communication, &pstring, 0);
        } __except (EXCEPTION_EXECUTE_HANDLER) { }
        if (constructed) {
            __try {
                reinterpret_cast<PStringWideDtorFn>(base + PSTR_WIDE_DTOR_RVA)(&pstring);
            } __except (EXCEPTION_EXECUTE_HANDLER) { }
        }
    }

    // Return the player to CHARACTER SELECT through the client's own deferred logoff, which is
    // what the retail UI and the idle timer both do -- the bridge only asks; CPlayerSystem::UseTime
    // runs the teardown on a later client tick. Skipped when a logoff is already pending, so a
    // repeated chord cannot stack duplicate "Logging off...\n" notices. immediate is always 0:
    // the true branch takes the ExecuteLogOff shortcut, which is not the retail gesture.
    void ApplyLogoff(uintptr_t base) {
        __try {
            void* player_system = *reinterpret_cast<void**>(base + PLAYER_SYSTEM_RVA);
            if (!player_system) return;
            uint8_t* logging_off = reinterpret_cast<uint8_t*>(
                reinterpret_cast<uintptr_t>(player_system) + PS_LOGGINGOFF_OFF);
            if (*logging_off) return; // already logging off -- nothing to ask for
            reinterpret_cast<LogOffCharacterFn>(base + LOGOFFCHAR_RVA)(player_system, 0);
        } __except (EXCEPTION_EXECUTE_HANDLER) { }
    }

    // Run/walk mode. AC's RAW forward_command is ALWAYS WalkForward; the interpreter promotes it to
    // RunForward (and scales the speed by the character's run-rate) when the run HOLDKEY is set --
    // CMotionInterp::apply_run_to_command, gated on raw_state.current_holdkey == HoldKey_Run
    // (static analysis). So walk vs run is the holdkey, not the motion id, and mattekar must drive it
    // to make walk-mode engage (else a stale run-holdkey promotes every WalkForward -> walk renders as
    // run and the walk<->run gait transition never fires).
    //
    // We set it via the client's OWN CMotionInterp::set_hold_run (below), NOT a raw memory poke: it
    // also calls apply_current_movement, re-applying the current movement in place so the promotion
    // and the ACCmdInterp command tracking stay CONSISTENT (a raw poke desynced them and left run
    // unable to stop). This is exactly what the retail "Run as Default Movement" option does
    // (ACCmdInterp::RecvNotice_PlayerOptionChanged -> set_hold_run).
    const uint32_t MI_PHYS_OBJ_OFF   = 8;   // CMotionInterp.physics_obj (self-reference validation)
    const uint32_t P_MOVEMENT_MGR    = 196; // CPhysicsObj.movement_manager
    const uint32_t MM_MOTION_INTERP  = 0;   // MovementManager.motion_interpreter (no vptr; field 0)
    // CMotionInterp::set_hold_run(this, int run, int apply) @ VA 0x529780 (RVA 0x129780). Prologue
    // verified live: `56 8b 74 24 08 33 c0 85 f6 0f 94 c0` (push esi; mov esi,[esp+8]; xor eax,eax;
    // test esi,esi; sete al) matches the function's `(run == 0)` test. (SetHoldKey@0x5297C0's
    // `8b 41 18` = mov eax,[ecx+0x18] also confirms current_holdkey @ CMotionInterp+24.)
    const uint32_t SETHOLDRUN_RVA = 0x129780;
    typedef void(__thiscall* SetHoldRunFn)(void* self, int run, int apply);

    // Validated player CMotionInterp* (or 0). Navigation mirrors object_walk.cpp's read path:
    // ACCmdInterp+8 == player CPhysicsObj; CPhysicsObj+196 -> MovementManager; +0 -> CMotionInterp;
    // CMotionInterp+8 must self-reference the player. POD reads; caller-guarded siblings.
    uintptr_t GetMotionInterp(void* inst) {
        __try {
            uintptr_t player = reinterpret_cast<uintptr_t>(
                *reinterpret_cast<void**>(reinterpret_cast<uintptr_t>(inst) + CMDINTERP_PLAYER_OFFSET));
            if (!player) return 0;
            uintptr_t mm = *reinterpret_cast<uint32_t*>(player + P_MOVEMENT_MGR);
            if (!mm) return 0;
            uintptr_t mi = *reinterpret_cast<uint32_t*>(mm + MM_MOTION_INTERP);
            if (!mi) return 0;
            if (*reinterpret_cast<uint32_t*>(mi + MI_PHYS_OBJ_OFF) != player) return 0; // self-ref
            return mi;
        } __except (EXCEPTION_EXECUTE_HANDLER) { return 0; }
    }

    // Match the interpreter's run mode to AC_IN_RUN via the client's own set_hold_run. It no-ops
    // internally when already in the requested mode, so it is safe to call every input frame. Main
    // thread only (we're inside the EndScene hook) -- same as SetMotion.
    void ApplyRunMode(uintptr_t base, void* inst, bool run) {
        uintptr_t mi = GetMotionInterp(inst);
        if (!mi) return;
        __try {
            SetHoldRunFn fn = reinterpret_cast<SetHoldRunFn>(base + SETHOLDRUN_RVA);
            fn(reinterpret_cast<void*>(mi), run ? 1 : 0, 1); // set holdkey + apply_current_movement
            RecordPhysicsShadowInput(base, AC_PHYSICS_SHADOW_HOLD_RUN, 0, run);
        } __except (EXCEPTION_EXECUTE_HANDLER) { }
    }
}

void AcBridge_SelectObject(uintptr_t base, uint32_t iid) {
    reinterpret_cast<SetSelectedObjFn>(base + SETSELECTEDOBJ_RVA)(iid, 0);
}

// #531: post a set-combat-mode request from ANY thread (frida calls this). Trivial and
// exception-free (interlocked 64-bit publishes), so the frida NativeFunction wrapper around
// THIS call cannot abort. seq+mode are packed into one word so the render tick reads them
// atomically as a pair; the CAS loop serializes concurrent writers. Returns the seq it
// published so the caller can wait for the render tick to apply THIS request.
extern "C" __declspec(dllexport) unsigned int AcBridge_RequestSetCombatMode(int mode) {
    // Seed with an ATOMIC read (a plain 64-bit load is not atomic on x86), and carry each
    // failed CAS's observed value forward -- no re-read, no livelock under contention.
    __int64 cur = _InterlockedCompareExchange64(&g_setModeReq, 0, 0);
    for (;;) {
        const unsigned int seq =
            static_cast<unsigned int>(static_cast<unsigned __int64>(cur) >> 32) + 1u;
        // Pack entirely in UNSIGNED space, then reinterpret the bit pattern as __int64 -- shifting a
        // signed value into/through the sign bit is UB, and seq wraps at 2^32 by design.
        const __int64 next = static_cast<__int64>(
            (static_cast<unsigned __int64>(seq) << 32) | static_cast<unsigned int>(mode));
        const __int64 prev = _InterlockedCompareExchange64(&g_setModeReq, next, cur);
        if (prev == cur) return seq;
        cur = prev;
    }
}

// #531: is serial number `a` strictly NEWER than `b` under 32-bit serial-number arithmetic
// (RFC 1982)? The dispatch sequence only ever moves forward in small steps, so this treats the
// 2^32 wrap correctly with NO signed comparison or signed overflow: `a` is newer iff it is 1..2^31-1
// ahead of `b` modulo 2^32. (a==b -> false.)
static inline bool SeqNewer(unsigned int a, unsigned int b) {
    return static_cast<unsigned int>(a - b) - 1u < 0x7fffffffu;  // 0 < (a-b) mod 2^32 < 2^31
}

// #531: advance the dispatch marker FORWARD ONLY (monotonic), atomically, and report whether THIS
// call claimed `seq`. seq grows monotonically from the CAS publisher (RequestSetCombatMode), so an
// OLDER render tick that snapshotted an earlier seq must never store its value back over a newer
// cancel/dispatch -- else the newer request would be re-seen as unapplied and dispatched after it
// was canceled or already handled. A CAS loop that only ever moves the marker to a strictly-newer
// seq makes every writer (tick, drop, cancel) safe against each other with no lost update. Returns
// true only if this call moved the marker to `seq` (i.e. `seq` was newer and we won the CAS); false
// if `seq` was already applied/superseded/canceled -- the tick uses that to decide whether to apply.
static bool AdvanceSetModeApplied(unsigned int seq) {
    for (;;) {
        const LONG curRaw = g_setModeApplied;
        if (!SeqNewer(seq, static_cast<unsigned int>(curRaw))) return false;  // not newer -> nothing to claim
        if (InterlockedCompareExchange(&g_setModeApplied, static_cast<LONG>(seq), curRaw) == curRaw)
            return true;                            // we claimed seq
        // lost the CAS to a concurrent writer -> reload and re-evaluate
    }
}

// #531: cancel a SPECIFIC posted request (the seq returned by AcBridge_RequestSetCombatMode) WITHOUT
// applying it -- mark it dispatched so no later render tick or world-entry can apply it. Cancels ONLY
// if `seq` is still the latest posted request: if a NEWER request has since been posted, this is a
// no-op, so a timed-out caller can never cancel a newer writer's request. Works from any thread and
// needs NO render tick. The monotonic advance composes safely with the tick's own marker writes
// (bounded: at most a request the tick has already CLAIMED this frame still applies).
extern "C" __declspec(dllexport) void AcBridge_CancelSetCombatMode(unsigned int seq) {
    const __int64 req = _InterlockedCompareExchange64(&g_setModeReq, 0, 0);
    const unsigned int curSeq = static_cast<unsigned int>(static_cast<unsigned __int64>(req) >> 32);
    if (curSeq != seq) return;                      // superseded by a newer request -> do not cancel it
    AdvanceSetModeApplied(seq);
}

// #531: apply the latest set-combat-mode request NATIVELY on the render thread (call every
// frame from the DoFrameSleep hook -- HookedFrameSleep in present_hook.cpp, NOT the EndScene
// hook -- UNCONDITIONAL of the UE input-enabled gate so MCP-only use works). Runs SetCombatMode
// the same way ac.Combat.Toggle runs ToggleCombatMode.
//
// The call site (DoFrameSleep) is off the EndScene stack ON PURPOSE: when cast.js's frida
// EndScene pump is resident, the bridge's EndScene frame runs INSIDE cast.js's fOrigEndScene
// NativeFunction -- i.e. under frida's exceptor -- so a SetCombatMode driven from there would be
// aborted on a benign first-chance exception. Driving it from DoFrameSleep avoids that entirely.
// SetCombatMode sets the mode synchronously, but a benign first-chance exception in its later
// sound/cursor work can be intercepted by that exceptor, which unwinds the frame at a point we
// do not control. So:
//   * NO persistent in-flight flag: a flag reset after the call would be STRANDED (left set)
//     when the exceptor unwinds past its reset, wedging every later tick. The dispatch marker
//     g_setModeApplied, CLAIMED (advanced) BEFORE the call, is the only guard -- it also makes a
//     same-request nested-present re-entry (#453) no-op (claim fails, seq no longer newer) and
//     stops an aborted call being retried by the tick. Two set_combat_mode requests cannot overlap
//     (MCP calls serialize), so a nested present can never carry a genuinely NEW seq to recurse on.
//   * completion is NOT acked from here (an ack after the call would be lost on an abort). The
//     frida set_combat_mode path confirms the outcome by reading the CLIENT's own combatMode
//     and re-posts if an aborted call left the mode unchanged.
void AcBridge_SetCombatModeTick() {
    const __int64 req = _InterlockedCompareExchange64(&g_setModeReq, 0, 0); // atomic snapshot
    const unsigned int seq = static_cast<unsigned int>(static_cast<unsigned __int64>(req) >> 32);
    if (!SeqNewer(seq, static_cast<unsigned int>(g_setModeApplied))) return;  // nothing new / already
                                                  // applied / superseded / canceled (marker past us)
    uintptr_t base = ModBase();
    void* cs = GetCombatSys(base);
    if (!cs) { AdvanceSetModeApplied(seq); return; } // not in-world: DROP the request (consume without
                                                  // applying) so one posted while out-of-world can
                                                  // never apply later on world entry (#531 fVI). The
                                                  // frida set_combat_mode path re-posts while it
                                                  // polls, so a client that becomes ready within the
                                                  // window still gets a fresh request applied.
    const int mode = static_cast<int>(static_cast<unsigned int>(req));
    // Claim the seq BEFORE the call (monotonic dispatch-once). If a cancel/newer request advanced
    // the marker past us between the guard above and here, the claim FAILS -- so a cancel is a hard
    // barrier for any tick that has not yet claimed: we return without applying. (The only request
    // that can still land after a cancel is one this tick already claimed, i.e. is mid-call on --
    // that single in-flight application is the documented, unavoidable bound.)
    if (!AdvanceSetModeApplied(seq)) return;
    __try {
        reinterpret_cast<SetCombatModeFn>(base + SETCOMBATMODE_RVA)(cs, mode, 1);
    } __except (EXCEPTION_EXECUTE_HANDLER) { }
}

void AcBridge_ReleaseAllInput() {
    uintptr_t base = ModBase();
    if (!base) {
        for (int i = 0; i < N_CMD; ++i) g_active[i] = false;
        g_sitLatched = false; g_sitHeld = false;
        return;
    }
    if (ValidInstance(base, g_cmdInterp)) {
        for (int i = 0; i < N_CMD; ++i)
            if (g_active[i]) CallSetMotion(base, g_cmdInterp, kCmd[i], 0);
        // Sit: if we believe the character is sitting, force the neutral Ready stance so
        // an interruption (UE stale/disabled, focus loss, or eject) always leaves them
        // standing -- never a sit-OFF, which does not stand (later-actions.md). Latched
        // so it fires once, not every stale frame.
        if (g_sitLatched) CallSetMotion(base, g_cmdInterp, MOTION_READY, 1);
    }
    for (int i = 0; i < N_CMD; ++i) g_active[i] = false;
    g_sitLatched = false;
    g_sitHeld = false;  // edge state; re-arms on the next press
    // Complete any in-progress jump charge (CommenceJump'd, not yet released) so it can't
    // be left armed forever. An interruption -- UE stale/disabled, focus loss, or bridge
    // eject -- thus COMPLETES the jump (one hop) rather than leaving the client's power bar
    // stuck charging. Consistent with the normal key-up release, which also fires DoJump.
    if (g_jumpHeld) {
        __try {
            void* cs = reinterpret_cast<GetCombatSysFn>(base + GETCOMBATSYS_RVA)();
            if (cs) {
                reinterpret_cast<DoJumpFn>(base + DOJUMP_RVA)(cs, 1);
                RecordPhysicsShadowInput(base, AC_PHYSICS_SHADOW_JUMP, 0, false);
            }
        } __except (EXCEPTION_EXECUTE_HANDLER) { }
    }
    g_jumpHeld = false;

    // Complete any armed-but-unreleased attack (interruption -> UE stale/disabled, focus
    // loss, or eject) so the client's attack request isn't left hanging, mirroring the jump
    // completion above. If it was armed but never fired, release it now at the charged power.
    if (g_attackArmed) FireArmedAttack(base, GetCombatSys(base));
    g_attackHeld = false;
    g_combatToggleHeld = false;  // edge state; re-arms on the next press
}

void AcBridge_ApplyInput(AcBridgeShared* shared) {
    if (!shared) return;
    uintptr_t base = ModBase();
    if (!base) return;

    // ADR 0017 P0 mailbox/result state machine. Runs on the same client main
    // thread as future native item dispatch, independently of UE movement input.
    AcBridge_TickInventoryOperations(shared);
    AcBridge_TickCrafting(shared);

    // Heartbeat: track the last seq change; treat input as stale if UE stops writing.
    DWORD now = GetTickCount();
    uint32_t seq = shared->input.seq;
    if (seq != g_lastSeq) { g_lastSeq = seq; g_lastSeqTick = now; }
    bool enabled = (shared->input.flags & AC_INPUT_ENABLED) != 0;
    bool stale = (now - g_lastSeqTick) > STALE_MS;

    void* inst = EnsureInstance(base);
    if (!inst) return; // no character / instance not found yet

    // Latch independently of heartbeat/enabled state. This consumes stale shared
    // memory on attach/login and consumes commands written while input is disabled.
    uint32_t animationEmote = g_animationEmoteChannel.Consume(
        shared->input.animation_emote_seq, shared->input.animation_emote, enabled && !stale);
    // One-shot spell cast (v26): same latch-on-attach / dispatch-once-per-change policy as
    // the emote channel, so a stale cast_seq present at attach or a request written while
    // input was disabled never replays. The counter is consumed here (edge-detected) even
    // when disabled; the actual CastSpell only fires below, once past the enabled gate.
    // v34 publishes each spell payload + sequence as one aligned 64-bit value. Snapshot
    // atomically so argument evaluation order and a concurrent UE write cannot mix pairs.
    const uint64_t castRequest = static_cast<uint64_t>(_InterlockedCompareExchange64(
        reinterpret_cast<volatile __int64*>(&shared->input.spell_id), 0, 0));
    const uint64_t selectionRequest = static_cast<uint64_t>(_InterlockedCompareExchange64(
        reinterpret_cast<volatile __int64*>(&shared->input.selected_spell_id), 0, 0));
    const uint64_t favoriteCastRequest = static_cast<uint64_t>(_InterlockedCompareExchange64(
        reinterpret_cast<volatile __int64*>(&shared->input.favorite_cast_spell_id), 0, 0));
    const uint64_t attackPowerRequest = static_cast<uint64_t>(_InterlockedCompareExchange64(
        reinterpret_cast<volatile __int64*>(&shared->input.desired_attack_power), 0, 0));
    uint32_t spellCast = g_magicCastChannel.Consume(
        static_cast<uint32_t>(castRequest >> 32), static_cast<uint32_t>(castRequest),
        enabled && !stale);
    uint32_t spellSelection = g_spellSelectionChannel.Consume(
        static_cast<uint32_t>(selectionRequest >> 32), static_cast<uint32_t>(selectionRequest),
        enabled && !stale);
    uint32_t favoriteCast = g_favoriteCastChannel.Consume(
        static_cast<uint32_t>(favoriteCastRequest >> 32),
        static_cast<uint32_t>(favoriteCastRequest), enabled && !stale);
    bool dispatchAttackPower = false;
    const uint32_t attackPowerSeq = static_cast<uint32_t>(attackPowerRequest >> 32);
    if (!g_attackPowerSeqInit) {
        g_lastAttackPowerSeq = attackPowerSeq;
        g_attackPowerSeqInit = true;
    } else if (attackPowerSeq != g_lastAttackPowerSeq) {
        g_lastAttackPowerSeq = attackPowerSeq;
        dispatchAttackPower = enabled && !stale;
    }
    // One-shot session logoff (v54). Payload-free, so the counter alone is the request. Same
    // latch-on-attach policy as the channels above: consumed here even while disabled/stale so
    // a chord pressed with input off is dropped rather than replayed on the next enabled frame.
    const bool dispatchLogoff = g_sessionLogoffChannel.Consume(
        shared->input.logoff_seq, enabled && !stale);
    bool dispatchChat = false;
    const uint32_t chatSeq = shared->input.chat_command_seq;
    if (!g_chatSeqInit)
    {
        g_lastChatSeq = chatSeq;
        g_chatSeqInit = true;
    }
    else if (chatSeq != g_lastChatSeq)
    {
        g_lastChatSeq = chatSeq;
        dispatchChat = enabled && !stale;
    }

    if (!enabled || stale) { AcBridge_ReleaseAllInput(); return; }

    if (dispatchAttackPower) {
        const uint32_t bits = static_cast<uint32_t>(attackPowerRequest);
        float power = 0.0f;
        memcpy(&power, &bits, sizeof(power));
        ApplyDesiredAttackPower(base, power);
    }

    if (animationEmote != 0)
        ApplyAnimationEmote(base, inst, animationEmote);
    if (spellSelection != 0)
        AcBridge_SelectFavoriteSpell(spellSelection);
    // This correlated lane is deliberately fail-closed: stale UE state, a tab change, or
    // any native panel/list validation failure suppresses the cast for this same request.
    DispatchFavoriteSpellCast(favoriteCast, AcBridge_SelectFavoriteSpell,
        [base](uint32_t spellId) { ApplyMagicCast(base, spellId); });
    // Dispatch exactly once per new cast_seq, on this main-thread (EndScene) path. inst
    // being valid means a character is in-world (CastSpell needs the magic-system singleton
    // + player); CastSpell resolves and sends, and self-balances the busy counter.
    if (spellCast != 0)
        ApplyMagicCast(base, spellCast);
    if (dispatchChat)
        ApplyChatCommand(base, shared->input.chat_command);

    // Forward is ALWAYS the raw WalkForward motion; set_hold_run (in ApplyRunMode) promotes it to
    // RunForward WITH the run-rate speed scale when running -- mirroring the client, whose raw
    // forward_command is always WalkForward. Driving the run holdkey through the client's own
    // set_hold_run (which re-applies the current movement in place) keeps the promotion consistent, so
    // run<->walk switches smoothly AND the run stops cleanly (a raw RunForward would skip the speed
    // scale, and a raw holdkey poke desynced the stop). Backward/strafes/turns keep their single motion
    // id, but the run holdkey ALSO run-scales them via apply_run_to_command (turn x1.5, strafe/back
    // x run-rate) -- retail-faithful for "Run as Default", so walk-mode (Shift) slows them too.
    uint32_t b = shared->input.buttons; // single atomic 32-bit read
    bool run = (b & AC_IN_RUN) != 0;
    bool desired[N_CMD] = {
        (b & AC_IN_FORWARD)      != 0,    // WalkForward (raw; run holdkey promotes -> RunForward + scale)
        false,                            // RunForward: never sent directly (the run holdkey drives it)
        (b & AC_IN_BACKWARD)     != 0,    // WalkBackwards
        (b & AC_IN_TURN_LEFT)    != 0,    // TurnLeft
        (b & AC_IN_TURN_RIGHT)   != 0,    // TurnRight
        (b & AC_IN_STRAFE_LEFT)  != 0,    // StrafeLeft
        (b & AC_IN_STRAFE_RIGHT) != 0,    // StrafeRight
    };
    // Drive g_active[] toward desired[], issuing SetMotion only on changes, with the run mode set
    // between the releases and the presses (input_motion_policy.h, #3948).
    AcInputApplyMotionFrame(g_active, desired, run,
        [base, inst](int i, bool on) { CallSetMotion(base, inst, kCmd[i], on ? 1 : 0); },
        [base, inst](bool on) { ApplyRunMode(base, inst, on); });

    // WoW mouse-look: while the right mouse is held, UE owns the camera and spins the
    // character by setting its heading directly (UE already remapped A/D to strafe).
    // set_heading networks the change (send_event=1), so only call it when the heading
    // actually moved -- otherwise we'd spam the server an unchanged heading every frame.
    if (shared->input.flags & AC_INPUT_MOUSELOOK) {
        float h = shared->input.desired_heading;
        float d = h - g_lastHeading; if (d < 0.0f) d = -d;
        if (!g_headingValid || d > 0.05f) {
            CallSetHeading(base, h);
            g_lastHeading = h; g_headingValid = true;
        }
    } else {
        g_headingValid = false; // re-send on the next mouse-look entry
    }

    // Jump: edge-triggered off AC_IN_JUMP (CommenceJump on press, DoJump on release).
    ApplyJump(base, (b & AC_IN_JUMP) != 0);

    // Retail melee/missile height press/release on the selected target + combat/peace toggle.
    int atkHeight = (int)shared->input.attack_height;
    if (atkHeight < AC_ATK_HEIGHT_HIGH || atkHeight > AC_ATK_HEIGHT_LOW) atkHeight = AC_ATK_HEIGHT_MEDIUM;
    ApplyAttack(base, (b & AC_IN_ATTACK) != 0, atkHeight);
    ApplyCombatToggle(base, (b & AC_IN_COMBAT_TOGGLE) != 0);

    // Sit: edge-triggered toggle. Any locomotion this frame cancels the sit latch, so
    // the character never auto-re-sits after moving (later-actions.md). Uses the same
    // validated ACCmdInterp instance + main-thread (EndScene) path as locomotion.
    bool moving = (b & (AC_IN_FORWARD | AC_IN_BACKWARD | AC_IN_TURN_LEFT | AC_IN_TURN_RIGHT
                        | AC_IN_STRAFE_LEFT | AC_IN_STRAFE_RIGHT)) != 0;
    ApplySit(base, inst, (b & AC_IN_SIT) != 0, moving);

    // One-shot object command (use/select/examine): edge-detect use_seq. The first
    // observation only latches the counter (a re-inject mid-session must not replay the
    // last click); each subsequent change fires exactly one command for the verb+iid
    // written before the bump (TSO ordering, see AcBridge_RequestObjectCommand). Rapid
    // double-issues coalesce to the newest verb+iid -- fine (a select immediately
    // followed by its double-click's use collapses to the use, which selects anyway).
    uint32_t useSeq = shared->input.use_seq;
    if (!g_useSeqInit) {
        g_lastUseSeq = useSeq;
        g_useSeqInit = true;
    } else if (useSeq != g_lastUseSeq) {
        g_lastUseSeq = useSeq;
        ApplyObjectCommand(base, shared->input.use_verb, shared->input.use_object_iid);
    }

    // Session logoff last: this frame's other intents still apply normally (the client's
    // logoff is deferred to a later CPlayerSystem::UseTime tick, so nothing here is racing
    // it), and held motions are dropped by ClearCharacterState when the instance goes away
    // -- the same path any server-initiated logoff already takes.
    if (dispatchLogoff) ApplyLogoff(base);
}

// ============================================================================
// MCP-owned in-world action mailbox (ADR 0043, protocol v90).
//
// The block above (AcBridge_ApplyInput) is the UE product path: its one-shot
// channels only fire under the enabled+heartbeat gate, which is always closed
// headless (no UE). This consumer is the SECOND owner of the same client calls
// for MCP-driven agents: it runs on the same EndScene tick but INDEPENDENTLY of
// that gate, dispatching to the very wrappers above (ApplyObjectCommand,
// ApplyMagicCast, ApplyChatCommand, the g_setModeReq combat path, ApplyLogoff)
// plus the ported capture/lighting modules, then echoes a terminal result. One
// action is outstanding at a time; see the AcActionExtension contract comment in
// shared/include/ac_bridge_protocol.h for the seqlock discipline.
namespace {
    uint32_t g_actionLastPublish = 0;
    volatile LONG g_actionCapturePending = 0; // ADR 0044: a CAPTURE_FRAME is published and awaits an EndScene
    bool     g_actionInit = false;

    void* GetCommunication(uintptr_t base) {
        __try { return reinterpret_cast<GetCommunicationFn>(base + GETCOMM_RVA)(); }
        __except (EXCEPTION_EXECUTE_HANDLER) { return nullptr; }
    }
    uint32_t ReadSelectedObj(uintptr_t base) {
        __try { return *reinterpret_cast<uint32_t*>(base + SELECTEDOBJ_ID_RVA); }
        __except (EXCEPTION_EXECUTE_HANDLER) { return 0; }
    }
    bool PlayerSystemReady(uintptr_t base) {
        __try { return *reinterpret_cast<void**>(base + PLAYER_SYSTEM_RVA) != nullptr; }
        __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
    }

    void SetResult(AcActionOperationResult* out, uint32_t terminal, uint32_t err) {
        out->terminal_state = terminal;
        out->error_code = err;
    }

    // Dispatch one snapshotted request to the client and fill `out`. POD-only (safe
    // to run inside the caller's __try). Each client call is itself guarded.
    void DispatchAction(const AcActionOperationMailbox& r, IDirect3DDevice9* dev,
                        AcActionOperationResult* out) {
        const uintptr_t base = ModBase();
        out->operation = r.operation;
        if (!base) { SetResult(out, AC_ACTION_TERMINAL_UNAVAILABLE, AC_ACTION_ERROR_NOT_IN_WORLD); return; }

        switch (r.operation) {
        case AC_ACTION_OP_SELECT:
        case AC_ACTION_OP_USE:
        case AC_ACTION_OP_EXAMINE: {
            if (!EnsureInstance(base)) { SetResult(out, AC_ACTION_TERMINAL_UNAVAILABLE, AC_ACTION_ERROR_NOT_IN_WORLD); return; }
            const uint32_t verb = (r.operation == AC_ACTION_OP_USE)     ? AC_USE_VERB_USE
                                : (r.operation == AC_ACTION_OP_EXAMINE) ? AC_USE_VERB_EXAMINE
                                                                        : AC_USE_VERB_SELECT;
            if (verb != AC_USE_VERB_SELECT && r.object_iid == 0) {
                SetResult(out, AC_ACTION_TERMINAL_INVALID_REQUEST, AC_ACTION_ERROR_OBJECT_NOT_RESOLVED); return;
            }
            ApplyObjectCommand(base, verb, r.object_iid);
            if (verb == AC_USE_VERB_EXAMINE) AcBridge_NoteMcpAppraisalTargetUse();
            const uint32_t selected = ReadSelectedObj(base);
            out->native_result = selected;
            out->detail_a = selected;
            if (verb == AC_USE_VERB_SELECT && r.object_iid == 0) { // deselect (click empty world)
                SetResult(out, AC_ACTION_TERMINAL_SUCCEEDED, AC_ACTION_ERROR_NONE); return;
            }
            if (selected != r.object_iid) { SetResult(out, AC_ACTION_TERMINAL_REJECTED, AC_ACTION_ERROR_OBJECT_NOT_RESOLVED); return; }
            SetResult(out, AC_ACTION_TERMINAL_SUCCEEDED, AC_ACTION_ERROR_NONE);
            return;
        }
        case AC_ACTION_OP_CAST_SPELL: {
            if (!EnsureInstance(base)) { SetResult(out, AC_ACTION_TERMINAL_UNAVAILABLE, AC_ACTION_ERROR_NOT_IN_WORLD); return; }
            if (r.spell_id == 0) { SetResult(out, AC_ACTION_TERMINAL_INVALID_REQUEST, AC_ACTION_ERROR_INVALID_OPERATION); return; }
            if (r.flags & AC_ACTION_FLAG_TARGETED) {
                if (r.object_iid == 0) { SetResult(out, AC_ACTION_TERMINAL_INVALID_REQUEST, AC_ACTION_ERROR_OBJECT_NOT_RESOLVED); return; }
                ApplyObjectCommand(base, AC_USE_VERB_SELECT, r.object_iid);
                const uint32_t sel = ReadSelectedObj(base);
                out->detail_a = sel;
                if (sel != r.object_iid) { SetResult(out, AC_ACTION_TERMINAL_REJECTED, AC_ACTION_ERROR_OBJECT_NOT_RESOLVED); return; }
            }
            ApplyMagicCast(base, r.spell_id);
            out->native_result = r.spell_id;
            SetResult(out, AC_ACTION_TERMINAL_SUCCEEDED, AC_ACTION_ERROR_NONE);
            return;
        }
        case AC_ACTION_OP_SEND_COMMAND: {
            static_assert(AC_ACTION_CHAT_MAX == AC_CHAT_COMMAND_MAX, "one chat cap for both channels");
            if (AcChatCommandWire::BoundedLength(r.chat_command) == 0) { SetResult(out, AC_ACTION_TERMINAL_INVALID_REQUEST, AC_ACTION_ERROR_CHAT_INVALID); return; }
            if (!GetCommunication(base)) { SetResult(out, AC_ACTION_TERMINAL_UNAVAILABLE, AC_ACTION_ERROR_COMM_NOT_READY); return; }
            ApplyChatCommand(base, r.chat_command);
            if (AcBridge_AppraisalCommandUsesTarget(r.chat_command)) AcBridge_NoteMcpAppraisalTargetUse();
            SetResult(out, AC_ACTION_TERMINAL_SUCCEEDED, AC_ACTION_ERROR_NONE);
            return;
        }
        case AC_ACTION_OP_SET_COMBAT_MODE: {
            if (!GetCombatSys(base)) { SetResult(out, AC_ACTION_TERMINAL_UNAVAILABLE, AC_ACTION_ERROR_NOT_IN_WORLD); return; }
            // Route through the proven request path (applied by the DoFrameSleep tick).
            // Like the historical frida tool, this is a LOCAL dispatch confirmation only,
            // not a server ack -- see set_combat_mode_logic's note.
            AcBridge_RequestSetCombatMode(static_cast<int>(r.combat_mode));
            out->native_result = r.combat_mode;
            out->detail_a = r.combat_mode;
            SetResult(out, AC_ACTION_TERMINAL_SUCCEEDED, AC_ACTION_ERROR_NONE);
            return;
        }
        case AC_ACTION_OP_LOG_OFF: {
            if (!PlayerSystemReady(base)) { SetResult(out, AC_ACTION_TERMINAL_UNAVAILABLE, AC_ACTION_ERROR_NOT_IN_WORLD); return; }
            ApplyLogoff(base); // client-owned deferred teardown to the character list
            SetResult(out, AC_ACTION_TERMINAL_SUCCEEDED, AC_ACTION_ERROR_NONE);
            return;
        }
        case AC_ACTION_OP_CAPTURE_FRAME: {
            if (!dev) { SetResult(out, AC_ACTION_TERMINAL_UNAVAILABLE, AC_ACTION_ERROR_CAPTURE_FAILED); return; }
            if (r.capture_path[0] == 0) { SetResult(out, AC_ACTION_TERMINAL_INVALID_REQUEST, AC_ACTION_ERROR_CAPTURE_FAILED); return; }
            uint32_t w = 0, h = 0, pitch = 0, fmt = 0, step = 0;
            if (AcBridge_CaptureBackbufferPng(dev, r.capture_path, &w, &h, &pitch, &fmt, &step)) {
                out->detail_a = w; out->detail_b = h; out->detail_c = pitch; out->detail_d = fmt;
                SetResult(out, AC_ACTION_TERMINAL_SUCCEEDED, AC_ACTION_ERROR_NONE);
            } else {
                out->native_result = step; // diagnostic stage code (see client_capture.h)
                SetResult(out, AC_ACTION_TERMINAL_REJECTED, AC_ACTION_ERROR_CAPTURE_FAILED);
            }
            return;
        }
        case AC_ACTION_OP_SET_LIGHTING_PHASE: {
            bool ok;
            if (r.flags & AC_ACTION_FLAG_LIGHTING_RESTORE) {
                ok = AcBridge_RestoreClientLightingPhase(base);
            } else {
                float phase; memcpy(&phase, &r.lighting_phase, sizeof(phase)); // bit-pattern carry
                out->detail_b = r.lighting_phase;
                ok = AcBridge_ApplyClientLightingPhase(base, phase);
            }
            if (ok) SetResult(out, AC_ACTION_TERMINAL_SUCCEEDED, AC_ACTION_ERROR_NONE);
            else    SetResult(out, AC_ACTION_TERMINAL_REJECTED, AC_ACTION_ERROR_LIGHTING_FAILED);
            return;
        }
        case AC_ACTION_OP_SET_WEATHER_DAY_GROUP: {
            if (r.flags & AC_ACTION_FLAG_WEATHER_RESTORE) {
                AcBridge_RestoreClientWeather(); // the client's next frame recomputes its own group
                SetResult(out, AC_ACTION_TERMINAL_SUCCEEDED, AC_ACTION_ERROR_NONE);
                return;
            }
            AcClientWeatherApply applied;
            const bool ok = AcBridge_ApplyClientWeatherDayGroup(base, r.weather_day_group, &applied);
            out->native_result = r.weather_day_group;
            out->detail_a = ok ? r.weather_day_group : 0u;
            out->detail_b = applied.day_group_count;
            out->detail_c = applied.computed_group;
            if (ok) SetResult(out, AC_ACTION_TERMINAL_SUCCEEDED, AC_ACTION_ERROR_NONE);
            else    SetResult(out, AC_ACTION_TERMINAL_REJECTED, AC_ACTION_ERROR_WEATHER_FAILED);
            return;
        }
        case AC_ACTION_OP_SET_RENDER_POLICY: {
            // ADR 0044: the runtime form of AC_BRIDGE_SIM_ONLY / AC_BRIDGE_HIDE. This dispatch
            // runs on the DoFrameSleep tick -- the client's own window thread -- so the hide is a
            // same-thread ShowWindow, and EvaluateRenderMode (same tick, right after the mailbox)
            // applies the resulting mode before the client's next StartFrame. Works at the
            // character list too: nothing here needs the player instance.
            //
            // #1443: a policy transition is the one operation we have watched take the whole
            // client down with no message at all, so it stamps a breadcrumb at each step. If
            // the process dies mid-transition the durable log's last phase names the step it
            // died on, instead of leaving only "the section is orphaned".
            char step[96];
            AcRenderPolicyRequest want = {};
            wsprintfA(step, "render-policy %u: requested", (unsigned)r.render_policy);
            AcBridge_DiagSetPhase(step);
            if (!AcResolveRenderPolicy(r.render_policy, &want)) {
                AcBridge_DiagSetPhase("render-policy: rejected (unknown value)");
                SetResult(out, AC_ACTION_TERMINAL_INVALID_REQUEST, AC_ACTION_ERROR_RENDER_POLICY_FAILED); return;
            }
            AcBridge_RenderBypassSetDevOptIn(want.dev_opt_in);
            wsprintfA(step, "render-policy %u: dev opt-in %s, applying window %s",
                      (unsigned)r.render_policy, want.dev_opt_in ? "on" : "off",
                      want.hide_window ? "hide" : "show");
            AcBridge_DiagSetPhase(step);
            const bool windowOk = AcBridge_RequestWindowHide(want.hide_window, r.requester_pid);
            wsprintfA(step, "render-policy %u: window %s %s (hidden=%u watch=%u)",
                      (unsigned)r.render_policy, want.hide_window ? "hide" : "show",
                      windowOk ? "applied" : "REFUSED",
                      AcBridge_WindowHideActive() ? 1u : 0u,
                      AcBridge_WindowHideWatchArmed() ? 1u : 0u);
            AcBridge_DiagSetPhase(step);
            out->native_result = r.render_policy;
            out->detail_a = AcBridge_WindowHideActive() ? 1u : 0u;
            out->detail_b = AcBridge_RenderBypassInstalled() ? 1u : 0u; // 0: SIM_ONLY can never engage
            out->detail_c = AcBridge_WindowHideWatchArmed() ? 1u : 0u;  // requester / host watch open
            out->detail_d = AcBridge_WindowHideWatchError();             // why the watch could not arm
            if (windowOk) SetResult(out, AC_ACTION_TERMINAL_SUCCEEDED, AC_ACTION_ERROR_NONE);
            else          SetResult(out, AC_ACTION_TERMINAL_REJECTED, AC_ACTION_ERROR_RENDER_POLICY_FAILED);
            return;
        }
        default:
            SetResult(out, AC_ACTION_TERMINAL_INVALID_REQUEST, AC_ACTION_ERROR_INVALID_OPERATION);
            return;
        }
    }
}

// Consume at most one newly-published MCP action per frame. Runs on the EndScene
// tick (same thread AC drives the client from). `dev` is the client's real device
// (for CAPTURE_FRAME); may be null on a tick with no device, in which case only a
// capture is refused. UNCONDITIONAL of the UE input gate.
bool AcBridge_ActionCapturePending() {
    return InterlockedCompareExchange(&g_actionCapturePending, 0, 0) != 0;
}

void AcBridge_ApplyActionMailbox(AcBridgeShared* shared, IDirect3DDevice9* dev,
                                 AcActionDispatchMode mode) {
    if (!shared) return;
    AcActionExtension* ext = &shared->action_extension;
    AcActionOperationMailbox* mb = &ext->mailbox;

    const uint32_t pub = *reinterpret_cast<volatile uint32_t*>(&mb->publish_seq);
    MemoryBarrier();

    if (!g_actionInit) {
        // Latch on first observation so a stale request from a crashed session (or a
        // mid-write odd value) is never replayed as a fresh action. Also free the ack
        // slot: this bridge instance will NOT process whatever request was already in
        // the mailbox (we latch past it), so leaving terminal_ack_seq behind would make
        // a new MCP writer see publish_seq != terminal_ack_seq and refuse forever after
        // a re-attach (rebuild_bridge) that stranded a prior writer. Matching the ack to
        // the latched sequence declares the slot clean.
        g_actionInit = true;
        g_actionLastPublish = (pub & 1u) ? (pub - 1u) : pub;
        mb->accepted_seq = g_actionLastPublish;
        mb->terminal_ack_seq = g_actionLastPublish;
        return;
    }
    if (pub == 0 || (pub & 1u)) return;      // no request, or MCP is mid-write
    if (pub == g_actionLastPublish) return;  // already consumed

    AcActionOperationMailbox req;
    memcpy(&req, mb, sizeof(req));
    MemoryBarrier();
    if (*reinterpret_cast<volatile uint32_t*>(&mb->publish_seq) != pub) return; // torn: retry next tick

    // ADR 0044: route by owner. A capture seen by the FrameSleep tick is NOT consumed here -- it
    // is flagged so the policy forces RENDER, and the EndScene pass (CAPTURE_ONLY, live device)
    // takes it. Everything else belongs to the FrameSleep tick; the EndScene pass ignores it.
    const bool isCapture = (req.operation == AC_ACTION_OP_CAPTURE_FRAME);
    if (mode == AC_ACTION_DISPATCH_ALL_BUT_CAPTURE && isCapture) {
        InterlockedExchange(&g_actionCapturePending, 1);
        return;
    }
    if (mode == AC_ACTION_DISPATCH_CAPTURE_ONLY && !isCapture) return;
    if (isCapture) InterlockedExchange(&g_actionCapturePending, 0);

    // Claim the request BEFORE dispatching. Some client calls run heavy work on this
    // same render thread and re-present -- e.g. a lighting phase change rebuilds terrain
    // lighting and re-enters the EndScene detour, which re-enters this consumer. Marking
    // the request consumed up front makes that nested tick fall out at the check above
    // instead of re-processing (and re-writing) the same action.
    g_actionLastPublish = pub;
    mb->accepted_seq = pub;

    AcActionOperationResult result;
    memset(&result, 0, sizeof(result));
    result.published_seq = pub;
    result.request_seq = pub;
    result.request_id_lo = req.request_id_lo;
    result.request_id_hi = req.request_id_hi;
    result.operation = req.operation;
    __try {
        DispatchAction(req, dev, &result);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        result.terminal_state = AC_ACTION_TERMINAL_REJECTED;
        result.error_code = AC_ACTION_ERROR_NATIVE_EXCEPTION;
    }

    AcActionOperationResultControl* rc = &ext->result_control;
    rc->seq |= 1u;                 // ODD: result write in progress
    MemoryBarrier();
    ext->result = result;
    rc->schema = AC_ACTION_RESULT_SCHEMA;
    rc->result_publish_seq = pub;
    MemoryBarrier();
    rc->seq = (rc->seq + 1u) & ~1u; // EVEN: result stable
}
