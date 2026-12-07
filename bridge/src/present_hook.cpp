// present_hook.cpp -- inline-hook IDirect3DDevice9::EndScene via MinHook and
// publish the world each frame.
//
// AC presents through IDirect3DSwapChain9::Present / EndScene (NOT device
// Present), and uses per-instance vtables, so a vtable swap doesn't work -- we
// inline-hook the shared EndScene code address (obtained from a throwaway HAL
// device's vtable[42]) so every call routes through us regardless of vtable.

#include <windows.h>
#include "client_module.h"
#include <d3d9.h>
#include <psapi.h>
#include <stdio.h>
#include <array>
#include "MinHook.h"
#include "present_hook.h"
#include "client_performance.h"
#include "client_display.h"
#include "object_walk.h"
#include "input_apply.h"
#include "idle_guard.h"
#include "lighting_apply.h"
#include "texmap_hook.h"
#include "playscript_hook.h"
#include "client_weather.h"
#include "device_rebuild.h"
#include "display_reset_guard.h"
#include "palette_restore.h"
#include "retail_camera.h"
#include "spell_hit_target.h"
#include "particle_capture.h"
#include "sound_hook.h"
#include "sound_egress.h"
#include "sound_control.h"
#include "overlay_capture.h"
#include "legacy_frame_capture.h"
#include "legacy_input.h"
#include "d3dservice_hook.h"
#include "loadcomplete_hook.h"
#include "portal_fast_hook.h"
#include "message_tap.h"
#include "ui_events_hook.h"
#include "retail_ui_layout.h"
#include "background_appraisal.h"
#include "world_name_query.h"
#include "retail_action.h"
#include "social_capture.h"
#include "server_dialog.h"
#include "barber_capture.h"
#include "trade_capture.h"
#include "minigame_capture.h"
#include "book_capture.h"
#include "inscription_capture.h"
#include "moveto_watchdog.h"
#include "inventory_operation.h"
#include "external_container_capture.h"
#include "vendor_capture.h"
#include "character_capture.h"
#include "preworld_capture.h"
#include "housing_capture.h"
#include "link_status.h"
#include "crafting_capture.h"
#include "unload_diag.h"
#include "render_bypass.h"
#include "sim_view_substitute.h"
#include "gpu_priority.h"
#include "window_hide.h"
#include "diag_log.h"
#include "dialog_log.h"

namespace {
    AcBridgeShared* g_shared = nullptr;
    DWORD g_lastPublish = 0;
    void* g_endsceneAddr = nullptr;
    bool  g_firedOnce = false;
    bool  g_overlayInstalled = false;
    bool  g_d3dsInstalled = false;
    bool  g_texmapInstalled = false;
    bool  g_playscriptInstalled = false;
    bool  g_messageTapInstalled = false;    // ADR 0059 stage 0 raw message ring (#5023)
    bool  g_clientWeatherInstalled = false; // v137 SkyDesc::CalcPresentDayGroup pin
    bool  g_retailCameraInstalled = false;  // v142 SmartBox::set_viewer pose swap
    bool  g_displayResetGuardInstalled = false; // #2943 RenderDeviceD3D::IsResetPossible gate
    bool  g_deviceRebuildInstalled = false;     // D3DPolyRender::RenderMeshSubset mesh migration
    bool  g_paletteRestoreInstalled = false;    // #3763 GraphicsResource::RestoreLostResources
    bool  g_dialogLogInstalled = false;         // #4079 the client's MessageBoxW slot
    bool  g_tradeInstalled = false;  // v144 trade event leaf detours
    bool  g_miniGameInstalled = false;  // v147 chess GameOver leaf detour
    bool  g_inventoryHooksInstalled = false;
    bool  g_craftingHooksInstalled = false;
    // #532: a client leaf hook directly observed on the EndScene thread that cannot present.
    // Teardown removes it under the render-thread park; a refused unload re-arms it. Its
    // remove() refuses while a call is in flight or once a foreign thread was seen in it.
    struct RenderLeafHook {
        bool* installed = nullptr;
        bool (*install)() = nullptr;
        bool (*remove)(DWORD renderThreadId) = nullptr;
        const char* refusalReason = "";
        bool removedForAttempt = false;
    };
    const size_t RENDER_LEAF_HOOK_COUNT = 9;
    // Same-thread client leaves removed under the park in this order, then re-armed in the same
    // order if the unload is refused. A fresh table per unload attempt: removedForAttempt is
    // that attempt's own record.
    std::array<RenderLeafHook, RENDER_LEAF_HOOK_COUNT> MakeRenderLeafHooks() {
        return {{
            {&g_texmapInstalled, &AcBridge_InstallTexMapHook,
             [](DWORD id) { return AcBridge_RemoveTexMapHook(id); },
             "TexMap leaf hook removal refused (active depth or foreign thread)"},
            {&g_playscriptInstalled, &AcBridge_InstallPlayScriptHook,
             [](DWORD id) { return AcBridge_RemovePlayScriptHook(id); },
             "PlayScript leaf hook removal refused (active depth or foreign thread)"},
            // SkyDesc::CalcPresentDayGroup is a pure leaf of GameSky::UseTime (floor() only).
            {&g_clientWeatherInstalled, &AcBridge_InstallClientWeatherHook, &AcBridge_RemoveClientWeatherHook,
             "client weather leaf hook removal refused (active depth or foreign thread)"},
            // SmartBox::set_viewer runs inside the physics update, never under EndScene; the eject
            // release has already let go, so the client's own pose passes through from here.
            {&g_retailCameraInstalled, &AcBridge_InstallRetailCameraHook, &AcBridge_RemoveRetailCameraHook,
             "retail camera set_viewer hook removal refused (active depth or foreign thread)"},
            // RenderDeviceD3D::IsResetPossible runs from SceneTool::PrepareGraphicsDevice at the top of
            // the iteration (device queries, or a device rebuild's reset sequence), never EndScene.
            {&g_displayResetGuardInstalled, &AcBridge_InstallDisplayResetGuard, &AcBridge_RemoveDisplayResetGuard,
             "display reset guard removal refused (active depth or foreign thread)"},
            {&g_deviceRebuildInstalled, &AcBridge_InstallDeviceRebuild, &AcBridge_RemoveDeviceRebuild, // world draw
             "device rebuild mesh hook removal refused (active depth or foreign thread)"},
            // GraphicsResource::RestoreLostResources runs inside a reset (the lost-device poll, a
            // display change, the device rebuild), all at the top of the iteration, never EndScene.
            {&g_paletteRestoreInstalled, &AcBridge_InstallPaletteRestore, &AcBridge_RemovePaletteRestore,
             "palette restore hook removal refused (active depth or foreign thread)"},
            // PlatformString::DisplayFinalString's MessageBoxW slot: a retail error dialog, raised
            // from a reset or another error path on the main thread. An open dialog refuses.
            {&g_dialogLogInstalled, &AcBridge_InstallDialogLog, &AcBridge_RemoveDialogLog,
             "retail dialog logger removal refused (a dialog is open)"},
            // PacketController's receive-queue and send entries run in the client's network pump
            // inside Client::UseTime, at the top of the iteration, never under EndScene.
            {&g_messageTapInstalled, &AcBridge_InstallMessageTap, &AcBridge_RemoveMessageTap,
             "message tap removal refused (active depth or foreign thread)"},
        }};
    }
    // Teardown handshake: the eject thread sets this to 1; the render thread (inside
    // the hook) releases any motion we started and sets it to 2. Release MUST run on
    // the render thread -- the only thread that calls into the client's movement code.
    volatile LONG g_releaseReq = 0;
    volatile LONG g_presentSerial = 0;
    // Teardown park rendezvous (entry-gap close). The eject thread requests a park while the
    // EndScene hook is still ENABLED; the render thread parks at the OUTERMOST detour frame's
    // TAIL (past its trampoline call) and acknowledges, then spins until released. This closes
    // a use-after-free a naive in-flight counter cannot: any counter bumped inside the detour
    // is only incremented AFTER the compiler prologue, so a render thread MinHook-suspended
    // between the inline jump and that increment is invisible to it -- a drain that observed 0
    // could free the trampoline out from under a detour about to call g_origEndScene (MinHook's
    // IP repair covers the target/trampoline, NOT a thread stopped inside our detour body).
    // Holding the render thread parked at the tail across the proven render-leaf hooks,
    // D3DService, FrameSleep, and EndScene guarantees no in-flight detour is about to dereference
    // one of those freed trampolines. The park is RELEASED before the remaining per-hook shutdowns,
    // whose broader call chains are not licensed by this rendezvous and in some cases drain with
    // unbounded waits. See AcBridge_RemovePresentHook.
    //
    // Two subtleties the design must honor:
    //  * NESTING (issue #453: ApplyInput -> SetCombatMode pumps a nested present, re-entering
    //    this detour). Only the OUTERMOST frame may park: an inner frame parking while the outer
    //    frame's own g_origEndScene call is still pending would let teardown free the trampoline
    //    before the outer calls it. g_endsceneDepth tracks nesting; park iff it returns to 0.
    //  * STALE ACK across a rolled-back attempt. The request carries a monotonic GENERATION and
    //    the ack echoes it, so a `parked` value left by an aborted park is never mistaken for a
    //    fresh acknowledgement (the eject waits for parked == the current generation).
    volatile LONG g_endsceneDepth   = 0;  // render: HookedEndScene nesting depth (park only at 0)
    volatile LONG g_endsceneParkGen = 0;  // eject: monotonic source of park generations
    volatile LONG g_endsceneParkReq = 0;  // eject: 0 = no park; else the requested generation
    volatile LONG g_endsceneParked  = 0;  // render: 0 = not parked; else the acked generation
    volatile LONG g_renderThreadId = 0;   // first directly-observed HookedEndScene thread
    volatile LONG g_renderThreadMismatch = 0; // latched if EndScene ever moves threads

