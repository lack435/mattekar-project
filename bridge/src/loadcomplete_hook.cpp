// loadcomplete_hook.cpp -- ADR 0012 P1 BOTH-ready load handshake.
//
// The client emits its load-complete ack (game action 0xA1) via
// CM_Character::Event_LoginCompleteNotification @ RVA 0x2A22A0 as soon as ITS local
// cells resolve after a teleport -- far sooner than UE finishes streaming the
// destination (P0 live-verified: recall into a dungeon acked within a frame; UE's
// terrain+scenery+envcell streaming takes seconds). If that ack reached the server
// first, ACE would clear the teleport lock and resume physics/combat while UE still
// shows an empty world. So we inline-hook the leaf and WITHHOLD the ack until UE
// publishes that it streamed the destination landblock (AcBridge_PublishReady ->
// AcInput.ue_ready_*), or a wall-clock fail-safe fires -- whichever comes first. The
// fail-safe is the safety rail: it MUST always win, well under ACE's 5-min teleport
// watchdog, so a UE stall can never strand the character in portal space.
//
// The hook itself only WITHHOLDS (returns success to the caller, sends nothing) and
// latches intent; the EndScene publish tick (AcBridge_TickLoadComplete) owns the
// gating, the fail-safe deadline, the replay (calling the original leaf), and the
// AcTeleport publish. Everything runs on the client's render thread -- the only thread
// that may call the client's send path. Faultable client reads/calls are wrapped in
// __try/__except with POD-only locals, per the input_apply pattern.
//
// A SECOND, observe-only hook on SmartBox::HandlePlayerTeleport (the 0xF751 message handler) supplies
// the EARLY teleport-start signal so UE's portal space begins in lockstep with acclient's rather than
// only when the ack is withheld (ADR 0012 P2 sync). It never alters the call -- just latches a request
// the tick consumes. Polling the SmartBox teleport flags was tried first and abandoned: they flip
// sub-tick and the EndScene poll never catches them (verified live + by static analysis).
//
// TIMING CAVEAT -- the ack is NOT reliably the slow side (live trace, Portal Recall, 2026-07-16; ms from
// teleport start): CM_ON +16 | UE_HOLD +32 | ue_ready +1506 | CM_OFF +5734 | client 0xA1 +6735 | REPLAY
// +6750. The premise above ("acked within a frame ... UE takes seconds") held for the P0 case but is
// INVERTED for a recall into a loaded landblock: acclient spent 5.7 s in its own local load and UE was
// ready 4.2 s earlier, so the ack gate was never the constraint and the replay was immediate. The gate is
// still correct and still necessary (it must win whenever UE IS slower, which is what it was built for),
// but do NOT reason about the VISUAL from the ack: the client leaves portal space ~1 s BEFORE it acks, so
// UE's exit runs on AC_TP_CLIENT_EXITED (SmartBox.creature_mode falling), not on the replay. Also note
// UE's own kMinHoldSeconds floor is what gates ue_ready on a fast/cached destination, not streaming.
//
// Verified addresses (acclient.exe base 0x400000, no ASLR; prologue-checked at install):
//   Event_LoginCompleteNotification  0x2A22A0  __cdecl bool()      (real prologue 83 ec 0c 53 56 57)
//   SmartBox::HandlePlayerTeleport   0x052190  thiscall NetBlobProcessedStatus(SmartBox*,NetBlob*,ushort)
//                                              (prologue 8b 81 f8 00 00 00 = mov eax,[ecx+0xf8]; PE inspection)
//   player_object global             0x444D68  CPhysicsObj**
//   CPhysicsObj.objcell_id           +76       (P_CELL, matches object_walk.cpp)

#include <windows.h>
#include "client_module.h"
#include <stdint.h>
#include <math.h>       // tanf -- deriving the client's cot_normal in ReadClientWarp
#include "MinHook.h"
#include "loadcomplete_hook.h"
#include "diag_log.h"
#include "load_gate_policy.h" // the world-entry edge + the two fail-safe clocks, unit-tested
#include "render_bypass.h"   // ADR 0044: creature_mode is owned by the skipped UI pass in SIM_ONLY
#include "portal_fast_hook.h"  // v167: the client's fixed portal timers, cut for a survey teleport

namespace {
    const uint32_t LOGINCOMPLETE_RVA = 0x2A22A0; // CM_Character::Event_LoginCompleteNotification
    const uint32_t PLAYER_OBJ_RVA    = 0x444D68; // CPhysicsObj**
    const uint32_t P_CELL            = 76;       // CPhysicsObj.objcell_id (object_walk.cpp)

    // Early teleport-start detection (ADR 0012 P2 sync). POLLING the SmartBox teleport flags on the
    // EndScene tick FAILS -- they flip sub-tick: position_update_complete is 0 only for the brief
    // position-apply window (NOT the longer visual portal space, which waits on cell loading);
    // waiting_for_teleport arms only between the 0xF751 msg and the position packet; has_been_teleported
    // is a consume-on-read one-shot (SmartBox::teleport_occured reads-and-clears it). All verified by
    // static analysis after live-testing proved the polled edges are never caught.
    // So we HOOK the message handler: SmartBox::HandlePlayerTeleport (0x052190) is called the instant the
    // 0xF751 PlayerTeleport arrives -- the teleport start. The hook latches a request (render/main
    // thread, same thread as the tick and the ack hook) and calls the original. Prologue verified via
    // PE inspection: 8b 81 f8 00 00 00 (mov eax,[ecx+0xf8] = read SmartBox.player; thiscall entry).
    const uint32_t HANDLEPLAYERTELEPORT_RVA = 0x052190; // SmartBox::HandlePlayerTeleport (thiscall)

    // Fail-safe: release the withheld ack after this long regardless of UE. A cold teleport into a dense
    // town was live-measured at ~26 s from hold begin (~19 s after the client produced its ack): the old
    // 15 s ack-relative deadline fired while ~1,800 asset packages were still loading, so UE never got to
    // publish readiness and control resumed over an incomplete world. Thirty seconds remains far below
    // ACE's 5-min MaximumTeleportTime watchdog while covering that measured cold-load envelope. This is
    // the single most safety-critical constant; normal and warm loads still replay immediately on ueReady.
    const DWORD FAILSAFE_MS = 30000;
    // UE input heartbeat must be fresher than this for the gate to engage. If no UE is
    // driving (heartbeat stale), we pass acks straight through so a bridge-only run never
    // adds a fail-safe-length delay to every teleport.
    const DWORD INPUT_STALE_MS = 500;
    const DWORD HELD_PUBLISH_MS = 250; // re-publish held_ms at most this often (avoid seq churn)

    typedef int(__cdecl* LoginCompleteFn)();
    LoginCompleteFn g_origLoginComplete = nullptr;
    void* g_hookAddr = nullptr;