    typedef HRESULT(STDMETHODCALLTYPE* EndSceneFn)(IDirect3DDevice9*);
    EndSceneFn g_origEndScene = nullptr;

    // #531: Device::DoFrameSleep (RVA 0x392b0; a no-arg void() frame limiter called at the tail
    // of Client::UseTime -- re/offsets/client-functions.md). We MinHook it purely to get a
    // per-frame main-thread callback that is NOT on the EndScene stack: cast.js's frida pump
    // wraps EndScene (its fOrigEndScene NativeFunction), so a native SetCombatMode driven from
    // inside HookedEndScene runs under frida's exceptor and gets aborted on a benign first-chance
    // exception. Driving it from here instead -- off the EndScene stack -- keeps it out of the
    // exceptor entirely (frida passes ordinary client exceptions through to the client's __except).
    const uint32_t DOFRAMESLEEP_RVA = 0x392b0;
    typedef void(__cdecl* FrameSleepFn)();
    FrameSleepFn g_origFrameSleep = nullptr;
    void* g_frameSleepAddr = nullptr;   // non-null once MH_CreateHook succeeded
    // Cross-thread: written by the install/eject thread, read by the render thread to pick
    // the pre-world producer (HookedFrameSleep vs the HookedEndScene fallback). volatile
    // LONG + Interlocked writes, like the teardown flags above, so the render thread cannot
    // observe a torn or stale value across a rollback re-arm.
    volatile LONG g_frameSleepEnabled = 0;  // tracks MH_EnableHook state (created != enabled)
    volatile LONG g_teardownPending = 0;    // ADR 0044: the unload path forces RENDER while it runs

    // ADR 0044: the bridge's per-iteration main-thread work, owned by the DoFrameSleep tick in
    // BOTH render modes (HookedEndScene only carries it as a fallback when this hook is not
    // enabled). Runs once per Client::UseTime iteration on the client's single thread -- the
    // same thread EndScene used to run it on -- at the tail of the iteration, after simulation
    // and before what used to be the draw. In SIM_ONLY there is no EndScene at all, so this is
    // the only place it could run; in RENDER it stops tying the mirror's cadence to the GPU.
    // The 100 Hz throttle and the seqlock single-writer invariant carry over unchanged.
    void MainThreadTick(AcBridgeShared* shared) {
        // Teardown: release any motion we started, on this (client) thread. The eject thread
        // writes g_shared=null BEFORE g_releaseReq=1, so once we observe the request the caller's
        // snapshot was null -- we never re-apply input in the same tick we release it.
        if (g_releaseReq == 1) { AcBridge_ReleaseAllInput(); AcBridge_LegacyInputReleaseAll(); AcBridge_RestoreLighting(); AcBridge_RestoreClientWeather(); AcBridge_RestoreRetailCamera(); AcBridge_ReleaseLoadCompleteHold(); g_releaseReq = 2; }
        // ADR 0044: the sound-hook and egress-sentinel reconciles used to ride EndScene only. In
        // SIM_ONLY EndScene never fires, so an enable/disable request (a rolled-back unload
        // re-enabling the sound hooks, for one) would wait for the next RENDER frame. This tick
        // is the same thread at a point provably outside every sound detour, so the same
        // quiescence argument holds; both are idempotent no-ops once converged.
        AcBridge_SoundHooksTick();
        AcBridge_EgressTick();
        if (!shared) return;
        if (!g_firedOnce) { g_firedOnce = true; shared->control.status |= 8u; }
        DWORD now = GetTickCount();
        if (now - g_lastPublish < 10) return;
        g_lastPublish = now;
        AcBridge_IdleGuardTick();
        // Apply debug lighting overrides BEFORE publishing, so this tick's mirror (GatherLighting
        // reads the same LightParms) already shows them.
        AcBridge_ApplyLighting(shared);
        AcBridge_PublishFrame(shared);
        // Drain captured play_script events into the shared ring (v20).
        AcBridge_PublishScriptEvents(&shared->script_events);
        // v134 (#2345 S2): drain the handled play-script types into their ring.
        AcBridge_PublishScriptTypeEvents(&shared->script_type_events);
        // ADR 0025 P2 (v61): drain captured SoundBuf::Play dispatches into the shared sound-event
        // ring. Same thread as the dispatch hook.
        AcBridge_PublishSoundEvents(&shared->sound_events);
        // ADR 0025 P2 PR-F: service the suppression/drain/readiness handshake and maintain the
        // retained-voice registry. Non-blocking, no I/O. hooksInstalled=false -> audio fail-closed.
        AcBridge_TickAudio(shared, AcBridge_SoundContextHooksInstalled());
        // Drain captured combat notifications into the UI-event ring (v28, ADR 0013).
        AcBridge_PublishUiEvents(&shared->ui_events);
        AcBridge_TickRetailChatHistory(*shared);
        // Drain captured item detail into its snapshot (v60, ADR 0017 P9b1).
        AcBridge_PublishItemDetails(
            &shared->inventory_extension.details, &shared->item_examine, &shared->item_use, &shared->item_inscription,
            &shared->item_lines, shared->inventory_extension.inventory.header.player_epoch);
        // Apply UE input (same thread AC drives movement from); edge-triggered.
        AcBridge_ApplyInput(shared);
        // ADR 0043 (v90): consume one MCP-published in-world action, ungated by the UE input path.
        // ADR 0044: everything EXCEPT CAPTURE_FRAME -- that one needs the live device and a
        // backbuffer, so it stays pending here (forcing RENDER) and the next EndScene dispatches it.
        AcBridge_ApplyActionMailbox(shared, nullptr, AC_ACTION_DISPATCH_ALL_BUT_CAPTURE);
        // ADR 0046 P3-14b (v98): answer one UE background-appraisal request (no selection). After
        // the mailbox, so an MCP appraise or @ command dispatched this tick starts its hold first.
        AcBridge_ApplyBackgroundAppraisal(shared);
        // World tooltip WT-2 (v115, #2199): answer one UE world-name request with the client's own name.
        AcBridge_ApplyWorldNameQuery(shared);
        // v154 (#3698): run UE's queued retail input actions through the client's own input dispatch.
        AcBridge_ApplyRetailActions(shared);
        // Drive the load handshake (ADR 0012): maintain the gate, publish AcTeleport, poll UE
        // readiness + fail-safe, replay the withheld ack.
        AcBridge_TickLoadComplete(shared);
    }

    // ADR 0044: decide the render mode for the coming iteration. Inputs are read here, on the
    // client thread, once per tick; the bypass detours read the applied mode on the same thread
    // next iteration, so a transition is always at an iteration boundary, never mid-frame.
    void EvaluateRenderMode(AcBridgeShared* shared) {
        AcRenderModeInputs in = {};
        in.bypass_installed = AcBridge_RenderBypassInstalled();
        in.frame_sleep_tick_live = g_frameSleepEnabled != 0;
        in.window_hidden_by_policy = AcBridge_WindowHideActive();
        in.dev_opt_in = AcBridge_RenderBypassDevOptIn();
        in.original_view_requested = AcBridge_LegacyFrameRawRequested() ||
                                     AcBridge_LegacyFrameClientUiHeld();
        // The producer ticks only behind the overlay Reset guard (HookedEndScene). Before the
        // first install attempt, rendering is what installs it; after a failed install the
        // producer can never tick, so forcing RENDER would buy nothing, every iteration.
        in.legacy_recovery_due = (!g_overlayInstalled || AcBridge_OverlayResetGuardInstalled()) &&
                                 AcBridge_LegacyFrameRecoveryRenderDue();
        in.capture_pending = AcBridge_ActionCapturePending();
        in.decal_loaded = AcBridge_RenderBypassDecalLoaded();
        in.decal_full_render = AcBridge_RenderBypassDecalFullRender();
        in.teardown_pending = g_teardownPending != 0;
        const AcRenderMode mode = AcBridge_RenderBypassApply(AcSelectRenderMode(in));
        if (shared) {
            uint32_t st = shared->control.status & ~(AC_STATUS_SIM_ONLY | AC_STATUS_WORLD_SKIP | AC_STATUS_GPU_REALTIME);
            if (mode == AC_RENDER_MODE_SIM_ONLY) st |= AC_STATUS_SIM_ONLY;
            else if (mode == AC_RENDER_MODE_WORLD_SKIP) st |= AC_STATUS_WORLD_SKIP;
            if (AcBridge_GpuSchedulingPriorityRealtime()) st |= AC_STATUS_GPU_REALTIME;
            shared->control.status = st;
            // #1443: hand the durable log this iteration's state. It logs only on a change or
            // the heartbeat interval, so the cost here is a handful of compares, and the
            // benefit is that a silent exit leaves a log whose tail says where the character
            // was, which mode was live, and how recently the loop ran.
            const AcBridgeFrame& frame = shared->buffers[shared->control.active_index & 1u];
            AcBridge_DiagNoteFrame(frame.header.frame_index,
                                   (frame.header.flags & AC_FRAME_IN_WORLD) != 0u,
                                   static_cast<int>(mode),
                                   frame.header.camera.cell_id,
                                   frame.header.camera.origin.x,
                                   frame.header.camera.origin.y,
                                   frame.header.camera.origin.z);
        }
    }