    // HandlePlayerTeleport observe-hook (thiscall via the __fastcall trick: this->ecx, dummy->edx, the
    // two stack args follow). Fires the instant a 0xF751 PlayerTeleport is processed = the teleport start.
    typedef int(__fastcall* HandlePlayerTeleportFn)(void* thisptr, void* edx, void* blob, uint16_t seq);
    HandlePlayerTeleportFn g_origHandleTele = nullptr;
    void* g_teleHookAddr = nullptr;

    // Gate state -- render thread only (the hooks and the tick all run there).
    volatile bool g_gateEnabled = false; // tick maintains this from UE input freshness
    volatile bool g_pendingAck  = false; // the client acked; we withheld it
    volatile bool g_teleportStartReq = false; // HandlePlayerTeleport hook -> "a teleport just started"
    bool     g_active     = false;       // transition published as active (dest captured)
    DWORD    g_heldSince  = 0;           // hold BEGIN (0xF751) -> held_ms + the aborted-teleport timer
    DWORD    g_ackSince   = 0;           // newest withheld ack -> the fail-safe deadline (see the tick)
    uint32_t g_teleportSeq = 0;          // monotonic; +1 per hold begun (UE edge-detects)
    uint32_t g_destLandblock = 0;
    uint32_t g_destCellId    = 0;
    uint32_t g_readyBaseline = 0;        // ue_ready_seq at hold start; ready must ADVANCE past it
    // This hold outlived the character it belonged to: a reset arrived while its ack was still withheld,
    // and a withheld ack may only ever be DELIVERED (see AcBridge_ResetLoadGate). It is kept alive purely
    // to reach the fail-safe that delivers it, so everything about it that could still be mistaken for a
    // live transition is inert -- no destination refinement, no ue_ready, no client-exited publish.
    bool     g_holdDraining = false;
    DWORD    g_lastHeldPub   = 0;

    // --- Portal-space exit sync (ADR 0012 P2) -------------------------------------------------------
    // acclient's portal-space window is SmartBox.creature_mode (the CreatureMode render flag) going 1 -> 0.
    // That falling edge (published as AC_TP_CLIENT_EXITED) is where UE's hard CUT belongs -- NOT the ack
    // replay, which trails it by ~1 s. Unlike the teleport flags (sub-tick pulses that defeated polling and
    // forced the HandlePlayerTeleport hook), creature_mode is a LEVEL held for the whole window, so the
    // EndScene poll catches it reliably. Offset from the PDB struct database (size-asserted, 280/0x118).
    //
    // This comment used to add "is when the client's exit warp plays, so it is what UE must run its exit
    // transition on". FALSE, and it cost four wrong turns: it is when that warp is HALF OVER. The client's
    // exit is ONE FOV arc through a central singularity and CM_OFF is its MIDPOINT -- a ~991 ms collapse
    // runs BEFORE it, inside portal space. Starting a transition here put UE a phase late; the arc itself
    // is m_fViewDistFOV below. See ADR 0012 "P2 exit-sync -- the premise was wrong".
    //
    // Resolve SmartBox from its live-verified global at RVA 0x43da58 (also used by lighting_apply.cpp and
    // object_walk.cpp), not from HandlePlayerTeleport's thisptr. Login carries no 0xF751 call, so a hook
    // latch cannot observe a fresh session's logout portal space and becomes dangling across relogin.
    const uint32_t SB_CREATURE_MODE = 0xBC;   // SmartBox.creature_mode
    const uint32_t SB_GAME_FOV      = 0xC0;   // SmartBox.m_fGameFOV      (radians; constant pi/2)
    const uint32_t SB_VDIST_FOV     = 0xC4;   // SmartBox.m_fViewDistFOV  (the exit warp: a cotangent)
    const uint32_t SB_USE_VDIST     = 0xC8;   // SmartBox.m_bUseViewDistance (the override gate)
    const uint32_t SB_PLAYER        = 0xF8;   // SmartBox.player (CPhysicsObj*) -- the liveness check
    const uint32_t SMARTBOX_RVA     = 0x43DA58; // SmartBox** authoritative per-session global
    // RenderDevice* global (Ghidra DAT_00870340); m_ViewportAspectRatio at +0xA8 (the PDB struct database,
    // size-asserted 772/0x304). Needed only to derive the client's cot_normal for normalising the warp.
    const uint32_t RENDERDEVICE_RVA    = 0x470340;
    const uint32_t RD_VIEWPORT_ASPECT  = 0xA8;
    int   g_lastCreatureMode = -1;
    bool  g_clientModeValid = false; // current tick read succeeded; level itself remains latched for edges
    bool  g_clientExited = false; // CM_OFF seen this transition -> publish AC_TP_CLIENT_EXITED
    // ADR 0044: in SIM_ONLY the client never runs the UI pass that flips SmartBox.creature_mode, so
    // CM_OFF never comes. The exit warp (m_fViewDistFOV, simulation-owned -- P0 gate) still runs its
    // full arc, and CM_OFF is that arc's MIDPOINT (see above). So when the warp has risen and then
    // starts falling, that IS the CM_OFF moment; synthesize the edge from it. RENDER keeps the poll.
    float g_holdMaxWarp = -1.0f;
    float g_clientWarp   = -1.0f; // acclient's live exit distortion 0..1, or <0 = it is not driving one
    bool  g_warpPubDirty = false; // force one publish even if the warp itself did not change (see below)

    // --- Login (character select -> enter world) is a transition too -------------------------------
    // Login carries no 0xF751 PlayerTeleport, so nothing began a hold while acclient played its ENTRY
    // portal space: the hold started only when the client acked, which is AFTER that portal space is
    // already over. Live trace 2026-09-16, ms from UE's in-world edge:
    //   +828 mode valid | +1844 CM_ON | +6719 CM_OFF | +7531 ack/BeginHold | (UE gave up at +40000).
    // Every consumer of the exit is gated on a live hold, so all of them were dropped: the CM_OFF edge
    // below never published AC_TP_CLIENT_EXITED (the CUT edge UE runs its exit on), and dest_landblock
    // stayed 0 for the whole window, which is what UE's ShouldUsePortalBulkStreaming needs before the
    // streamer will enter portal-bulk mode and latch the destination readiness that releases the ACK.
    // So UE's entry tunnel had no trigger and no readiness, and ran to its 40 s max-hold backstop.
    //
    // CM_ON is login's equivalent of the 0xF751 edge -- but only the FIRST one of a character session:
    // a logout and a teleport enter portal space too, and those keep their own paths (the logout arc is
    // UE-side, the teleport has the message hook). The discriminator is the session boundary itself --
    // has the bridge OBSERVED the client out of world since the last entry, which is what character
    // select IS -- not anything inferred from the edge's shape or from timing. AC_FRAME_IN_WORLD, which
    // the frame publisher derives from "a local player object exists", is that observation.
    //
    // That is also what makes attaching safe. Injecting into a client already in world -- idle,
    // mid-teleport, or mid-LOGOUT portal space, all of which have a player object -- never sets the
    // latch, so none of their rising edges can be claimed as an entry, including one that is already at
    // creature_mode > 0 on the bridge's very first read. Injecting at the character list, the ordinary
    // launch path, does set it. Deliberately NOT cleared by AcBridge_ResetLoadGate: this records
    // something the CLIENT did, not gate state, and while the reset is now scoped to "the character went
    // away", treating it as gate state is what made an earlier revision drop a live entry.
    //
    // The flag is LOSSY in the out-of-world direction, so one observation is not evidence. It is derived
    // from "the object walk reached the local player", and the walk stops at AC_BRIDGE_MAX_OBJECTS, so a
    // TRUNCATED frame can omit the player and report out-of-world while the client is very much in world;
    // a failed publish also leaves the previous frame active, which must not be recounted. UE's own gate
    // already debounces this same flag ("Login briefly flaps AC_FRAME_IN_WORLD while the object table
    // settles"). So: ignore truncated frames, count only frames that actually advanced, and require
    // several consecutive clean out-of-world observations. A real character list publishes them
    // continuously for as long as it is on screen, so this costs nothing and rejects every flap.
    const uint32_t WORLD_ENTRY_CONFIRM_FRAMES = 3;
    bool     g_sawOutOfWorld = false;
    uint32_t g_outOfWorldFrames = 0;
    uint64_t g_lastCountedFrame = 0;

    // Exit-sync trace: flip to 1 and rebuild to log every candidate timing edge (TELE_HOOK / ACK_WITHHELD /
    // REPLAY / CM_ON / CM_OFF) to a file, stamped with GetTickCount -- the same clock UAcTeleportGate's
    // UE_HOLD/UE_REVEAL lines use, so the two logs diff directly and one recall settles any timing question.
    // This is how the 1016 ms exit lag was found and then confirmed fixed (0 ms) rather than eyeballed.
    // Compile-time, deliberately: it does render-thread file I/O, so it must cost nothing when off, and an
    // env gate is useless here -- GetEnvironmentVariable reads the HOST (acclient) environment, fixed at
    // client launch, and the client is never restarted (killing it locks the account server-side).
#define AC_BRIDGE_PORTAL_TRACE 0

#if AC_BRIDGE_PORTAL_TRACE
    const char* const kTracePath = "portal_trace.log";  // relative to acclient's working dir
    volatile DWORD g_teleTick = 0;  // hook timestamps: latched in the hook (kept I/O-free),
    volatile DWORD g_ackTick  = 0;  // then traced from the tick

    // Win32 (not CRT) so it is safe in an injected DLL.
    void Trace(const char* ev, DWORD tick) {
        char line[192];
        int n = wsprintfA(line, "%lu %s\r\n", (unsigned long)tick, ev);
        if (n <= 0) return;
        HANDLE h = CreateFileA(kTracePath, FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                               OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (h == INVALID_HANDLE_VALUE) return;
        DWORD wrote = 0;
        SetFilePointer(h, 0, nullptr, FILE_END);
        WriteFile(h, line, (DWORD)n, &wrote, nullptr);
        CloseHandle(h);
    }
#else
    inline void Trace(const char*, DWORD) {}
#endif

    uintptr_t ModBase() { return reinterpret_cast<uintptr_t>(AcClientModule()); }

    // Read SmartBox.creature_mode through the authoritative global, or -1 if we cannot trust it. The
    // SmartBox is a per-session heap object, but the global follows that lifetime and works after ordinary
    // login (which has no 0xF751 hook call). Validate its player identity as a second guard before reading.
    int ReadCreatureMode(uintptr_t base) {
        if (!base) return -1;
        __try {
            void* sb = *reinterpret_cast<void**>(base + SMARTBOX_RVA);
            if (!sb) return -1;
            void* globalPlayer = *reinterpret_cast<void**>(base + PLAYER_OBJ_RVA);
            if (!globalPlayer) return -1; // no player -> not in a world -> nothing to trust
            void* sbPlayer = *reinterpret_cast<void**>(reinterpret_cast<uintptr_t>(sb) + SB_PLAYER);
            if (sbPlayer != globalPlayer) return -1; // stale/recycled block -> refuse it
            return *reinterpret_cast<int*>(reinterpret_cast<uintptr_t>(sb) + SB_CREATURE_MODE);
        } __except (EXCEPTION_EXECUTE_HANDLER) { return -1; }
    }

    // acclient's OWN exit distortion, normalised to 0..1, or -1 when it is not driving one.
    //
    // The client's exit is a single continuous FOV arc through a central singularity, and
    // SmartBox.m_fViewDistFOV IS the projection cotangent it binds -- live-measured EQUAL to the bound
    // m11 at every sample, not merely correlated (re/chorizite/portal-space-render.md, "The full exit
    // arc"). m_bUseViewDistance gates it: rising = the collapse starts, falling = the transition is over.
    // Following this value is what keeps our exit in sync BY CONSTRUCTION rather than by matching
    // durations against a clock -- which is what CM_OFF-plus-a-timer could never do, since CM_OFF is the
    // arc's MIDPOINT and the collapse is already ~1 s old by then.
    //
    // Why this is readable HERE at all: these are plain struct fields. The projection itself is NOT
    // readable from EndScene during portal space -- it is bound transiently inside CreatureMode_Render and
    // reset before we run, so GetTransform here returns the stale normal-world projection through the
    // entire collapse (live-verified; it is the same trap the RE reference documents for the VIEW matrix).
    // That is exactly why we read the field and not the matrix.
    //
    // Normalised against the client's own cot_normal = 1/tan((m_fGameFOV/(aspect-0.1))*0.5) -- the
    // formula SmartBox_GetOverrideFovDistance itself uses -- so the result is dimensionless and does NOT
    // depend on the reader's aspect. Checks: 1.5708/(1.3333-0.1) = 1.2736; tan(0.6368) = 0.7396;
    // 1/0.7396 = 1.3521, which is exactly the measured flat value.
    //
    // Returns -1 on ANY doubt (no override, unreadable, or a non-sane cot_normal) rather than a guess:
    // the caller leaves AC_TP_CLIENT_WARP clear and UE falls back to its own timed ramp, which is wrong
    // but safe. A bogus warp would drive the visual off a garbage float every frame.
    float ReadClientWarp(uintptr_t base) {
        if (!base) return -1.0f;
        __try {
            void* sb = *reinterpret_cast<void**>(base + SMARTBOX_RVA);
            if (!sb) return -1.0f;
            // Same identity gate as ReadCreatureMode: a recycled block reads without faulting.
            void* globalPlayer = *reinterpret_cast<void**>(base + PLAYER_OBJ_RVA);
            if (!globalPlayer) return -1.0f;
            const uintptr_t sbp = reinterpret_cast<uintptr_t>(sb);
            if (*reinterpret_cast<void**>(sbp + SB_PLAYER) != globalPlayer) return -1.0f;

            if (*reinterpret_cast<uint8_t*>(sbp + SB_USE_VDIST) == 0) return -1.0f; // not driving one
            const float vdst    = *reinterpret_cast<float*>(sbp + SB_VDIST_FOV);
            const float gameFov = *reinterpret_cast<float*>(sbp + SB_GAME_FOV);

            void* rd = *reinterpret_cast<void**>(base + RENDERDEVICE_RVA);
            if (!rd) return -1.0f;
            const float aspect = *reinterpret_cast<float*>(reinterpret_cast<uintptr_t>(rd) + RD_VIEWPORT_ASPECT);

            // Bound the INPUTS, not the derived cotangent. An earlier revision gated on
            // cot_normal in [0.5, 4.0] and called anything else "not a sane game projection" -- but
            // cot_normal grows with aspect, and 32:9 legitimately yields 4.32 (4:3 -> 1.35, 16:9 -> 1.98,
            // 21:9 -> 2.73). That silently disabled the feature forever on ultrawide, falling back to the
            // timed ramp this whole change exists to replace -- and silently, because a rejected read is
            // indistinguishable from "the client is not warping". aspect and gameFov are the values that
            // could actually be garbage, so bound those; the cotangent then only needs to be finite.
            if (!(aspect > 0.5f) || !(aspect < 8.0f)) return -1.0f;
            if (!(gameFov > 0.01f) || !(gameFov > 0.0f && gameFov < 3.2f)) return -1.0f; // radians, < ~pi
            const float denom = aspect - 0.1f;
            if (!(denom > 0.1f)) return -1.0f;
            const float halfFov = (gameFov / denom) * 0.5f;
            const float tanHalf = tanf(halfFov);
            if (!(tanHalf > 1e-4f)) return -1.0f;
            const float cotNormal = 1.0f / tanHalf;
            if (!(cotNormal > 0.0f) || !(cotNormal < 1e4f)) return -1.0f; // finite and positive
            if (!(vdst >= 0.0f)) return -1.0f;

            float warp = 1.0f - (vdst / cotNormal);
            if (warp < 0.0f) warp = 0.0f;
            if (warp > 1.0f) warp = 1.0f;
            return warp;
        } __except (EXCEPTION_EXECUTE_HANDLER) { return -1.0f; }
    }

    uint32_t ReadPlayerCell(uintptr_t base) {
        __try {
            void* player = *reinterpret_cast<void**>(base + PLAYER_OBJ_RVA);
            if (!player) return 0;
            return *reinterpret_cast<uint32_t*>(reinterpret_cast<uintptr_t>(player) + P_CELL);
        } __except (EXCEPTION_EXECUTE_HANDLER) { return 0; }
    }

    // HandlePlayerTeleport observe-hook: latch that a teleport just started, then run the original. This
    // is a THISCALL leaf (this in ecx) with two stack args (NetBlob*, ushort seq); the __fastcall
    // signature maps this->ecx and a dummy->edx, so the two real args stay on the stack exactly where the
    // client left them, and the callee-cleanup (ret 8) matches. We ONLY observe -- never alter the call,
    // args, or return -- so the client's teleport processing is byte-for-byte unchanged.
    int __fastcall HookedHandlePlayerTeleport(void* thisptr, void* edx, void* blob, uint16_t seq) {
        g_teleportStartReq = true;
#if AC_BRIDGE_PORTAL_TRACE
        g_teleTick = GetTickCount();
#endif
        if (g_origHandleTele) return g_origHandleTele(thisptr, edx, blob, seq);
        return 0; // NETBLOB_PROCESSED_OK; unreachable once installed (trampoline set)
    }

    void PublishTeleport(AcBridgeShared* s, bool active, uint32_t heldMs) {
        AcTeleport* t = &s->teleport;
        AcBridge_TeleportBegin(t);
        const bool warpValid = (g_clientWarp >= 0.0f);
        const bool modeValid = g_clientModeValid;
        t->flags = (active ? AC_TP_ACTIVE : AC_TP_NONE)
                 | (g_clientExited ? AC_TP_CLIENT_EXITED : 0u)
                 | (warpValid ? AC_TP_CLIENT_WARP : 0u)
                 | (modeValid ? AC_TP_CLIENT_MODE_VALID : 0u)
                 | (modeValid && g_lastCreatureMode > 0 ? AC_TP_CLIENT_PORTAL : 0u);
        t->teleport_seq = g_teleportSeq;
        t->dest_landblock = g_destLandblock;
        t->dest_cell_id = g_destCellId;
        t->held_ms = heldMs;
        // Publish 0 (not the sentinel) when invalid: the flag is the validity signal, and a reader that
        // ignores the flag should still see "no distortion" rather than a negative.
        t->client_warp = warpValid ? g_clientWarp : 0.0f;
        AcBridge_TeleportEnd(t);
    }

    // (Re)target the hold at the player's current landblock: capture the destination, bump
    // the teleport seq (UE edge-detects), re-baseline UE readiness, reset the fail-safe clock,
    // and publish the active state. Used both for the first hold and for a re-arm when a newer
    // teleport lands mid-hold.
    void BeginHold(AcBridgeShared* s, DWORD now) {
        // A pending entry ends at this session's FIRST hold, however that hold began. That is the
        // latch's whole lifetime, and bounding it here is what stops a MISSED entry edge from poisoning
        // the rest of the session: if ReadCreatureMode refuses for the whole entry portal space (a
        // recycled SmartBox, say), no CM_ON is ever seen to consume the latch, and without this the next
        // logout's or teleport's CM_ON would inherit it and start a synthetic login hold. The client's
        // ack always arrives for a completed entry, and the ack-path fallback below begins a hold on it,
        // so the latch is released there instead. (An entry that never completes at all keeps it until
        // the next character change; a bogus hold then is bounded by the aborted-teleport fail-safe and
        // costs one cosmetic transition on a session that already failed to load.)
        g_sawOutOfWorld = false;
        g_outOfWorldFrames = 0;
        // Per-transition: a stale exited flag would make UE reveal the NEXT teleport instantly.
        g_clientExited = false;
        g_holdMaxWarp = -1.0f;
        // Normally no ack is withheld for a brand-new hold and the fail-safe arms when one arrives (the
        // ack hook stamps it). A hold that begins while one IS pending -- the ack-path fallback below,
        // and a chained teleport -- must leave that ack's own stamp alone: zeroing it made ackHeldMs
        // = GetTickCount() - 0, always past FAILSAFE_MS, so the very same tick replayed the ack and
        // cleared g_active (live-caught 2026-09-16: an 8 ms shared-memory poll never sampled
        // AC_TP_ACTIVE set at all, so UE's whole ack-coupled release path was unreachable on every
        // login). Restamping it to `now` would be the opposite error -- a death->lifestone chain would
        // push the deadline out on every hold and could outrun the fail-safe entirely.
        g_ackSince = AcLoadGateHoldAckSince(g_pendingAck, g_ackSince);
        // NOTE: g_lastCreatureMode is deliberately NOT reset here. It tracks the client's actual
        // creature_mode LEVEL continuously, and that level is still true across a re-arm. Resetting it to
        // -1 would disarm `wasOn`, so a chained teleport whose portal space is ALREADY on screen would
        // need to re-observe a CM_ON before any CM_OFF could publish -- and if the level fell before the
        // next poll we would miss the edge entirely and silently drop back to the late ack path. It is
        // reset only where the level genuinely stops meaning anything, in AcBridge_ResetLoadGate.
        g_destCellId = ReadPlayerCell(ModBase());
        g_destLandblock = (g_destCellId >> 16) & 0xFFFFu;
        g_teleportSeq++;
        g_readyBaseline = s->input.ue_ready_seq; // UE must bump PAST this to release
        g_active = true;
        // A beginning hold is not itself a leftover -- but it may not CLAIM one either. While a
        // draining ack is still withheld it belongs to a character that is gone, and clearing the flag
        // here would hand it this transition's readiness: a relogin followed quickly by a teleport
        // would replay the old character's ack the moment UE reported the NEW destination ready. So
        // the drain outlives the new hold and is ended only by delivering that ack, which its own
        // (already largely elapsed) fail-safe does. A chained teleport within one session is
        // unaffected -- it never set the flag, so this leaves it false.
        g_holdDraining = g_holdDraining && g_pendingAck;
        g_heldSince = now;
        g_lastHeldPub = now;
        PublishTeleport(s, true, 0);
    }

    // The client is acking its load completion. Withhold it; the tick replays it once UE
    // is ready or the fail-safe fires. If the gate is disabled (no live UE), pass through.
    //
    // `g_active` in the pass-through test is load-bearing, NOT belt-and-braces. Since the 0xF751 hook
    // began starting holds EARLY, the hold and the ack are ~6.7 s apart (live-measured), so the gate can
    // flip OFF in between -- one UE hitch >INPUT_STALE_MS (shader compile, level stream) is enough. On a
    // bare `!g_gateEnabled` test the ack would then go straight to the server while UE is still holding,
    // and because g_pendingAck was never set the release branch could never fire: the hold would sit to
    // the fail-safe with the player already resumed server-side. That is precisely the split this
    // gate exists to prevent, and it is unreachable only while no hold can exist without an ack -- which
    // stopped being true when the early begin landed. So: once we are holding, we OWN this ack and
    // withhold it regardless of the gate; the tick still releases it via ue_ready or the fail-safe.
    int __cdecl HookedLoginComplete() {
        // This ack means a load completed, so whatever entry was pending is over -- consume the latch
        // here as well as in BeginHold. The pass-through below is exactly the path BeginHold cannot
        // cover: with no live UE the ack is forwarded and g_pendingAck is never set, so the tick's
        // fallback never runs, and an entry whose CM_ON was unreadable would leave the latch armed for
        // a later logout to claim.
        g_sawOutOfWorld = false;
        g_outOfWorldFrames = 0;
        if (!g_gateEnabled && !g_active) return g_origLoginComplete ? g_origLoginComplete() : 1;
        // Stamp g_ackSince on EVERY ack so the newest one governs the fail-safe (see the two-clocks note
        // in the tick). Never touch g_heldSince here: that is the hold-begin clock and this is not it.
        g_ackSince = GetTickCount();
        g_pendingAck = true;
#if AC_BRIDGE_PORTAL_TRACE
        g_ackTick = g_ackSince; // trace emitted from the tick; keep the ack path I/O-free
#endif
        // Report success to the caller (SendLoginCompleteNotification ignores the return
        // anyway) but send nothing to the server yet -- the tick owns the replay.
        return 1;
    }

    void Replay() {
        if (!g_origLoginComplete) return;
        __try { g_origLoginComplete(); } __except (EXCEPTION_EXECUTE_HANDLER) { }
    }
}

bool AcBridge_InstallLoadCompleteHook() {
    uintptr_t base = ModBase();
    if (!base) return false;
    void* addr = reinterpret_cast<void*>(base + LOGINCOMPLETE_RVA);
    // Prologue guard (process rule): the real leaf begins `83 ec 0c 53 56 57`
    // (sub esp,0xC; push ebx; push esi; push edi). A leading 0xE9 means something already
    // trampolined it -- refuse rather than stack a hook on an unknown detour.
    __try {
        const uint8_t* p = reinterpret_cast<const uint8_t*>(addr);
        if (p[0] != 0x83 || p[1] != 0xEC || p[2] != 0x0C || p[3] != 0x53 || p[4] != 0x56 || p[5] != 0x57)
            return false;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }

#if AC_BRIDGE_PORTAL_TRACE
    AcBridge_DiagLog("portal exit-sync trace ENABLED (render-thread file I/O; dev only)");
#endif

    // MinHook is already initialized by AcBridge_InstallPresentHook.
    if (MH_CreateHook(addr, &HookedLoginComplete,
                      reinterpret_cast<LPVOID*>(&g_origLoginComplete)) != MH_OK)
        return false;
    if (MH_EnableHook(addr) != MH_OK) { MH_RemoveHook(addr); return false; }
    g_hookAddr = addr;

    // Second hook (BEST-EFFORT -- ADR 0012 P2 sync): observe HandlePlayerTeleport for the early
    // teleport-start signal. If its prologue doesn't match (patched/moved) or the hook fails, we skip it
    // and the sync degrades to the correct-but-late ack-path fallback; the ack hook above stays live.
    void* teleAddr = reinterpret_cast<void*>(base + HANDLEPLAYERTELEPORT_RVA);
    __try {
        const uint8_t* p = reinterpret_cast<const uint8_t*>(teleAddr);
        // 8b 81 f8 00 00 00 = mov eax,[ecx+0xf8] (read SmartBox.player); a leading 0xE9 => already detoured.
        if (p[0] == 0x8B && p[1] == 0x81 && p[2] == 0xF8 && p[3] == 0x00 && p[4] == 0x00 && p[5] == 0x00) {
            if (MH_CreateHook(teleAddr, &HookedHandlePlayerTeleport,
                              reinterpret_cast<LPVOID*>(&g_origHandleTele)) == MH_OK
                && MH_EnableHook(teleAddr) == MH_OK) {
                g_teleHookAddr = teleAddr;
            } else {
                MH_RemoveHook(teleAddr); // no-op if create failed
                g_origHandleTele = nullptr;
            }
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) { g_teleHookAddr = nullptr; }
    return true;
}

bool AcBridge_RemoveLoadCompleteHook() {
    // The pending ack (if any) is replayed on the RENDER thread via
    // AcBridge_ReleaseLoadCompleteHold() during the present hook's teardown handshake, BEFORE
    // this runs -- we never call the client's send path from the eject thread here. This just
    // reverts the inline patch and clears state.
    g_pendingAck = false;
    g_active = false;
    g_holdDraining = false;
    g_teleportStartReq = false;
    bool removedAll = true;
    if (g_hookAddr) {
        const MH_STATUS removed = MH_RemoveHook(g_hookAddr);
        if (removed == MH_OK || removed == MH_ERROR_NOT_CREATED) {
            g_hookAddr = nullptr;
            g_origLoginComplete = nullptr;
        } else {
            removedAll = false;
        }
    }
    if (g_teleHookAddr) {
        const MH_STATUS removed = MH_RemoveHook(g_teleHookAddr);
        if (removed == MH_OK || removed == MH_ERROR_NOT_CREATED) {
            g_teleHookAddr = nullptr;
            g_origHandleTele = nullptr;
        } else {
            removedAll = false;
        }
    }
    return removedAll;
}

void AcBridge_ReleaseLoadCompleteHold() {
    // Render-thread teardown: emit any withheld ack so eject never strands the character mid-
    // teleport. Runs from the present hook's g_releaseReq handshake -- the same render thread
    // the client drives its send path from (the send leaf must never run off-thread).
    if (g_pendingAck) {
        Replay();
        g_pendingAck = false;
        g_active = false;
        g_holdDraining = false;
        g_clientExited = false; // never latch it into the idle published flags
    }
}

void AcBridge_ResetLoadGate() {
    // Character change (logout -> char-select -> relogin): drop a hold that belonged to the
    // now-gone character so it can't linger into the next session. teleport_seq stays
    // monotonic so UE's edge-detection never mistakes a reset for a repeat.
    //
    // Two callers, and the tick's is the authoritative one: it fires on the rising edge of the
    // confirmed out-of-world boundary, which IS the character change. input_apply's is kept because it
    // can notice the departure a little earlier, but it cannot be relied on alone -- it only runs when
    // an ACCmdInterp was already cached, so a hold begun before that first successful scan would
    // otherwise survive into the next character. Idempotent, so both firing is fine.
    //
    // A WITHHELD ACK IS NEVER DROPPED HERE, and the rule lives in this function rather than at a call
    // site precisely because there are two of them and input_apply's runs FIRST within a frame, so a
    // guard at the tick's site would not cover it. Such an ack has exactly two acceptable fates --
    // released on ue_ready, or released by the fail-safe -- and this function can produce neither: it
    // has no `shared` to test readiness with, and replaying from an arbitrary caller would resume the
    // server over a world UE has not streamed. So while one is pending, the hold that owns it stays
    // intact and the tick's ordinary release path finishes it, bounded by FAILSAFE_MS; only the
    // session-scoped client state below is reset. g_pendingAck itself is cleared solely by the paths
    // that actually deliver the ack.
    if (g_pendingAck) {
        g_holdDraining = true;  // keep it alive only far enough to deliver that ack; see the flag
    } else {
        g_active = false;
    }
    // Cleared either way: it is a per-transition VISUAL signal for UE, and republishing the gone
    // character's exit alongside a draining hold would read as a fresh inbound-exit edge.
    g_clientExited = false;
    // The authoritative SmartBox global is changing session underneath us. The dirty flag is REQUIRED, not
    // tidiness: this function has no `shared` and cannot publish, and clearing g_clientWarp alone makes
    // the tick's change-detector see invalid->invalid (no change) and publish NOTHING -- leaving
    // AC_TP_CLIENT_WARP set in shmem with a frozen warp until the next BeginHold, which UE would mirror as
    // a live arc that never advances.
    g_clientWarp = -1.0f;
    g_warpPubDirty = true;
    g_teleportStartReq = false;
    g_readyBaseline = 0;
    g_destLandblock = 0;
    g_destCellId = 0;
    g_lastCreatureMode = -1;
    g_clientModeValid = false;
    // NOTE: g_sawOutOfWorld is deliberately NOT cleared. It records that the CLIENT was observed at
    // character select, which stays true no matter what this reset does to gate state -- and this runs
    // on a path (input_apply's scan finding a fresh ACCmdInterp) that fires DURING login, where
    // discarding the observation would drop the very entry it exists for.
}

void AcBridge_TickLoadComplete(AcBridgeShared* shared) {
    if (!shared) return;

    // Seed the teleport seq from whatever is already published (ONCE per DLL load). g_teleportSeq is a
    // static that restarts at 0 on every reload, but the shmem section OUTLIVES an eject/reinject whenever
    // any reader still has it mapped -- so the counter would restart under a value UE has already latched
    // and the first teleport after a reload could republish a seq UE has SEEN. UE edge-detects this field,
    // so that transition is silently dropped: no hold, no ue_ready, and the ack strands to the fail-safe.
    // Live-caught 2026-07-16 (reload left shmem teleport_seq=1; the counter went 0->1 and republished 1),
    // and it only surfaces when the recall ALSO makes no landblock jump -- a same-cell recall -- because
    // the jump path would otherwise have started the hold anyway. Seeding keeps it monotonic.
    static bool s_seqSeeded = false;
    if (!s_seqSeeded) {
        s_seqSeeded = true;
        g_teleportSeq = shared->teleport.teleport_seq;
    }

    // Gate engages only while a live UE is driving input (enabled + fresh heartbeat).
    // Tracked here (the hook can't see `shared`); it changes slowly relative to the ~100 Hz
    // tick, so the small hook/tick race is benign.
    static uint32_t s_lastInputSeq = 0;
    static DWORD    s_lastInputTick = 0;
    DWORD now = GetTickCount();
    uint32_t inputSeq = shared->input.seq;
    if (inputSeq != s_lastInputSeq) { s_lastInputSeq = inputSeq; s_lastInputTick = now; }
    bool inputFresh = (now - s_lastInputTick) <= INPUT_STALE_MS;
    bool enabled = (shared->input.flags & AC_INPUT_ENABLED) != 0;
    g_gateEnabled = enabled && inputFresh;

    const uintptr_t base = ModBase();

    // The client's creature-mode readability, which is the SECOND, walk-independent half of the session
    // boundary below. ReadCreatureMode resolves the SmartBox and requires its player to match the global
    // player object, and at character select that fails: NOT because the player global is cleared -- it
    // is not, it keeps a stale pointer, which is why an earlier revision that tested that pointer for
    // null never confirmed the boundary at all and silently demoted every login back to the late ack
    // path (live-caught) -- but because the identity no longer matches. It is derived from entirely
    // different client state than the object walk, which is what makes the conjunction meaningful.
    const int cm = ReadCreatureMode(base);
    const bool modeValid = (cm >= 0);

    // The session boundary the world-entry edge below is scoped to. Read from the frame the publisher
    // has already put out (the same snapshot HookedFrameSleep reads), so at worst it lags by one frame
    // -- irrelevant to a boundary that lasts for as long as the character list is on screen. See the
    // latch's note for why a single observation is not enough.
    {
        const uint32_t frameIndex = (uint32_t)shared->control.active_index & 1u;
        const AcFrameHeader& header = shared->buffers[frameIndex].header;
        if (header.frame_index != g_lastCountedFrame) {
            g_lastCountedFrame = header.frame_index;
            // TWO independent sources must BOTH say out of world, on top of the debounce. The frame
            // flag alone is a walk result and goes false while the object table resolves; the mode
            // read alone has its own transient (a recycled SmartBox block). Both failing together for
            // several consecutive frames while the character is actually present is what would have to
            // happen to reach the destructive half of this boundary, and the ack replay below means
            // even that costs nothing.
            const bool inWorld = (header.flags & AC_FRAME_IN_WORLD) != 0u || modeValid;
            g_outOfWorldFrames = AcLoadGateFoldOutOfWorld(g_outOfWorldFrames,
                (header.flags & AC_FRAME_TRUNCATED) != 0u,
                inWorld,
                WORLD_ENTRY_CONFIRM_FRAMES);
            if (AcLoadGateOutOfWorldConfirmed(g_outOfWorldFrames, WORLD_ENTRY_CONFIRM_FRAMES)
                && !g_sawOutOfWorld) {
                // The RISING edge of the confirmed boundary, so this runs once per character change.
                // Any hold still live here belonged to a character that is now gone, which is exactly
                // the invariant AcBridge_ResetLoadGate exists for -- asserted on the signal that
                // actually means it rather than on input_apply's ACCmdInterp cache, whose reset cannot
                // fire at all for a hold that began before its first successful scan.
                //
                // Two sources agreeing is strong evidence, not proof, so this must never decide the
                // fate of a withheld ack -- discarding it stalls the character until ACE's 5-minute
                // watchdog, replaying it resumes the server over a world UE has not streamed, and both
                // are the failure this handshake exists to prevent. AcBridge_ResetLoadGate enforces
                // that itself (see it), leaving such a hold to its ordinary release path, so a wrong
                // boundary costs at most a stale hold draining for as long as delivering that ack
                // takes -- ordering, not a leak.
                AcBridge_ResetLoadGate();
                g_sawOutOfWorld = true;
            }
        }
    }

    // --- Portal-space exit sync (ADR 0012 P2) ---
    // Above the `!g_active` early-out so g_lastCreatureMode tracks the client's level CONTINUOUSLY, in and
    // out of a hold. That is what keeps the ON->OFF edge honest: the detector must have observed the ON
    // that precedes an OFF, and portal space can be on screen before our hold begins. (Publishing is still
    // gated on g_active below -- a CM_OFF outside a hold has no transition to belong to and is correctly
    // dropped. Earlier revisions of this comment claimed the placement was to CATCH such a CM_OFF; it is
    // not, and it never did.)
    {
#if AC_BRIDGE_PORTAL_TRACE
        static DWORD s_tracedTele = 0, s_tracedAck = 0;
        const DWORD teleTick = g_teleTick;
        if (teleTick != s_tracedTele) { s_tracedTele = teleTick; Trace("TELE_HOOK    0xF751 processed (teleport start)", teleTick); }
        const DWORD ackTick = g_ackTick;
        if (ackTick != s_tracedAck) { s_tracedAck = ackTick; Trace("ACK_WITHHELD client 0xA1 emitted (acclient local load done)", ackTick); }
#endif
        // cm / modeValid are read once above, for the session boundary; one read per tick.
        if (modeValid != g_clientModeValid) {
            g_clientModeValid = modeValid;
            // Publish loss/restoration of freshness even when the latched level and warp float do not move.
            g_warpPubDirty = true;
        }
        if (cm >= 0 && cm != g_lastCreatureMode) {
            const bool wasOn = (g_lastCreatureMode > 0);
            g_lastCreatureMode = cm;
            // v53 publishes the mode level as an explicit warp-direction discriminator. Force the
            // teleport channel dirty even if the warp float happens to repeat on this frame, so logout's
            // world->portal cut cannot depend on sampling a separate value change.
            g_warpPubDirty = true;
            Trace(cm ? "CM_ON        acclient portal space ON SCREEN"
                     : "CM_OFF       acclient portal space GONE (exit finished)", now);
            // Login's entry portal space just came up (see the world-entry latch above). Begin the hold
            // HERE, in lockstep with acclient, exactly as the 0xF751 hook does for a teleport -- that is
            // what gives the rest of this window a live transition to belong to: a non-zero destination
            // for UE's portal-bulk streaming, the CM_OFF publish below, and a withheld ACK. Consume the
            // latch either way, so this entry is claimed once; hold only while a live UE is driving, the
            // same rule the teleport path uses (with no UE there is nothing to sync, and an ack must not
            // be withheld).
            if (AcLoadGateIsWorldEntryEdge(cm, wasOn, g_sawOutOfWorld)) {
                g_sawOutOfWorld = false;
                if (g_gateEnabled && !g_active) {
                    Trace("WORLD_ENTRY  login portal space -> hold begun (no 0xF751)", now);
                    BeginHold(shared, now);
                }
            }
            // CM_OFF during a live hold: acclient just left portal space. Publish it NOW -- this is the
            // edge UE runs its exit on, ~1 s ahead of the ack replay. The hold itself is untouched: the
            // ack stays withheld until ue_ready/fail-safe exactly as before, so the server-side guarantee
            // (no resume over an unstreamed world) is unchanged; this only un-lags the VISUAL.
            if (cm == 0 && wasOn && g_active && !g_clientExited) {
                g_clientExited = true;
                PublishTeleport(shared, g_active, (uint32_t)(now - g_heldSince));
            }
        }

        // acclient's live exit distortion. Polled HERE, above the !g_active early-out, for the same reason
        // the creature_mode poll is: the arc does not fit inside the hold. Its teardown
        // (m_bUseViewDistance falling) lands AFTER the ack replay has already cleared g_active, and UE is
        // still running its world reveal at that point -- gating this on g_active would freeze the warp
        // mid-reveal at whatever value it last held.
        //
        // Republish on ANY change: this is a per-frame ramp, not an edge, so "publish only on change"
        // means ~60 publishes/sec for the ~2 s of an arc and nothing at all the rest of the time. The
        // seqlock makes a torn read impossible; a reader that misses a frame simply follows the next one.
        {
            const float warp = ReadClientWarp(base);
            const bool wasValid = (g_clientWarp >= 0.0f), isValid = (warp >= 0.0f);
            // Exact compare is deliberate: the client writes a new float or it does not, and any epsilon
            // would drop the small steps at the ends of the ramp (0.0023 -> 0.001) where the singularity is.
            // ADR 0044 SIM_ONLY: derive the exit edge from the arc's peak (the rise is the collapse,
            // the fall is the reveal; CM_OFF sits between). A small hysteresis keeps a single-step
            // wobble at the peak from firing early.
            if (AcBridge_RenderBypassSimOnly() && g_active && !g_clientExited && isValid) {
                if (warp > g_holdMaxWarp) g_holdMaxWarp = warp;
                else if (g_holdMaxWarp >= 0.25f && warp <= g_holdMaxWarp - 0.05f) {
                    g_clientExited = true;
                    Trace("CM_OFF       synthesized from the exit-warp peak (SIM_ONLY: no UI pass)", now);
                    g_warpPubDirty = true;
                }
            }
            if (isValid != wasValid || (isValid && warp != g_clientWarp) || g_warpPubDirty) {
                g_clientWarp = warp;
                g_warpPubDirty = false;
                // Preserve the published held_ms rather than zeroing it: this republishes ~60x/sec, and the
                // arc outlives the release (the client's world reveal is still running when the ack replays
                // and clears g_active), so passing 0 there would wipe the final held_ms diagnostic within a
                // frame of the release that produced it.
                PublishTeleport(shared, g_active,
                                g_active ? (uint32_t)(now - g_heldSince) : shared->teleport.held_ms);
            }
        }
    }

    // --- Early teleport-start detection (ADR 0012 P2 sync) ---
    // The HandlePlayerTeleport hook set g_teleportStartReq the instant the 0xF751 message was processed
    // (this same frame, before EndScene). Consume it and begin the hold NOW so UE's portal space starts
    // in lockstep with acclient's, instead of only when the ack is withheld (which, for a fast recall, is
    // already ~when acclient LEAVES portal space). One request == one new teleport, so this doubles as the
    // re-arm for a death->lifestone chain. Honored only while a live UE is driving (else nothing to sync).
    const bool teleReq = g_teleportStartReq;
    g_teleportStartReq = false;
    if (teleReq && g_gateEnabled) {
        BeginHold(shared, now); // bump teleport_seq, publish active, best-effort dest, ready baseline
    }

    // Fallback: the client acked but no start edge began a hold -- the teleport hook failed to install,
    // or login's CM_ON edge above was missed. Begin the hold now so the ack is still gated on UE
    // readiness. This is the correct-but-late path: by the time a login acks, acclient's portal space is
    // already over, so UE's exit has nothing left to stay in sync WITH. It is the safety net, not the
    // login path -- the world-entry arm above is.
    if (g_pendingAck && !g_active) {
        BeginHold(shared, now);
    }

    // v167 fast portal: only for a teleport this bridge holds for a live UE. A logout has no hold, and a
    // draining hold outlived its character, so neither can have its timers cut.
    AcBridge_SetPortalFast(g_gateEnabled && g_active && !g_holdDraining && shared->input.ue_fast_portal != 0u);

    if (!g_active) {
        return; // no transition in progress
    }

    // Track the destination as the reposition settles: an EARLY begin captured the pre-reposition cell
    // (old/torn), so refine g_destLandblock once the player's cell resolves. This is a dest UPDATE
    // only, NOT a re-arm -- a genuinely new teleport re-bumps teleport_seq via the rising edge above,
    // so the initial old->dest settle never double-bumps the seq (which would restart UE's transition).
    // ...but not while DRAINING. A draining hold outlived the character it belonged to and exists only
    // to deliver its ack; refining it would read the client's now-stale player pointer and adopt a cell
    // that has nothing to do with the transition being drained.
    const uint32_t curCell = ReadPlayerCell(base);
    const uint32_t curLb = (curCell >> 16) & 0xFFFFu;
    if (!g_holdDraining && curLb != 0 && curLb != g_destLandblock) {
        g_destCellId = curCell;
        g_destLandblock = curLb;
    }

    const uint32_t heldMs = (uint32_t)(now - g_heldSince);
    // UE is ready when it has bumped ue_ready_seq since the hold began AND the landblock it reports
    // matches this destination (guards a stale ready and a rapid re-teleport). By the time the client
    // has acked, the reposition has settled, so g_destLandblock is the real destination.
    // A DRAINING hold can only fail-safe. Its readiness baseline was reset with the session, so UE's
    // persisted ue_ready_seq would trivially count as "advanced" against zero, and the landblock it
    // last reported could match by coincidence or because the next session is entering the same block
    // -- either would replay the old ack on a readiness that was never published for it. UE readiness
    // for a destination whose character is gone is meaningless, so it is simply not consulted.
    const bool ueReady = !g_holdDraining
                         && (shared->input.ue_ready_seq != g_readyBaseline)
                         && g_destLandblock != 0
                         && shared->input.ue_ready_landblock == g_destLandblock;
    // The ack can only be REPLAYED once the client actually produced it (g_pendingAck) -- calling the
    // leaf before the client's local load is done would resume the server over an unloaded client.
    //
    // TWO CLOCKS, deliberately. The fail-safe budget is UE's streaming time, which only starts once the
    // ack exists to be withheld, so it runs from g_ackSince. heldMs runs from the hold BEGIN (0xF751) and
    // is the diagnostic + the aborted-teleport timer below. Collapsing them into one field is wrong now
    // that the early begin puts ~6.7 s between the two moments: on a chained teleport (death->lifestone)
    // hold B would begin while ack A is still pending, so the hook's `if (!g_pendingAck)` would skip
    // re-stamping and B's fail-safe would silently inherit B's hold-begin -- shrinking UE's budget by the
    // client's whole local-load time, in exactly the heavy cold-stream case the budget is for.
    // Stamped on EVERY ack (not just the first), so the newest ack always governs the deadline.
    const bool failsafe = AcLoadGateFailsafeElapsed(g_pendingAck, now, g_ackSince, heldMs, FAILSAFE_MS);

    if (g_pendingAck && (ueReady || failsafe)) {
        Trace(ueReady ? "REPLAY       0xA1 -> server (ue_ready; UE reveals on this)"
                      : "REPLAY       0xA1 -> server (FAIL-SAFE)", now);
        Replay();                 // call the original leaf -> 0xA1 reaches the server now
        g_pendingAck = false;
        g_active = false;
        g_holdDraining = false;   // delivered: the drain, if this was one, is over
        g_clientExited = false;   // don't leave AC_TP_CLIENT_EXITED latched into the idle published flags
        // status bit 4 (0x10) = last release was a fail-safe (diagnostic; visible in get_status)
        if (failsafe && !ueReady) shared->control.status |= 0x10u;
        PublishTeleport(shared, false, heldMs);
    } else if (!g_pendingAck && failsafe) {
        // Teleport started (early hold) but the client never acked within the fail-safe -- an
        // aborted/never-completing teleport. No ack was withheld, so nothing to replay; clear the hold
        // so UE reveals the world rather than stranding in portal space.
        g_active = false;
        g_holdDraining = false;
        g_clientExited = false;   // same invariant as the replay path: never latch it into idle flags
        // NOT status 0x10: nothing was released here (no ack existed). Marking a fail-safe RELEASE for an
        // aborted teleport just pollutes the diagnostic.
        PublishTeleport(shared, false, heldMs);
    } else if ((now - g_lastHeldPub) >= HELD_PUBLISH_MS) {
        g_lastHeldPub = now;      // refresh held_ms so UE sees progress
        PublishTeleport(shared, true, heldMs);
    }
}