    void __cdecl HookedFrameSleep() {
        // Apply a pending MCP set-combat-mode request natively, off the EndScene stack. Gated on
        // g_shared so it no-ops during teardown. If SetCombatMode raises a first-chance exception,
        // the client's own __except handles it (no frida exceptor here) and control returns
        // normally -- so, unlike the EndScene path, nothing downstream is stranded.
        //
        // Depth guard: SetCombatMode may pump a NESTED EndScene (#453). That nested HookedEndScene
        // would otherwise be the outermost frame (depth 0->1) and could ACK the teardown park
        // while THIS DoFrameSleep detour is still on the stack -- teardown would then free
        // g_origFrameSleep under us. Holding g_endsceneDepth >0 across the call makes the nested
        // present non-outermost, so the park is acked only by a real EndScene when this detour is
        // NOT on the stack (making the under-park removal below sound). Safe to inc/dec here
        // because this runs off the exceptor -- the decrement is never stranded by an abort.
        // ADR 0044: the client is single-threaded, so this IS the thread EndScene runs on; learn it
        // here too so teardown's identity checks work in SIM_ONLY, where EndScene never fires.
        {
            const LONG tid = static_cast<LONG>(GetCurrentThreadId());
            const LONG observed = InterlockedCompareExchange(&g_renderThreadId, tid, 0);
            if (observed != 0 && observed != tid) InterlockedExchange(&g_renderThreadMismatch, 1);
        }
        AcBridgeShared* shared = g_shared; // snapshot (cleared to null on teardown)
        // The release request (g_releaseReq) is serviced inside MainThreadTick even when shared
        // is null: the eject thread clears g_shared first and then asks for the release.
        if (!shared) { InterlockedIncrement(&g_endsceneDepth); MainThreadTick(nullptr); InterlockedDecrement(&g_endsceneDepth); }
        if (shared) {
            InterlockedIncrement(&g_endsceneDepth);
            const uint32_t index =
                static_cast<uint32_t>(shared->control.active_index) & 1u;
            const bool inWorld =
                (shared->buffers[index].header.flags & AC_FRAME_IN_WORLD) != 0u;
            // Landscape transitions call the client's own CellManager reset and
            // may transitively present. Keep them under the same depth guard as
            // the other off-EndScene client calls so teardown cannot park a
            // nested EndScene while this FrameSleep detour remains on the stack.
            AcBridge_ClientPerformanceTick(
                AcBridge_LegacyFrameRequested(), inWorld);
            // #2836: a resolution change resets the client's device, so it runs here between
            // frames, and never while Original View is requested (it would cut the live frame).
            AcBridge_ClientDisplayTick(shared, inWorld, AcBridge_LegacyFrameRawRequested());
            AcBridge_DialogLogTick(); // #4079: keep retail's dialogs routed through the logger
            // v142 (#2892 P3): the pose and FOV the next frame's set_viewer swap takes, and the status.
            AcBridge_RetailCameraTick(shared, inWorld);
            AcBridge_SetCombatModeTick();
            // #877 char-gen crash: the pre-world operation dispatch must NOT run on the
            // EndScene stack. begin_create calls the client's QueueUiMode
            // (UI_MODE_CHARACTER_GENERATION), and switching UI mode MID-SCENE tears down and
            // rebuilds the render state that the in-flight EndScene is about to finish -- the
            // g_origEndScene call 0x18 bytes later then faults inside d3d9!EndScene on a null
            // deref (proven: QueueUiMode and the AV share one EndScene invocation, same
            // OverlayEndScene+0x543 <- acclient+0x1a0e2c caller chain). Driving it from here --
            // the tail of Client::UseTime, between frames, with no scene active -- is the same
            // fix (and the same reason) as SetCombatMode above.
            // v139 (#2903): the barber's session and UE's edit, through the page's own calls, which rebuild
            // its preview; between frames for the same reason as the pre-world dispatch below. Before it, so
            // the creation capture publishes the edited page this iteration.
            AcBridge_TickBarber(shared);
            // v144 (#3019): the trade session and UE's request, through ClientTradeSystem's own calls.
            AcBridge_TickTrade(shared);
            // v147 (#3225): the chess board and UE's request, through retail's mini-game window's own calls.
            AcBridge_TickMiniGame(shared);
            // v159 (#3987): the book being read and UE's request, through retail's book window's own calls.
            AcBridge_TickBook(shared);
            // v161 (#4010): UE's inscription for an item, through CM_Writing::Event_SetInscription.
            AcBridge_TickInscription(shared);
            // v151 (#3449): the player's move-to; a stalled one is cancelled as a movement key would.
            AcBridge_TickMoveTo(shared);
            AcBridge_TickPreWorld(shared, true);
            // ADR 0044: the publish / input / mailbox / load-handshake block, then the mode for
            // the coming iteration, then pacing (SIM_ONLY only; a no-op in RENDER).
            MainThreadTick(shared);
            EvaluateRenderMode(shared);
            InterlockedDecrement(&g_endsceneDepth);
        }
        if (g_origFrameSleep) g_origFrameSleep();
        AcBridge_RenderBypassPace();
    }

    // Prologue signature of Device::DoFrameSleep on the target build (mov al,[0x838197];
    // push esi; xor esi,esi) -- verified live. Per the repo rule (client-functions.md), refuse
    // to hook a hardcoded RVA whose bytes do not match, so a client-build drift patches nothing.
    const uint8_t FRAMESLEEP_SIG[] = { 0xA0, 0x97, 0x81, 0x83, 0x00, 0x56, 0x33, 0xF6 };

    bool AcBridge_InstallFrameSleepHook() {
        if (g_frameSleepAddr) {
            // Already created. Ensure ENABLED -- covers rollback after a teardown that disabled
            // the hook but then failed MH_RemoveHook (addr kept, enabled cleared).
            if (g_frameSleepEnabled) return true;
            const MH_STATUS e = MH_EnableHook(g_frameSleepAddr);
            const bool enabled = (e == MH_OK || e == MH_ERROR_ENABLED);
            InterlockedExchange(&g_frameSleepEnabled, enabled ? 1 : 0);
            return enabled;
        }
        HMODULE mod = AcClientModule();
        if (!mod) return false;
        uint8_t* target = reinterpret_cast<uint8_t*>(mod) + DOFRAMESLEEP_RVA;
        __try {
            for (size_t i = 0; i < sizeof(FRAMESLEEP_SIG); ++i)
                if (target[i] != FRAMESLEEP_SIG[i]) return false;  // prologue drifted -> refuse
        } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
        if (MH_CreateHook(target, reinterpret_cast<LPVOID>(&HookedFrameSleep),
                          reinterpret_cast<LPVOID*>(&g_origFrameSleep)) != MH_OK) return false;
        if (MH_EnableHook(target) != MH_OK) { MH_RemoveHook(target); return false; }
        g_frameSleepAddr = target;
        InterlockedExchange(&g_frameSleepEnabled, 1);
        return true;
    }

    // Remove the DoFrameSleep hook. Called UNDER the EndScene park (render thread held at the
    // EndScene tail, provably not in DoFrameSleep), so this render-thread inline hook is freed
    // with no in-flight detour -- the same entry-gap safety the D3DService removal relies on.
    // On a disable-that-cannot-remove, addr is kept and enabled cleared so a later rollback
    // re-enables it (and AcBridge_SetCombatModeReady reports not-ready meanwhile).
    bool AcBridge_RemoveFrameSleepHook() {
        if (!g_frameSleepAddr) return true;  // never installed
        const MH_STATUS d = MH_DisableHook(g_frameSleepAddr);
        if (d != MH_OK && d != MH_ERROR_DISABLED) return false;  // still fully hooked -> refuse
        InterlockedExchange(&g_frameSleepEnabled, 0);
        const MH_STATUS r = MH_RemoveHook(g_frameSleepAddr);
        if (r != MH_OK && r != MH_ERROR_NOT_CREATED) return false; // disabled but not freed -> refuse
        g_frameSleepAddr = nullptr;
        return true;
    }

    // Single-writer: AC's EndScene calls come from its one render thread, so the
    // throttle counters and the seqlock single-writer invariant hold.
    HRESULT STDMETHODCALLTYPE HookedEndScene(IDirect3DDevice9* dev) {
        const LONG tid = static_cast<LONG>(GetCurrentThreadId());
        const LONG observed = InterlockedCompareExchange(&g_renderThreadId, tid, 0);
        if (observed != 0 && observed != tid)
            InterlockedExchange(&g_renderThreadMismatch, 1);
        InterlockedIncrement(&g_presentSerial);
        // #531: set-combat-mode is applied from the DoFrameSleep hook (off the EndScene stack),
        // NOT here -- running SetCombatMode inside HookedEndScene put it under cast.js's frida
        // exceptor, which aborts it and strands render-thread state (g_endsceneDepth). See the
        // HookedFrameSleep note above.
        // Track nesting depth so only the OUTERMOST frame parks at the tail (see the park
        // rendezvous note above). AC can re-enter EndScene (issue #453) from a client call this
        // detour makes before its own g_origEndScene.
        InterlockedIncrement(&g_endsceneDepth);
        // ADR 0025 P2: service a pending sound-hook disable request ON the render thread.
        // Runs unconditionally (even during teardown, g_shared null) and is a cheap no-op
        // when idle. Because this executes inside EndScene, the render thread is provably
        // not in a sound detour, so a disable here proves quiescence for a later safe free.
        AcBridge_SoundHooksTick();
        // ADR 0025 P2 (PR-E): install/reconcile the DirectSound egress sentinel on the render
        // thread. Lazily resolves its target from a live buffer the dispatch fed, then a
        // cheap no-op once converged. Runs unconditionally (like the sound tick), even during
        // teardown, so the eject-thread rendezvous below is serviced.
        AcBridge_EgressTick();
        // ADR 0044: the per-iteration publish block lives in HookedFrameSleep now (MainThreadTick).
        // It runs from here ONLY as the fallback when the DoFrameSleep hook is not enabled (its
        // signature did not match, created-but-not-enabled, or disabled during teardown), so the
        // mirror never goes silently dead -- exactly the pre-world fallback rule (#877), widened.
        // In that fallback SIM_ONLY is never selected (the policy requires the tick), so EndScene
        // keeps firing. The release request is serviced inside MainThreadTick in both cases.
        if (!g_frameSleepEnabled) MainThreadTick(g_shared);
        AcBridgeShared* shared = g_shared; // snapshot (cleared to null on teardown)
        if (shared) {
            if (!g_firedOnce) { g_firedOnce = true; shared->control.status |= 8u; }
            // Install the Decal overlay capture once we have the real device (ADR 0008
            // B1a). vtable-swaps this device's EndScene slot to bracket Decal's overlay
            // pass; independent of our MinHook on the real EndScene code below.
            if (!g_overlayInstalled) { g_overlayInstalled = true; AcBridge_InstallOverlayCapture(dev, &shared->overlay); }
            // Decal re-hooks its EndScene vtable slot periodically, evicting our wrapper;
            // re-assert it every frame (cheap pointer compare) so capture stays live.
            else { AcBridge_ReassertOverlayHook(); }
            // D3DService world-marker mirroring (ADR 0008 B2b). Install once (MinHook is up + COM
            // is available on this render thread), then tick each frame to install deferred
            // ID3DObj setter hooks + publish the live marker set.
            if (!g_d3dsInstalled) { g_d3dsInstalled = true; AcBridge_InstallD3DServiceHook(&shared->markers); }
            AcBridge_D3DServiceTick();
            // ADR 0044 / ADR 0043: CAPTURE_FRAME is the one mailbox operation that needs the live
            // device. A pending capture forced this RENDER frame; dispatch it here, and only it.
            AcBridge_ApplyActionMailbox(shared, dev, AC_ACTION_DISPATCH_CAPTURE_ONLY);
            // #877 pre-world fallback when the FrameSleep tick is not carrying it (see above).
            if (!g_frameSleepEnabled) AcBridge_TickPreWorld(shared, false);
            // Dev-only: composite the captured overlay back onto the client's backbuffer so the
            // dev-visible acclient window shows Decal too. Runs HERE -- after Decal drew the
            // overlay onto our capture RT, before the real EndScene (scene still active) -- and
            // self-gates (no-op unless we redirected this frame + the window is visible).
            AcBridge_OverlayBlitBack(dev);
            AcBridge_LegacyInputTick();
        }
        const HRESULT result = g_origEndScene(dev);
        // ADR 0022 final-frame copy. Run after the real EndScene so StretchRect
        // is outside BeginScene/EndScene. The overlay wrapper has already let
        // compatible plugins draw directly into the requested backbuffer. Do
        // not allocate default-pool targets unless the Reset guard is live.
        if (shared && SUCCEEDED(result) && AcBridge_OverlayResetGuardInstalled()) {
            AcBridge_LegacyFrameTick(dev);
        } else if (shared) {
            AcBridge_LegacyFrameNoteSkippedTick();
        }
        // Teardown park (entry-gap close -- see the rendezvous note above). This tail runs AFTER
        // the trampoline call (g_origEndScene) has returned, so this frame will not touch the
        // trampoline again. Park ONLY when this is the outermost frame (depth back to 0): an
        // inner frame nested inside an outer frame whose g_origEndScene is still pending must
        // unwind normally, or teardown could free the trampoline before the outer calls it.
        const bool outermost = (InterlockedDecrement(&g_endsceneDepth) == 0);
        if (outermost) {
            // Snapshot the requested generation. If a park is pending, acknowledge THAT
            // generation and hold until it is released (parkReq cleared, or advanced to a newer
            // generation by a retry). Echoing the generation keeps a stale ack from a rolled-back
            // attempt from ever being read as a fresh acknowledgement. Sleep(1) (not a busy spin)
            // so a lower-priority eject thread is not starved on a single core. Bounded on the
            // eject side; no ack -> the unload is refused.
            const LONG req = g_endsceneParkReq;
            if (req != 0) {
                InterlockedExchange(&g_endsceneParked, req);
                while (g_endsceneParkReq == req) Sleep(1);
                InterlockedExchange(&g_endsceneParked, 0);
            }
        }
        return result;
    }

    // True if `addr` lies within the loaded module `modName`.
    bool AddrInModule(void* addr, const char* modName) {
        HMODULE m = GetModuleHandleA(modName);
        if (!m || !addr) return false;
        MODULEINFO mi = {};
        // K32GetModuleInformation lives in kernel32 (Win7+) -- avoids linking psapi.
        typedef BOOL(WINAPI* GMIFn)(HANDLE, HMODULE, LPMODULEINFO, DWORD);
        GMIFn gmi = (GMIFn)GetProcAddress(GetModuleHandleA("kernel32.dll"),
                                          "K32GetModuleInformation");
        if (!gmi || !gmi(GetCurrentProcess(), m, &mi, sizeof(mi))) return false;
        uintptr_t base = (uintptr_t)mi.lpBaseOfDll, a = (uintptr_t)addr;
        return a >= base && a < base + mi.SizeOfImage;
    }

    // Resolve the real d3d9!EndScene from a device-creation-hooking plugin's saved
    // original, WITHOUT creating a device. Decal saves it as the data export
    // `Inject.dll!EndSceneO`. Returns null if no such plugin/export is resolvable.
    void* PluginSavedEndScene() {
        HMODULE inj = GetModuleHandleA("Inject.dll"); // Decal's injected payload
        if (!inj) return nullptr;
        void** endSceneO = (void**)GetProcAddress(inj, "EndSceneO");
        if (endSceneO && *endSceneO && AddrInModule(*endSceneO, "d3d9.dll"))
            return *endSceneO;
        return nullptr;
    }

    // Resolve the EndScene code address to inline-hook. It MUST be the real
    // d3d9!EndScene, never a plugin's detour, for two reasons (see ADR 0008 B0(a)):
    //   1. Inline-patching a plugin's detour breaks that plugin's overlay rendering.
    //   2. Creating a throwaway HAL device to read vtbl[42] makes a plugin that hooks
    //      device CREATION (Decal) retarget its renderer onto our short-lived device,
    //      which we then release -- blanking its overlay (Virindi views vanish).
    // So: if a device-hooking plugin (Decal) is present, resolve via its saved original
    // and NEVER create a device; if that can't be resolved, FAIL (return null) rather
    // than fall back to device creation (which would re-arm the blanking bug). Only when
    // no such plugin is detected do we create a device and read vtbl[42] -- and even
    // then, if the slot is still hooked (addr outside d3d9), refuse rather than patch an
    // unknown detour. The chain we want:
    //   client -> plugin detour (draws overlay) -> saved EndScene -> our hook -> real.
    void* GetEndSceneAddr() {
        if (GetModuleHandleA("Inject.dll")) { // Decal present -> device-free ONLY
            void* real = PluginSavedEndScene();
            if (!real)
                AcBridge_DiagLog("Decal present but EndSceneO unresolved; "
                                 "refusing to create a device (would blank overlay)");
            return real; // null -> install fails visibly rather than blanking Decal
        }

        HMODULE d3d9mod = GetModuleHandleA("d3d9.dll");
        if (!d3d9mod) return nullptr;
        typedef IDirect3D9* (WINAPI* Create9Fn)(UINT);
        Create9Fn create9 = (Create9Fn)GetProcAddress(d3d9mod, "Direct3DCreate9");
        if (!create9) return nullptr;
        IDirect3D9* d3d = create9(D3D_SDK_VERSION);
        if (!d3d) return nullptr;
        HWND wnd = CreateWindowExW(0, L"STATIC", L"acbridge", WS_OVERLAPPED,
                                   0, 0, 1, 1, nullptr, nullptr,
                                   GetModuleHandleW(nullptr), nullptr);
        D3DPRESENT_PARAMETERS pp;
        ZeroMemory(&pp, sizeof(pp));
        pp.Windowed = TRUE;
        pp.SwapEffect = D3DSWAPEFFECT_DISCARD;
        pp.BackBufferFormat = D3DFMT_UNKNOWN;
        pp.hDeviceWindow = wnd;
        IDirect3DDevice9* dev = nullptr;
        // HAL only -- must match the game's device so EndScene's address is the
        // one the game actually calls.
        HRESULT hr = d3d->CreateDevice(D3DADAPTER_DEFAULT, D3DDEVTYPE_HAL, wnd,
            D3DCREATE_SOFTWARE_VERTEXPROCESSING | D3DCREATE_MULTITHREADED, &pp, &dev);
        void* addr = nullptr;
        if (SUCCEEDED(hr) && dev) {
            void** vtbl = *reinterpret_cast<void***>(dev);
            addr = vtbl[42]; // IDirect3DDevice9::EndScene
            dev->Release();
        }
        d3d->Release();
        if (wnd) DestroyWindow(wnd);
        // No known plugin, but if SOMETHING still hooked the slot (e.g. another overlay
        // we don't recognize), don't inline-patch its detour -- fail instead.
        if (addr && !AddrInModule(addr, "d3d9.dll")) {
            AcBridge_DiagLog("vtbl[42] hooked by an unrecognized module; "
                             "refusing to inline-hook a foreign detour");
            return nullptr;
        }
        return addr;
    }
}

void AcBridge_SetShared(AcBridgeShared* shared) { g_shared = shared; }

LONG AcBridge_GetPresentSerial() {
    return InterlockedCompareExchange(&g_presentSerial, 0, 0);
}

void* AcBridge_GetPresentTarget() { return g_endsceneAddr; }

DWORD AcBridge_GetRenderThreadId() {
    return static_cast<DWORD>(InterlockedCompareExchange(&g_renderThreadId, 0, 0));
}

// #531: is the off-EndScene set-combat-mode path actually armed? The AcBridge_RequestSetCombatMode
// export always exists (it is just a store), so cast.js cannot tell from its presence whether the
// DoFrameSleep hook (which applies the request) installed. If it did not, a posted request would
// never apply and set_combat_mode would burn its whole timeout. cast.js checks this and fails fast
// / uses the legacy path instead. g_frameSleepAddr is set only after a verified, enabled hook.
extern "C" __declspec(dllexport) int AcBridge_SetCombatModeReady() {
    return (g_frameSleepAddr != nullptr && g_frameSleepEnabled != 0) ? 1 : 0;
}

// #564: expose WHERE the DoFrameSleep hook is installed (or nullptr). Because the
// install validated the full 8-byte FRAMESLEEP_SIG prologue at this exact address,
// a caller that matches this address against a detour it sees there has proven the
// function identity without re-reading the (now-overwritten) prologue bytes.
void* AcBridge_FrameSleepHookAddr() {
    return (g_frameSleepAddr != nullptr && g_frameSleepEnabled != 0) ? g_frameSleepAddr : nullptr;
}

bool AcBridge_InstallPresentHook() {
    void* endscene = GetEndSceneAddr();
    if (!endscene) return false;
    if (MH_Initialize() != MH_OK) return false;
    if (MH_CreateHook(endscene, &HookedEndScene,
                      reinterpret_cast<LPVOID*>(&g_origEndScene)) != MH_OK) {
        MH_Uninitialize();
        return false;
    }
    if (MH_EnableHook(endscene) != MH_OK) {
        MH_RemoveHook(endscene);
        MH_Uninitialize();
        return false;
    }
    g_endsceneAddr = endscene;
    if (g_shared) g_shared->control._reserved[0] = (uint32_t)(uintptr_t)endscene;
    // Additive, best-effort: capture per-object texture-map overrides (MinHook is
    // now initialized). If this fails the bridge still publishes objects, just
    // without overrides -- so don't fail the whole install.
    // #532: an entry before the first EndScene retains its provisional thread id;
    // teardown compares that id with the later direct EndScene observation instead
    // of delaying or permanently skipping these features during a stalled frame.
    g_texmapInstalled = AcBridge_InstallTexMapHook();
    const bool frameSleepInstalled = AcBridge_InstallFrameSleepHook();
    // ADR 0044: the render-span bypass (SceneTool::StartFrame + SmartBox::Draw detours). Best
    // effort: without it the policy never selects SIM_ONLY and the client renders as before.
    if (!AcBridge_InstallRenderBypass())
        AcBridge_DiagLog("render bypass unavailable (prologue drift?); client keeps rendering");
    // #1439: the view state the skipped draw owned (viewer distance, landcell visibility) is
    // supplied from the publish walk while the world is not drawn. Best effort: without it the
    // bypass still works, but new particle emitters never emit in SIM_ONLY / WORLD_SKIP.
    else if (!AcBridge_InstallSimViewSubstitute())
        AcBridge_DiagLog("sim-only view substitute unavailable (client site drift?); new particles will not emit while the world draw is skipped");
    {
        char v[8] = {};
        const DWORD n = GetEnvironmentVariableA("AC_BRIDGE_SIM_ONLY", v, sizeof(v));
        AcBridge_RenderBypassSetDevOptIn(n == 1 && v[0] == '1');
        char w[8] = {};
        const DWORD m = GetEnvironmentVariableA("AC_BRIDGE_DECAL_FULL_RENDER", w, sizeof(w));
        AcBridge_RenderBypassSetDecalFullRender(m == 1 && w[0] == '1');
    }
    // #1438: the mirror is the foreground process and the GPU scheduler starves this one; REALTIME
    // class is what keeps EndScene at ~2 ms instead of ~450 ms while the player plays. Best effort.
    AcBridge_RaiseGpuSchedulingPriority();
    if (frameSleepInstalled && !AcBridge_InstallClientPerformanceHook())
        AcBridge_DiagLog("client-performance landscape hook unavailable");
    AcBridge_InstallLegacyInputHooks(); // ADR 0022 P2 UI-first ordered input
    g_playscriptInstalled = AcBridge_InstallPlayScriptHook(); // same additive best-effort contract
    g_messageTapInstalled = AcBridge_InstallMessageTap(); // ADR 0059 stage 0 (best-effort)
    g_clientWeatherInstalled = AcBridge_InstallClientWeatherHook(); // v137 weather day-group pin (best-effort)
    g_retailCameraInstalled = AcBridge_InstallRetailCameraHook(); // v142 retail camera override (best-effort)
    if (!g_retailCameraInstalled)
        AcBridge_DiagLog("retail camera hook unavailable (prologue drift?); the retail camera override will report UNAVAILABLE");
    if (!g_clientWeatherInstalled)
        AcBridge_DiagLog("client weather hook unavailable (prologue drift?); set_client_weather will refuse");
    g_displayResetGuardInstalled = AcBridge_InstallDisplayResetGuard(); // #2943 (best-effort)
    if (!g_displayResetGuardInstalled)
        AcBridge_DiagLog("display reset guard unavailable (prologue drift?); a sleeping display can still raise retail's Game Error");
    g_deviceRebuildInstalled = AcBridge_InstallDeviceRebuild(); // a device lost to an adapter change (best-effort)
    if (!g_deviceRebuildInstalled)
        AcBridge_DiagLog("device rebuild unavailable; a device lost to an RDP session change stays lost until a restart");
    g_paletteRestoreInstalled = AcBridge_InstallPaletteRestore(); // #3763 (best-effort)
    g_dialogLogInstalled = AcBridge_InstallDialogLog(); // #4079 (best-effort)
    if (!g_dialogLogInstalled)
        AcBridge_DiagLog("retail dialog logger unavailable (call site or slot drift?); retail dialogs go unlogged");
    if (!g_paletteRestoreInstalled)
        AcBridge_DiagLog("palette restore unavailable (prologue drift?); recolored parts lose their palette after a device reset");
    if (!AcBridge_InstallParticleCaptureHooks())
        AcBridge_DiagLog("particle lifecycle capture unavailable; world mirror remains live");
    AcBridge_InstallLoadCompleteHook(); // ADR 0012 load-handshake gate (best-effort)
    if (!AcBridge_InstallPortalFastHook()) // v167 fast portal for survey teleports (best-effort)
        AcBridge_DiagLog("fast portal unavailable (prologue drift?); survey teleports keep retail portal timing");
    AcBridge_InstallUiEventHooks();   // ADR 0013 combat notifications + target health (best-effort)
    AcBridge_InstallSocialHooks();    // ADR 0034 typed Fellowship invitation lifecycle
    if (!AcBridge_InstallServerDialogHooks()) // v138 server popups + yes/no questions (best-effort)
        AcBridge_DiagLog("server dialog hooks unavailable (prologue drift?); popups and yes/no questions stay in the client");
    if (!AcBridge_InstallBarberHooks()) // v139 retail's barber page, driven by UE (best-effort)
        AcBridge_DiagLog("barber hooks unavailable (prologue drift?); the barber stays in the client");
    g_tradeInstalled = AcBridge_InstallTrade(); // v144 secure trade, driven by UE (best-effort; trade event leaf detours)
    if (!g_tradeInstalled)
        AcBridge_DiagLog("trade calls unavailable (prologue drift?); trade stays in the client");
    g_miniGameInstalled = AcBridge_InstallMiniGame(); // v147 chess board, driven by UE (best-effort; GameOver leaf detour)
    if (!g_miniGameInstalled)
        AcBridge_DiagLog("mini-game calls unavailable (prologue drift?); the chess board stays in the client");
    if (!AcBridge_InstallBook()) // v159 the book being read, in UE (best-effort; no detour)
        AcBridge_DiagLog("book calls unavailable (prologue drift?); books stay in the client");
    if (!AcBridge_InstallInscription()) // v161 item inscriptions from UE (best-effort; no detour)
        AcBridge_DiagLog("inscription calls unavailable (prologue drift?); items cannot be inscribed from UE");
    g_inventoryHooksInstalled = AcBridge_InstallInventoryOperationHooks(); // ADR 0017 native rejection capture (best-effort)
    AcBridge_InstallExternalContainerHooks(); // ADR 0017 external close reasons (best-effort)
      AcBridge_InstallVendorHooks(); // ADR 0017 read-only vendor sessions (best-effort)
      AcBridge_InstallCharacterCaptureHook(); // ADR 0018 read-only character state
      AcBridge_InstallPreWorldHooks(); // ADR 0020 native creation verification
      if (!AcBridge_InstallHousingHook()) // ADR 0038 retained HouseData notice capture
          AcBridge_DiagLog("housing capture hooks unavailable; house and marker channels stay empty");
      AcBridge_InstallLinkStatusHook(); // ADR 0039 native ReturnPing telemetry
      g_craftingHooksInstalled = AcBridge_InstallCraftingHooks(); // ADR 0040 UST session
      // ADR 0025 P2: SoundManager context hooks, installed as a TRANSACTIONAL
      // (all-or-none) set. Unlike the best-effort siblings above, its return is
      // CHECKED -- but audio is fail-closed at the SUBSYSTEM level, not the bridge:
      // a failure leaves the world mirror + input live and only withholds audio
      // readiness (PR-F publishes AcAudioControl FAULT). Capture-only in PR-B:
      // no suppression, no publication yet.
      if (!AcBridge_InstallSoundContextHooks()) {
          AcBridge_DiagLog("[sound] context hooks failed to install "
                           "(fail-closed); bridge stays up, audio readiness withheld");
      }
      // ADR 0025 P2 PR-F: end the audio install WINDOW. Before this call, early EndScene ticks
      // that ran before the sound hooks were created must NOT fault; after it, hooks-not-installed
      // is a genuine failure the tick publishes as FAULT(install).
      AcBridge_AudioMarkInstallAttempted();
      // ADR 0025 P2 PR-F: start the stall watchdog (its own thread; separate from the
      // EndScene path so it MAY log). Safe to run even if the hooks failed -- with the
      // render thread ticking, no drain ever pends, so it never false-FAULTs. Stopped +
      // joined in the committed teardown section BELOW, before any hook/shmem teardown.
      AcBridge_StartAudioWatchdog(g_shared);
      return true;
}

bool AcBridge_RemovePresentHook() {
    // Stop publishing first so an in-flight HookedEndScene sees null and skips
    // publish/ApplyInput. Then ask the render thread (still hooked) to stop any motion
    // we started, so ejecting the bridge never leaves the character autonomously
    // walking. Every wait is bounded, but a timeout refuses unload rather than
    // freeing code or resources that may still be executing. On quiescence,
    // revert the inline patch and uninitialize the hook owners.
    AcBridgeShared* sharedBeforeRemoval = g_shared;
    // ADR 0044: leave SIM_ONLY before anything else. Every rendezvous below waits on the render
    // thread crossing EndScene, which SIM_ONLY never calls; forcing RENDER makes the next
    // iteration run the real render span, so EndScene fires again within a frame. Bounded: if
    // the present serial does not advance in 1 s the client is not iterating at all, and the
    // unload is refused like any other stalled rendezvous.
    InterlockedExchange(&g_teardownPending, 1);
    if (AcBridge_RenderBypassInstalled()) {
        const LONG serial0 = AcBridge_GetPresentSerial();
        bool ticking = false;
        for (int i = 0; i < 500 && !ticking; ++i) {
            if (AcBridge_GetPresentSerial() != serial0) { ticking = true; break; }
            Sleep(2);
        }
        if (!ticking) {
            InterlockedExchange(&g_teardownPending, 0);
            AcBridge_NoteUnloadRefusal("EndScene did not resume within 1 s after forcing RENDER for teardown");
            return false;
        }
    }
    const bool clientPerformanceWasAvailable = AcBridge_ClientPerformanceAvailable();
    const LONG clientPerformanceRestore = AcBridge_RequestClientPerformanceRestore(
        AcBridge_FrameSleepHookAddr() != nullptr);
    if (!AcBridge_WaitClientPerformanceRestore(clientPerformanceRestore, 2000)) {
        AcBridge_CancelClientPerformanceRestore(clientPerformanceRestore);
        char diag[160];
        AcBridge_ClientPerformanceRestoreDiag(diag, sizeof(diag));
        char reason[256];
        _snprintf_s(reason, sizeof(reason), _TRUNCATE,
                    "client-performance restore did not ack within 2 s (%s)", diag);
        InterlockedExchange(&g_teardownPending, 0); // ADR 0044: a refused unload must not leave RENDER forced
        AcBridge_NoteUnloadRefusal(reason);
        return false;
    }
    std::array<RenderLeafHook, RENDER_LEAF_HOOK_COUNT> leafHooks = MakeRenderLeafHooks();
    bool particlesRemovedForAttempt = false;
    bool inventoryRemovedForAttempt = false;
    bool craftingRemovedForAttempt = false;
    bool systemTextRemovedForAttempt = false;
    bool tradeRemovedForAttempt = false;
    bool miniGameRemovedForAttempt = false;
    bool bypassRemovedForAttempt = false;
    // #1438: the mode and GPU-class bits are re-derived by EvaluateRenderMode every tick, but no
    // tick runs against the mapping once g_shared is null. Restore the GPU class HERE, while the
    // mapping is still live, and publish exactly what took: the mode bits go (RENDER is already
    // forced), and 0x80 goes only if the driver accepted the restore -- a refused restore leaves
    // the process at REALTIME, so the bit stays. A rollback re-raises and the next tick
    // republishes the live values. A plain API call, nothing to rendezvous with.
    const bool gpuRestored = AcBridge_RestoreGpuSchedulingPriority();
    if (sharedBeforeRemoval) {
        uint32_t st = sharedBeforeRemoval->control.status & ~(AC_STATUS_SIM_ONLY | AC_STATUS_WORLD_SKIP);
        if (gpuRestored) st &= ~AC_STATUS_GPU_REALTIME;
        sharedBeforeRemoval->control.status = st;
    }
    g_shared = nullptr;
    // Every refusal names its gate: the first reason recorded per attempt is what the
    // ejector prints (#1414). Gates whose callee already recorded a more specific reason
    // (the overlay wrapper) keep that one; the tag here is the fallback.
    auto rollbackRemoval = [&](const char* reason) -> bool {
        AcBridge_NoteUnloadRefusal(reason);
        g_shared = sharedBeforeRemoval;
        AcBridge_RaiseGpuSchedulingPriority(); // #1438: the bridge stays; so does its GPU class
        // Cancel only a request the render thread has not completed. If it raced
        // us and published 2, leave that terminal alone; the next teardown still
        // writes a fresh request unconditionally below.
        InterlockedCompareExchange(&g_releaseReq, 0, 1);
        // Re-arm any same-thread leaf removed under the park before releasing that thread.
        // These flags are set only after a complete MH_RemoveHook, so their installers create
        // fresh trampolines. A failed re-arm still refuses the unload; the bridge stays mapped.
        for (RenderLeafHook& leaf : leafHooks) {
            if (leaf.removedForAttempt) {
                *leaf.installed = leaf.install();
                leaf.removedForAttempt = false;
            }
        }
        if (particlesRemovedForAttempt) {
            AcBridge_InstallParticleCaptureHooks();
            particlesRemovedForAttempt = false;
        }
        if (inventoryRemovedForAttempt) {
            g_inventoryHooksInstalled = AcBridge_InstallInventoryOperationHooks();
            inventoryRemovedForAttempt = false;
        }
        if (craftingRemovedForAttempt) {
            g_craftingHooksInstalled = AcBridge_InstallCraftingHooks();
            craftingRemovedForAttempt = false;
        }
        if (systemTextRemovedForAttempt) {
            AcBridge_InstallSystemTextHook();
            systemTextRemovedForAttempt = false;
        }
        if (tradeRemovedForAttempt) {
            g_tradeInstalled = AcBridge_InstallTrade();
            tradeRemovedForAttempt = false;
        }
        if (miniGameRemovedForAttempt) { g_miniGameInstalled = AcBridge_InstallMiniGame(); miniGameRemovedForAttempt = false; }
        // Release the render thread from the teardown park (if this refusal happened after
        // we parked it) so a refused eject leaves the bridge live and ticking. Harmless when
        // no park was requested. The park was requested only while EndScene was still enabled,
        // so releasing it here lets the render thread resume EndScene immediately. No drain of
        // g_endsceneParked is needed: the next attempt requests a NEW generation and waits for
        // that generation's ack, so a lingering ack from this aborted park is never accepted.
        InterlockedExchange(&g_endsceneParkReq, 0);
        // ADR 0025 P2: ask the render thread to re-enable the sound hooks (just sets the
        // desired state; the render reconciles it on its next EndScene tick, with no
        // eject-thread MinHook op) so a refused eject leaves the bridge capturing.
        AcBridge_RequestSoundEnable();
        // PR-E: likewise re-enable the egress sentinel so a refused eject keeps it watching.
        AcBridge_EgressRequestEnable();
        // PR-F: restart the stall watchdog if a refusal happened AFTER we stopped it (below,
        // before the park). Idempotent -- a no-op if it is still running (the common early
        // refusals), so a refused eject leaves the bridge fully live, watchdog included.
        AcBridge_StartAudioWatchdog(sharedBeforeRemoval);
        // #531: if this refusal happened after the FrameSleep hook was removed (below), re-arm it
        // so a still-live bridge keeps applying set_combat_mode. Idempotent (no-op if still hooked).
        AcBridge_InstallFrameSleepHook();
        // ADR 0044: re-arm the render bypass if it was removed under the park, and let the policy
        // pick SIM_ONLY again -- a refused eject leaves the bridge exactly as it was.
        if (bypassRemovedForAttempt) { AcBridge_InstallRenderBypass(); bypassRemovedForAttempt = false; }
        InterlockedExchange(&g_teardownPending, 0);
        if (clientPerformanceWasAvailable)
            AcBridge_InstallClientPerformanceHook();
        AcBridge_CancelClientPerformanceRestore(clientPerformanceRestore);
        return false;
    };
    // Restore every client-owned state while the render hook is still fully
    // installed. A later D3DService/overlay quiescence refusal must leave the
    // bridge loaded but never leave motion, lighting, or a load hold latched.
    if (g_endsceneAddr) {
        InterlockedExchange(&g_releaseReq, 1);
        for (int i = 0; i < 100 && g_releaseReq == 1; ++i) Sleep(2); // up to ~200 ms
        if (g_releaseReq != 2) return rollbackRemoval("render thread did not service the input/lighting release request within 200 ms (EndScene not ticking?)");
    }
    // The overlay Reset wrapper guards the legacy frame module's default-pool
    // targets. Release them after the render-thread fence and before removing
    // that wrapper. A refused unload rebuilds through normal Reset recovery.
    AcBridge_LegacyFrameReleaseDeviceResources();
    // Revert the overlay vtable swaps BEFORE tearing down the EndScene MinHook (the
    // overlay wrapper calls Decal's detour, which calls the MinHooked EndScene). This runs
    // while EndScene is still ticking: its quiescence uses a present-SERIAL fence that needs
    // the render thread to keep crossing EndScene, so it must precede the park (which stops
    // the render thread). The D3DService marker hooks, by contrast, are inline MinHooks with
    // the same entry-gap hazard as EndScene, so they are removed UNDER the park below.
    if (!AcBridge_RemoveOverlayCapture()) return rollbackRemoval("overlay capture wrapper did not quiesce");
    g_overlayInstalled = false;
    // ADR 0025 P2: quiesce the SoundManager context hooks via the render-thread
    // rendezvous BEFORE the EndScene teardown, while EndScene is still live (so
    // AcBridge_SoundHooksTick services the request on the render thread and PROVES no
    // sound detour is active). A failed/timed-out disable re-enables and refuses -- a
    // refused eject keeps the bridge capturing. Every EndScene refusal path below also
    // re-enables, and the trampolines are freed only after EndScene is fully removed
    // (all refusal points passed).
    // Not gated on "fully installed": a RETAINED failed-install leaves trampolines that
    // must also be quiesced + removed. The rendezvous + removal self-gate on whether any
    // hooks were created (RequestSoundDisable publishes OK immediately when there are none).
    if (g_endsceneAddr) {
        AcBridge_RequestSoundDisable();
        if (AcBridge_WaitSoundState(AC_SOUND_HOOKS_DISABLED, 2000) != AC_SOUND_HOOKS_DISABLED)
            return rollbackRemoval("sound context hooks did not reach DISABLED within 2 s"); // render did not converge to disabled
        // PR-E: quiesce the egress sentinel on the SAME render-thread rendezvous (its tick
        // runs inside EndScene, still live here). BOTH steps are mandatory and refusable, so
        // a failure rolls back + re-enables the swap rather than unloading unsafely:
        //   1. WaitState(DISABLED): the render thread restored the vtable slot (no new detour
        //      entries; the render thread -- the sole observed caller -- is proven not in the
        //      detour because it did the restore inside EndScene).
        //   2. WaitQuiesced: the in-flight fence drained, so no detour (e.g. a foreign-thread
        //      caller) is still executing. Only then may acbridge.dll be unloaded.
        AcBridge_EgressRequestDisable();
        if (AcBridge_EgressWaitState(AC_SOUND_HOOKS_DISABLED, 2000) != AC_SOUND_HOOKS_DISABLED)
            return rollbackRemoval("DirectSound egress sentinel did not reach DISABLED within 2 s");
        if (!AcBridge_EgressWaitQuiesced(2000))
            return rollbackRemoval("DirectSound egress detour still in flight after 2 s"); // a detour is still in flight -> refuse rather than UAF
    }
    if (g_endsceneAddr) {
        // ADR 0025 P2 PR-F: stop + JOIN the stall watchdog BEFORE parking the render thread.
        // Otherwise, once parked, the present serial freezes and the watchdog could mistake a
        // still-pending REPLAY request for a stall and fire a spurious FAULT + retained-buffer
        // Stop mid-teardown. Stopped here (past every refusal that keeps EndScene live); a later
        // rollback restarts it via rollbackRemoval. It reads only AcAudioRequest + its own
        // registry, so stopping it now does not affect the hook/park teardown below. A join
        // TIMEOUT refuses the unload (the thread may still touch shared/registry -- leak over
        // crash); the bridge stays live and a later teardown re-attempts the join.
        if (!AcBridge_StopAudioWatchdog()) return rollbackRemoval("audio stall watchdog thread did not join");
        // Park the render thread at the OUTERMOST detour frame's TAIL before touching any
        // render-thread MinHook. The reconcile above reported DISABLED (render not entering a
        // sound detour) and EndScene is still enabled/ticking, so the sole render thread reaches
        // the tail and acknowledges within a frame or two. Parking there -- past its trampoline
        // call -- is the entry-gap fix: it makes "no in-flight detour will touch the trampoline"
        // a PROOF, where an in-flight counter could only infer it and raced (a detour suspended
        // between the inline jump and its increment is invisible to such a counter, so a drain
        // could observe 0 and free the trampoline out from under it). The request carries a
        // fresh GENERATION so a `parked` value left by a rolled-back attempt is never mistaken
        // for this attempt's ack. No ack in ~2 s means the render thread is not ticking
        // (hung/stopped) -> refuse the unload, exactly as a sound-reconcile stall does.
        LONG parkGen;
        do { parkGen = InterlockedIncrement(&g_endsceneParkGen); } while (parkGen == 0);
        InterlockedExchange(&g_endsceneParkReq, parkGen);
        bool parked = false;
        for (int i = 0; i < 1000 && !parked; ++i) {
            if (g_endsceneParked == parkGen) { parked = true; break; }
            Sleep(2); // up to ~2 s
        }
        if (!parked) return rollbackRemoval("render thread did not ack the EndScene teardown park within 2 s"); // clears parkReq + re-enables sound + restores g_shared
        // The sole render thread is now held at the outermost tail: not in the entry gap, not in
        // any other render-thread detour (D3DService markers fire during g_origEndScene, already
        // returned here), and unable to re-enter. Remove the D3DService inline MinHooks now, UNDER
        // the park -- their own in-flight drain has the identical entry-gap hazard, which the park
        // forecloses. A failure still refuses cleanly (EndScene is not yet disabled).
          if (!AcBridge_RemoveD3DServiceHook()) return rollbackRemoval("D3DService marker hook removal failed under the park");
          g_d3dsInstalled = false;
        // #531: remove the DoFrameSleep hook here too -- it is a render-thread inline hook with
        // the same entry-gap hazard, and the park holds the render thread at the EndScene tail
        // (provably not in DoFrameSleep), so freeing it now is safe. Refuse (rollback) on failure,
        // exactly like D3DService, while EndScene is still enabled.
        if (!AcBridge_RemoveFrameSleepHook()) return rollbackRemoval("DoFrameSleep hook removal failed under the park");
        // ADR 0044: the render-span detours are main-thread inline hooks whose extent never
        // contains EndScene (the park is inside SceneTool::EndFrame, downstream of both), so
        // they come out under the same park. RENDER was forced at the top, so the originals ran.
        if (AcBridge_RenderBypassInstalled()) {
            if (!AcBridge_RemoveRenderBypass()) return rollbackRemoval("render bypass hook removal failed under the park");
            bypassRemovedForAttempt = true;
        }
        if (!AcBridge_RemoveClientPerformanceHook(AcBridge_GetRenderThreadId()))
            return rollbackRemoval("client-performance hook removal failed under the park");
          // #532: these client leaves are directly observed on the EndScene thread and
          // cannot transitively present. The outermost tail therefore proves none is an ancestor
          // of this parked frame. Each removal also refuses if its active depth is nonzero or a
          // foreign thread has ever been observed, closing the same MinHook entry-gap class as
          // EndScene without holding the park across unrelated, potentially blocking shutdowns.
          // ADR 0040's gmSalvageUI Open/Close pair joins this set: the bounded live-memory decode
          // reaches widget/session state only and contains no D3D Present/EndScene call path.
          const DWORD renderThreadId = AcBridge_GetRenderThreadId();
          if (renderThreadId == 0u ||
              InterlockedCompareExchange(&g_renderThreadMismatch, 0, 0) != 0) {
              return rollbackRemoval("EndScene thread identity changed or never observed; the "
                                     "render-thread park is not exclusive");
          }
          for (RenderLeafHook& leaf : leafHooks) {
              if (!*leaf.installed) {
                  continue;
              }
              if (!leaf.remove(renderThreadId)) return rollbackRemoval(leaf.refusalReason);
              *leaf.installed = false;
              leaf.removedForAttempt = true;
          }
          // Particle create/destruction may nest presentation: removal explicitly
          // refuses an active ancestor. Keep partial installs in this check too.
          if (AcBridge_ParticleCaptureHooksPresent()) {
              if (!AcBridge_RemoveParticleCaptureHooks(renderThreadId)) return rollbackRemoval("particle capture hook removal refused (active depth or foreign thread)");
              particlesRemovedForAttempt = true;
          }
          if (g_inventoryHooksInstalled) {
                if (!AcBridge_RemoveInventoryOperationHooks(renderThreadId)) return rollbackRemoval("inventory operation hook removal refused (active depth or foreign thread)");
                g_inventoryHooksInstalled = false;
                inventoryRemovedForAttempt = true;
          }
          if (g_craftingHooksInstalled) {
              if (!AcBridge_RemoveCraftingHooks(renderThreadId)) return rollbackRemoval("crafting hook removal refused (active depth or foreign thread)");
              g_craftingHooksInstalled = false;
              craftingRemovedForAttempt = true;
          }
          // v105: AddTextToScroll runs on every printed line and cannot present, so the park holds
          // the render thread outside it.
          if (!AcBridge_RemoveSystemTextHook(renderThreadId))
              return rollbackRemoval("system text hook removal refused (active depth or foreign thread)");
          systemTextRemovedForAttempt = true;
          // v144: trade event handlers run from the message pump (Trade edits, UI notices), never under EndScene.
          if (g_tradeInstalled) {
              if (!AcBridge_RemoveTradeHooks(renderThreadId)) { tradeRemovedForAttempt = true; return rollbackRemoval("trade event hook removal refused (active depth, foreign thread or a partial removal)"); }
              g_tradeInstalled = false;
              tradeRemovedForAttempt = true;
          }
          // v147: the mini-game GameOver notice runs from the message pump, never under EndScene.
          if (g_miniGameInstalled) {
              if (!AcBridge_RemoveMiniGameHooks(renderThreadId)) { miniGameRemovedForAttempt = true; return rollbackRemoval("mini-game GameOver hook removal refused (active depth, foreign thread or a refused removal)"); }
              g_miniGameInstalled = false;
              miniGameRemovedForAttempt = true;
          }
        // Disable then free the EndScene hook. MinHook's SuspendThread during these ops safely
        // stops the parked (Sleep-ing) render thread; its IP is inside our detour body, which
        // MinHook leaves untouched.
        const MH_STATUS disabled = MH_DisableHook(g_endsceneAddr);
        if (disabled != MH_OK && disabled != MH_ERROR_DISABLED)
            return rollbackRemoval("MH_DisableHook(EndScene) failed"); // still fully hooked -> release park, re-enable sound, refuse
        const MH_STATUS removed = MH_RemoveHook(g_endsceneAddr);
        if (removed != MH_OK && removed != MH_ERROR_NOT_CREATED) {
            // Disabled but not removed. Restore the live hook and refuse if we can; if even
            // that fails the teardown is unrecoverable. Release the park on EITHER path so the
            // render thread is never left spinning.
            if (MH_EnableHook(g_endsceneAddr) == MH_OK) return rollbackRemoval("MH_RemoveHook(EndScene) failed; hook re-enabled");
            InterlockedExchange(&g_endsceneParkReq, 0);
            AcBridge_NoteUnloadRefusal("MH_RemoveHook(EndScene) failed and re-enable failed; teardown unrecoverable");
            return false;
        }
        g_endsceneAddr = nullptr;
        // ADR 0025 P2 PR-F: release the retained-voice registry's AddRef'd COM buffers. The
        // watchdog was already stopped + joined BEFORE the park (above), and the render thread
        // is parked, so nothing accesses the registry concurrently here.
        AcBridge_ReleaseRetainedVoices();
        // Committed past the last EndScene refusal point. Free the sound trampolines now (already
        // quiesced by the disable rendezvous above, and the render is parked regardless).
        AcBridge_RemoveSoundContextHooks();
        // PR-E: the egress sentinel's vtable slot was already RESTORED and its in-flight fence
        // DRAINED by the mandatory, refusable rendezvous above (before EndScene teardown), so
        // this is a defensive idempotent no-op restore -- the committed section takes no new
        // refusal on it.
        AcBridge_EgressRemove();
    } // END EndScene park scope -- the release/drain below is DELIBERATELY outside this block so it
      // runs on every teardown attempt (see the retry note below). Do NOT move it back inside.
    // RELEASE the park and drain it -- UNCONDITIONALLY, independent of g_endsceneAddr (which was
    // cleared mid-block after MH_RemoveHook). The entry-gap UAF this park closes is specific to the
    // EndScene + D3DService inline trampolines freed under it; that work is done. Release BEFORE the
    // trailing per-hook shutdowns so the render thread is NOT held across them: several
    // (external/vendor/preworld) deliberately drain their own callbacks with UNBOUNDED waits, and
    // holding the parked render thread across an unbounded wait would wedge the client (a blocking
    // wait reached through the eject drain is a known unload-wedge hazard). Those hooks manage their
    // own quiescence and tear down unparked, exactly as before this change.
    //
    // This MUST run on every attempt, not just when g_endsceneAddr is set: a prior attempt that
    // acked the park but then timed out on this drain (render externally suspended) leaves
    // g_endsceneParked nonzero AND g_endsceneAddr null. AcBridge_PrepareForUnload resets on that
    // refusal and can retry; the retry skips the park block (addr null), so if the drain were gated
    // on g_endsceneAddr the retry would sail past to MH_Uninitialize + a true return and FreeLibrary
    // could unmap a HookedEndScene frame still parked from the earlier attempt. So drain here every
    // time and refuse again until the render thread has provably left the park loop. No-op when
    // nothing ever parked (parked already 0 -> instant).
    InterlockedExchange(&g_endsceneParkReq, 0);
    bool released = false;
    for (int i = 0; i < 1000 && !released; ++i) {
        if (g_endsceneParked == 0) { released = true; break; }
        Sleep(1);
    }
    if (!released) {
        AcBridge_NoteUnloadRefusal("render thread did not leave the teardown park within 1 s");
        return false;
    }
      // Trailing per-hook shutdowns run UNPARKED (render thread resumed; EndScene now routes to the
      // original). Their call chains are not proven leaf-safe for the EndScene park; some can pump a
      // nested present and external/vendor/preworld deliberately wait without a bound. Every ordinary
      // removal is still status-checked so a live patch can never survive into MH_Uninitialize.
      AcBridge_LegacyFrameShutdown();
      if (!AcBridge_ShutdownLegacyInputHooks()) { AcBridge_NoteUnloadRefusal("legacy input hook shutdown failed"); return false; }
      if (!AcBridge_RemoveLoadCompleteHook()) { AcBridge_NoteUnloadRefusal("load-complete hook removal failed"); return false; } // release already happened on render thread
      if (!AcBridge_RemovePortalFastHook()) { AcBridge_NoteUnloadRefusal("fast portal hook removal failed"); return false; } // v167
      if (!AcBridge_RemoveUiEventHooks()) { AcBridge_NoteUnloadRefusal("UI event hook removal failed"); return false; } // combat/health hooks
      if (!AcBridge_RemoveSocialHooks()) { AcBridge_NoteUnloadRefusal("social hook removal failed"); return false; } // Fellowship invite hooks
      if (!AcBridge_RemoveServerDialogHooks()) { AcBridge_NoteUnloadRefusal("server dialog hook removal failed"); return false; } // v138 popup + yes/no hooks
      if (!AcBridge_RemoveBarberHooks()) { AcBridge_NoteUnloadRefusal("barber hook removal failed"); return false; } // v139 barber notice hook
      AcBridge_ShutdownExternalContainerHooks();
        AcBridge_ShutdownVendorHooks();
        if (!AcBridge_RemoveCharacterCaptureHook()) { AcBridge_NoteUnloadRefusal("character capture hook removal failed"); return false; }
      AcBridge_PreWorldShutdown();
      AcBridge_RemoveHousingHook();
      AcBridge_RemoveLinkStatusHook();
      // Frees MinHook's own buffers after every hook is individually removed above. Treat a real
      // failure as an unload REFUSAL: a MinHook left partially initialized with live trampolines
      // must not be unmapped. MH_ERROR_NOT_INITIALIZED is benign (e.g. a retry after a prior
      // partial teardown, or EndScene never installed) -- MinHook simply was not up.
      const MH_STATUS uninit = MH_Uninitialize();
      if (uninit != MH_OK && uninit != MH_ERROR_NOT_INITIALIZED) {
          AcBridge_NoteUnloadRefusal("MH_Uninitialize failed; MinHook partially torn down");
          return false;
      }
    // The render thread left HookedEndScene when the park released above and has rendered through
    // the original EndScene since; only the detour's own epilogue window remains before this DLL
    // unmaps on the true return -- the same tiny pre-return window the pre-park drain also left.
    // A brief settle makes that epilogue overwhelmingly likely to have retired; fully closing it
    // would need a loader-level IP check in the ejector (tracked separately, not in this change).
    Sleep(2);
    InterlockedExchange(&g_teardownPending, 0);
    return true;
}
