// dllmain.cpp -- entry point for the x86 bridge DLL injected into acclient.exe.
//
// The init thread maps the shared region and installs the per-frame hook
// (EndScene), which walks CObjectMaint and double-buffers the world out.
//
// IMPORTANT: we do NOT do real work inside DllMain (loader lock). DLL_PROCESS_
// ATTACH only spins up an init thread; mapping + hooking happen there.

#include <windows.h>
#include "ac_bridge_protocol.h"
#include "bridge_instance.h"
#include "present_hook.h"
#include "sound_hook.h"
#include "sound_control.h"
#include "overlay_capture.h"
#include "legacy_frame_capture.h"
#include "legacy_input.h"
#include "idle_guard.h"
#include "fps_unthrottle.h"
#include "pointer_align_fix.h"
#include "window_hide.h"
#include "inventory_operation.h"
#include "ui_events_hook.h"
#include "character_capture.h"
#include "preworld_capture.h"
#include "character_operation.h"
#include "item_shortcut.h"
#include "player_options.h"
#include "spellbook.h"
#include "retail_ui_layout.h"
#include "social_capture.h"
#include "server_dialog.h"
#include "barber_capture.h"
#include "trade_capture.h"
#include "spell_endowment.h"
#include "minigame_capture.h"
#include "book_capture.h"
#include "inscription_capture.h"
#include "moveto_watchdog.h"
#include "journal_capture.h"
#include "title_capture.h"
#include "housing_capture.h"
#include "link_status.h"
#include "crafting_capture.h"
#include "particle_capture.h"
#include "unload_diag.h"
#include "diag_log.h"
#include "exit_watch.h"
#include "message_tap.h"

#if defined(_M_IX86)
#pragma comment(linker, "/EXPORT:AcBridge_PrepareForUnload=_AcBridge_PrepareForUnload@4")
#pragma comment(linker, "/EXPORT:AcBridge_SetFullBackbufferProbe=_AcBridge_SetFullBackbufferProbe@4")
#pragma comment(linker, "/EXPORT:AcBridge_GetFullBackbufferProbeStat=_AcBridge_GetFullBackbufferProbeStat@4")
#endif

namespace {
    HANDLE         g_mapping = nullptr;
    HANDLE         g_legacy_mapping = nullptr;
    HANDLE         g_input_mutex = nullptr;
    HANDLE         g_instance_claim = nullptr;  // bridge_instance.h; held until the client exits
    AcBridgeShared* g_shared = nullptr;
    AcLegacyFrameShared* g_legacy_frames = nullptr;
    HANDLE         g_init_thread = nullptr;
    volatile LONG  g_unload_state = 0; // 0=live, 1=preparing, 2=prepared

    // Map (creating if needed) the shared region all three processes use, and
    // initialize the control block. Returns false on failure (logged via
    // OutputDebugString so the bridge is never *silently* dead).
    //
    // Two cross-context hazards drove the security/namespace choices here:
    //   1) When acclient runs under a restricted/sandboxed token, the section's
    //      DEFAULT DACL is locked to that one restricted SID, so no other process
    //      (even the same user/session) can open it -- readers get ERROR_ACCESS_
    //      DENIED. We attach an explicit permissive SECURITY_ATTRIBUTES carrying a
    //      NULL DACL (grants everyone access). A null DACL is acceptable: this is a
    //      local dev IPC channel, not a security boundary.
    //   2) The Local\ namespace is per-logon-session, so a reader in another
    //      session (the host-context MCP server) sees ERROR_FILE_NOT_FOUND. We
    //      create the section in the Global\ namespace so it crosses sessions.
    //      Creating Global\ needs SeCreateGlobalPrivilege (interactive sessions
    //      have it; a stripped token may not) -- if that fails we fall back to the
    //      Local\ name and log it, so the bridge still works same-session.
    bool MapSharedState() {
        // Permissive descriptor with a null DACL (NULL == grant everyone). The
        // SECURITY_DESCRIPTOR only needs to outlive the CreateFileMapping call, so
        // a stack local is fine; the kernel copies it into the object's security.
        SECURITY_DESCRIPTOR sd;
        SECURITY_ATTRIBUTES sa;
        SECURITY_ATTRIBUTES* psa = nullptr;
        if (InitializeSecurityDescriptor(&sd, SECURITY_DESCRIPTOR_REVISION) &&
            SetSecurityDescriptorDacl(&sd, TRUE, nullptr, FALSE)) {
            sa.nLength = sizeof(sa);
            sa.lpSecurityDescriptor = &sd;
            sa.bInheritHandle = FALSE;
            psa = &sa;
        } else {
            AcBridge_DiagLog("building null-DACL security descriptor failed; "
                             "using default security");
        }

        // #4238: this client's instance, so a second client on the machine gets its own names.
        // The host hands it over in the environment; otherwise claim the first free one. The
        // claim handle is never closed: a reload keeps the instance (the environment names it)
        // and Windows releases the claim when the client exits.
        unsigned instance = 0u;
        if (AcBridgeInstance_FromEnvironment(&instance)) {
            bool bExisted = false;
            if (!g_instance_claim) {
                g_instance_claim = AcBridgeInstance_Open(instance, &bExisted);
            }
        } else if (!AcBridgeInstance_ClaimFree(0u, &instance, &g_instance_claim)) {
            AcBridge_DiagLog("every bridge instance is taken; sharing instance 0");
            instance = 0u;
        }
        AcBridgeInstance_SetEnvironment(instance);
        char stateName[64], stateNameLocal[64], mutexName[64], mutexNameLocal[64];
        char legacyName[64], legacyNameLocal[64];
        if (!AcBridge_InstanceName(stateName, sizeof(stateName), AC_BRIDGE_SHMEM_NAME, instance) ||
            !AcBridge_InstanceName(stateNameLocal, sizeof(stateNameLocal), AC_BRIDGE_SHMEM_NAME_LOCAL, instance) ||
            !AcBridge_InstanceName(mutexName, sizeof(mutexName), AC_BRIDGE_MUTEX_NAME, instance) ||
            !AcBridge_InstanceName(mutexNameLocal, sizeof(mutexNameLocal), AC_BRIDGE_MUTEX_NAME_LOCAL, instance) ||
            !AcBridge_InstanceName(legacyName, sizeof(legacyName), AC_LEGACY_FRAME_SHMEM_NAME, instance) ||
            !AcBridge_InstanceName(legacyNameLocal, sizeof(legacyNameLocal), AC_LEGACY_FRAME_SHMEM_NAME_LOCAL, instance)) {
            AcBridge_DiagLog("bridge instance names do not fit");
            return false;
        }
        AcBridge_DiagLogf("bridge instance %u (%s)", instance, stateName);

        const DWORD size = static_cast<DWORD>(sizeof(AcBridgeShared));
        // Prefer Global\ (cross-session); fall back to Local\ if Global is denied
        // (no SeCreateGlobalPrivilege under a stripped token).
        const char* inputMutexName = mutexName;
        g_mapping = CreateFileMappingA(
            INVALID_HANDLE_VALUE, psa, PAGE_READWRITE, 0, size, stateName);
        if (g_mapping == nullptr) {
            AcBridge_DiagLog("CreateFileMapping(Global) failed; "
                             "falling back to Local namespace");
            g_mapping = CreateFileMappingA(
                INVALID_HANDLE_VALUE, psa, PAGE_READWRITE, 0, size, stateNameLocal);
            inputMutexName = mutexNameLocal;
        }
        if (g_mapping == nullptr) {
            AcBridge_DiagLog("CreateFileMapping failed");
            return false;
        }
        g_shared = static_cast<AcBridgeShared*>(
            MapViewOfFile(g_mapping, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(AcBridgeShared)));
        if (g_shared == nullptr) {
            AcBridge_DiagLog("MapViewOfFile failed");
            CloseHandle(g_mapping);
            g_mapping = nullptr;
            return false;
        }
        g_input_mutex = CreateMutexA(psa, FALSE, inputMutexName);
        if (g_input_mutex == nullptr) {
            AcBridge_DiagLog("CreateMutex(input) failed");
            UnmapViewOfFile(g_shared);
            g_shared = nullptr;
            CloseHandle(g_mapping);
            g_mapping = nullptr;
            return false;
        }
        const DWORD current_pid = GetCurrentProcessId();
        const bool new_writer_process =
            g_shared->control.writer_pid != 0u &&
            g_shared->control.writer_pid != current_pid;
        if (new_writer_process) {
            // A long-lived reader can keep the named section alive after the
            // old client exits. Never expose that process's last in-world
            // frames through the new pre-world client.
            memset(g_shared->buffers, 0, sizeof(g_shared->buffers));
        }
        // Clear a previous writer's readiness before publishing this PID. The
        // interlocked store orders it before identity publication to host readers.
        InterlockedExchange(reinterpret_cast<volatile LONG*>(&g_shared->control.status), 0);
        g_shared->control.magic       = AC_BRIDGE_MAGIC;
        g_shared->control.version     = AC_BRIDGE_PROTOCOL_VERSION;
        g_shared->control.active_index = 0;
        g_shared->control.writer_pid  = current_pid;
        g_shared->control.max_objects = AC_BRIDGE_MAX_OBJECTS;

        // ADR 0017 P0: publish the exact-schema inventory directory before any
        // producer starts. Preserve retained mailbox/result bytes across a DLL
        // reload and advance bridge_epoch; zero is the reset sentinel.
        AcInventoryExtension& ext = g_shared->inventory_extension;
        const uint32_t previousBridgeEpoch =
            ext.header.magic == AC_INVENTORY_EXTENSION_MAGIC &&
            ext.header.schema == AC_INVENTORY_EXTENSION_SCHEMA &&
            ext.header.byte_size == sizeof(AcInventoryExtension)
                ? ext.header.bridge_epoch : 0u;
        ext.header.magic = AC_INVENTORY_EXTENSION_MAGIC;
        ext.header.schema = AC_INVENTORY_EXTENSION_SCHEMA;
        ext.header.byte_size = sizeof(AcInventoryExtension);
        ext.header.bridge_epoch = previousBridgeEpoch + 1u;
        if (ext.header.bridge_epoch == 0u) {
            ext.header.bridge_epoch = 1u;
        }
        ext.header.inventory_offset = offsetof(AcInventoryExtension, inventory);
        ext.header.inventory_size = sizeof(AcInventorySnapshot);
        ext.header.external_offset = offsetof(AcInventoryExtension, external);
        ext.header.external_size = sizeof(AcExternalContainerSnapshot);
        ext.header.vendor_offset = offsetof(AcInventoryExtension, vendor);
        ext.header.vendor_size = sizeof(AcVendorSnapshot);
        ext.header.detail_offset = offsetof(AcInventoryExtension, details);
        ext.header.detail_size = sizeof(AcItemDetailSnapshot);
        ext.header.mailbox_offset = offsetof(AcInventoryExtension, mailbox);
        ext.header.mailbox_size = sizeof(AcInventoryOperationMailbox);
        ext.header.results_offset = offsetof(AcInventoryExtension, results);
        ext.header.results_size = sizeof(AcInventoryOperationResults);
        ext.inventory.header.schema = AC_INVENTORY_SNAPSHOT_SCHEMA;
        ext.inventory.header.byte_size = sizeof(AcInventorySnapshot);
        ext.external.header.schema = AC_EXTERNAL_SNAPSHOT_SCHEMA;
        ext.external.header.byte_size = sizeof(AcExternalContainerSnapshot);
        ext.vendor.header.schema = AC_VENDOR_SNAPSHOT_SCHEMA;
        ext.vendor.header.byte_size = sizeof(AcVendorSnapshot);
        ext.details.schema = AC_ITEM_DETAIL_SCHEMA;
        ext.details.byte_size = sizeof(AcItemDetailSnapshot);
        // ADR 0017 P9b1: details deliberately do NOT survive a reload. They have no
        // authoritative state to reconcile against, and invariant 10 kills every IID
        // across an epoch. Clearing goes through the seqlock because the blanket buffer
        // memset above only runs for a NEW writer process -- a DLL reload keeps the PID
        // and a reader may be mid-copy.
        AcBridge_ResetItemDetails(&ext.details, &g_shared->item_examine, &g_shared->item_use,
                                  &g_shared->item_inscription, &g_shared->item_lines);
        ext.mailbox.schema = AC_INVENTORY_MAILBOX_SCHEMA;
        ext.mailbox.bridge_epoch = ext.header.bridge_epoch;
        ext.results.schema = AC_INVENTORY_RESULT_SCHEMA;
        ext.results.byte_size = sizeof(AcInventoryOperationResults);
        ext.results.bridge_epoch = ext.header.bridge_epoch;

        // ADR 0025 P2 (v61): re-baseline the sound-event ring for this install. The shared
        // region survives a DLL reload with a stale nonzero epoch, so reset-first ordering
        // (epoch=0 -> reset seq/counters -> new epoch) is required. Reuse the per-install
        // bridge epoch as the audio epoch (AcAudioControl.epoch matches AcSoundEvents.epoch).
        AcBridge_ResetSoundEvents(&g_shared->sound_events, ext.header.bridge_epoch);
        AcBridge_ResetParticleCapture(&g_shared->particle_events, ext.header.bridge_epoch);
        // ADR 0025 P2 PR-F: re-baseline the audio control block for this install (same
        // epoch as the ring). Consumes any pre-reload AcAudioRequest as REJECTED so a stale
        // mode_gen can never satisfy a fresh REPLAY, clears FAULT, and starts audible.
        AcBridge_ResetAudioControl(&g_shared->audio_control, &g_shared->audio_request,
                                   ext.header.bridge_epoch);

        // ADR 0022 P1: pixels live in their own independently versioned mapping.
        // Prefer the same cross-session namespace as the main state, with the
        // same permissive descriptor and Local fallback. A failure is nonfatal
        // to the world bridge and is published through the small descriptor.
        const DWORD legacySize = static_cast<DWORD>(sizeof(AcLegacyFrameShared));
        auto TryMapLegacy = [&](const char* name) {
            g_legacy_mapping = CreateFileMappingA(INVALID_HANDLE_VALUE, psa,
                PAGE_READWRITE, 0, legacySize, name);
            if (g_legacy_mapping == nullptr) return false;
            g_legacy_frames = static_cast<AcLegacyFrameShared*>(MapViewOfFile(
                g_legacy_mapping, FILE_MAP_ALL_ACCESS, 0, 0,
                sizeof(AcLegacyFrameShared)));
            if (g_legacy_frames != nullptr) return true;
            CloseHandle(g_legacy_mapping);
            g_legacy_mapping = nullptr;
            return false;
        };
        if (!TryMapLegacy(legacyName)) {
            AcBridge_DiagLog("LegacyFrame Global mapping unavailable; "
                             "falling back to Local namespace");
            TryMapLegacy(legacyNameLocal);
        }
        if (g_legacy_frames != nullptr) {
            memset(g_legacy_frames, 0, sizeof(AcLegacyFrameShared));
            g_legacy_frames->control.magic = AC_LEGACY_FRAME_MAGIC;
            g_legacy_frames->control.version = AC_LEGACY_FRAME_PROTOCOL_VERSION;
            g_legacy_frames->control.writer_pid = current_pid;
            g_legacy_frames->control.bridge_epoch = ext.header.bridge_epoch;
            g_legacy_frames->control.slot_count = AC_LEGACY_FRAME_SLOT_COUNT;
            g_legacy_frames->control.max_width = AC_LEGACY_FRAME_MAX_W;
            g_legacy_frames->control.max_height = AC_LEGACY_FRAME_MAX_H;
            g_legacy_frames->control.max_bytes = AC_LEGACY_FRAME_MAX_BYTES;
        } else {
            AcBridge_DiagLog("LegacyFrame mapping unavailable; Original View disabled");
            if (g_legacy_mapping) {
                CloseHandle(g_legacy_mapping);
                g_legacy_mapping = nullptr;
            }
        }
        // ADR 0059 stage 0 (#5023): the raw message ring is its own independently versioned
        // section with the same namespace fallback. Nonfatal: without it no messages publish.
        AcBridge_MessageTapMapSection(instance, psa, current_pid);
        // The bridge exclusively owns the descriptor. UE owns the control under
        // the input mutex; a hot reload must not zero it concurrently with a
        // heartbeat write.
        memset(&g_shared->legacy_view.descriptor, 0,
               sizeof(g_shared->legacy_view.descriptor));
        const DWORD legacyControlLock = WaitForSingleObject(g_input_mutex, 1000u);
        if (legacyControlLock == WAIT_OBJECT_0 || legacyControlLock == WAIT_ABANDONED) {
            memset(&g_shared->legacy_view.control, 0,
                   sizeof(g_shared->legacy_view.control));
            memset(&g_shared->legacy_input, 0,
                   sizeof(g_shared->legacy_input));
            ReleaseMutex(g_input_mutex);
        } else {
            AcBridge_DiagLog("LegacyView control reset skipped; input mutex busy");
        }
        AcBridge_LegacyFrameInitialize(g_shared, g_legacy_frames);
        AcBridge_LegacyInputInitialize(g_shared);
        AcBridge_InventoryOperationsInitialize(g_shared, g_input_mutex);
        AcBridge_CharacterInitialize(g_shared, g_input_mutex);
        AcBridge_PreWorldInitialize(g_shared, g_input_mutex);
        AcBridge_ItemShortcutsInitialize(g_shared, g_input_mutex);
        AcBridge_PlayerOptionsInitialize(g_shared, g_input_mutex);
        AcBridge_SpellbookInitialize(g_shared, g_input_mutex);
        AcBridge_RetailUiLayoutInitialize(g_shared);
        AcBridge_SocialInitialize(g_shared, g_input_mutex);
        AcBridge_ServerDialogInitialize(g_shared, g_input_mutex);
        AcBridge_BarberInitialize(g_shared, g_input_mutex);
        AcBridge_TradeInitialize(g_shared, g_input_mutex);
        AcBridge_SpellEndowmentInitialize(g_shared, g_input_mutex);
        AcBridge_MiniGameInitialize(g_shared, g_input_mutex);
        AcBridge_BookInitialize(g_shared, g_input_mutex);
        AcBridge_InscriptionInitialize(g_shared, g_input_mutex);
        AcBridge_MoveToInitialize(g_shared);
        AcBridge_JournalInitialize(g_shared, g_input_mutex);
        AcBridge_TitleInitialize(g_shared, g_input_mutex);
        AcBridge_HousingInitialize(g_shared, g_input_mutex);
        AcBridge_LinkStatusInitialize(g_shared);
        AcBridge_CraftingInitialize(g_shared, g_input_mutex);
        return true;
    }

    void UnmapSharedState() {
        AcBridge_LegacyFrameShutdown();
        AcBridge_TitleShutdown();
        AcBridge_LinkStatusShutdown();
        AcBridge_HousingShutdown();
        AcBridge_CraftingShutdown();
        AcBridge_JournalShutdown();
        AcBridge_MoveToShutdown();
        AcBridge_InscriptionShutdown();
        AcBridge_BookShutdown();
        AcBridge_MiniGameShutdown();
        AcBridge_TradeShutdown();
        AcBridge_BarberShutdown();
        AcBridge_ServerDialogShutdown();
        AcBridge_SocialShutdown();
        AcBridge_RetailUiLayoutShutdown();
        AcBridge_SpellbookShutdown();
        AcBridge_PlayerOptionsShutdown();
        AcBridge_ItemShortcutsShutdown();
        AcBridge_CharacterOperationsShutdown();
        AcBridge_InventoryOperationsShutdown();
        if (g_input_mutex) { CloseHandle(g_input_mutex); g_input_mutex = nullptr; }
        if (g_shared)  { UnmapViewOfFile(g_shared); g_shared = nullptr; }
        if (g_mapping) { CloseHandle(g_mapping);    g_mapping = nullptr; }
        if (g_legacy_frames) {
            UnmapViewOfFile(g_legacy_frames);
            g_legacy_frames = nullptr;
        }
        if (g_legacy_mapping) {
            CloseHandle(g_legacy_mapping);
            g_legacy_mapping = nullptr;
        }
        AcBridge_MessageTapUnmapSection();
    }

    // Runs off the loader lock. Phase 2: install the D3D9 Present hook here.
    DWORD WINAPI InitThread(LPVOID) {
        // #1443: first, so a failure below still leaves an artifact and so an exit during
        // startup is still classified. Neither call can fail the bridge.
        AcBridge_DiagStart();
        AcBridge_StartExitWatch();
        if (!MapSharedState()) {
            AcBridge_DiagLog("shared state mapping FAILED; bridge inert");
            return 1;
        }
        AcBridge_DiagLog("shared state mapped");
        g_shared->control.status = 1u; // mapped
        // Initialize idle protection before the hook can publish a roster and
        // dispatch mailbox entry. A new input manager has timestamp zero.
        AcBridge_StartIdleGuard();
        // #4059: before anything can decode a packet into a buffer above 2 GiB. Independent
        // of the hooks below (one-byte code patches; see pointer_align_fix.cpp).
        AcBridge_StartPointerAlignFix();
        AcBridge_SetShared(g_shared);
        bool installed = AcBridge_InstallPresentHook();
        g_shared->control.status |= installed ? 2u : 4u; // 2=installed, 4=failed
        AcBridge_DiagLog(installed ? "Present hook installed" : "Present hook FAILED");
        // Also independent: defeat the background-FPS throttle so the loop (and
        // thus our mirror) runs full-rate while the client is backgrounded
        // (1-byte reversible code patch; see fps_unthrottle.cpp).
        AcBridge_StartFpsUnthrottle();
        // If the host asked for it (AC_BRIDGE_HIDE=1), hide the client's own
        // window so only the UE app is visible. Safe because the loop above keeps
        // running full-rate while hidden (see window_hide.cpp).
        AcBridge_StartWindowHide();
        return 0;
    }

    bool TeardownBridge() {
        // #1443: this gate goes FIRST, because it is the only one that can refuse having
        // changed nothing the client can see -- DiagResume puts it back exactly as it was.
        // Ordering it ahead of the one-way flags below means a drain thread that will not
        // leave costs a clean refusal rather than a half-disabled bridge.
        if (!AcBridge_DiagQuiesce()) {
            AcBridge_NoteUnloadRefusal("the diagnostic drain thread did not exit; refusing "
                                       "to unload a module it is still executing");
            AcBridge_DiagResume();
            return false;
        }
        // #1445: run the present-hook removal BEFORE the three one-way tick-shutdown flags
        // below, so a refused unload returns having stopped none of them. Previously they
        // preceded it, and because they are one-way g_shuttingDown latches a refusal left
        // fps_unthrottle, idle_guard and window_hide off (10 fps mirror, 20-min idle logout,
        // the client's window reappearing on the next zone entry) in a bridge that stays
        // loaded, with nothing to turn them back on.
        //
        // Stopping the three only on a TRUE success (never on any refusal) is correct for
        // both kinds of false return RemovePresentHook can produce:
        //  * Its DESIGNED fail-closed refusals -- the overlay / audio / leaf-hook quiescence
        //    gates the issue is actually about -- all unwind through its rollbackRemoval
        //    lambda, which restores g_shared, re-arms every leaf hook, re-enables sound,
        //    restarts the watchdog and resumes the parked render thread. The bridge is fully
        //    live again, so the three SHOULD keep running -- which not stopping them achieves.
        //  * A few late, post-commit failures (MH_Remove/MH_Uninitialize failing, or the
        //    render thread not leaving the teardown park in time) return false WITHOUT
        //    rollback: g_shared is already null and the EndScene hook already gone, so
        //    publishing is dead and the client needs a restart regardless. There the reorder
        //    is a deliberate, bounded tradeoff rather than strictly free: the FrameSleep hook
        //    is already removed by then, so skipping StopFpsUnthrottle leaves the client on
        //    the Sleep(0) full-rate path (a little needless CPU versus the old order), and
        //    idle_guard keeps resetting the idle timestamp -- until the unload retry, or the
        //    operator restart such a broken teardown needs anyway, stops them. That small,
        //    restart-bounded cost buys the common-case fix without the per-service Resume
        //    lifecycles / unload-path redesign this issue deliberately scoped out. Nothing
        //    here would make those paths "fully live" -- publishing is dead on them
        //    regardless of what the three services do.
        //
        // The reorder is race-free. The window_hide and idle_guard frame checks run
        // through MainThreadTick, which skips them once RemovePresentHook clears g_shared
        // at the very start of removal. After successful removal they can no longer run.
        // fps_unthrottle has no tick (a one-shot
        // code byte at DoFrameSleep+0x11, outside the MinHook detour region, so its revert is
        // still correct after the FrameSleep hook is freed) and idle_guard runs on its own
        // timer thread, joined by its own Stop. None touches the render-thread trampolines the
        // park protects.
        if (!AcBridge_RemovePresentHook()) {
            AcBridge_DiagResume();
            return false;
        }
        // Committed: the present hook is gone and the render thread renders through the
        // original EndScene, so the publish path -- and window_hide's tick with it -- can no
        // longer run. Stop the client-facing services now: reached only on a real
        // unload (never a refusal), and safe here because no tick is left to race their
        // revert.
        AcBridge_StopWindowHide();
        AcBridge_StopFpsUnthrottle();
        AcBridge_StopPointerAlignFix();
        AcBridge_StopIdleGuard();
        AcBridge_StopExitWatch();
        if (g_init_thread) { CloseHandle(g_init_thread); g_init_thread = nullptr; }
        UnmapSharedState();
        // The log's own epitaph, written only now that the unload has actually happened --
        // so a reader never mistakes "the log just stops" (an outside kill) for "the bridge
        // was ejected and stopped watching", and never sees the latter claimed for an
        // unload that was refused.
        AcBridge_DiagLog(AC_DIAG_EXIT_TAG "unloaded: the bridge was ejected; this client "
                         "kept running, with nothing recording it from here");
        AcBridge_DiagClose();
        return true;
    }
}

// acinject calls this on a normal remote thread before FreeLibrary. Hook
// quiescence and MinHook removal must happen outside DllMain's loader lock so a
// failed preparation can leave the bridge loaded instead of hanging or
// unloading executable detours. A nonzero return authorizes FreeLibrary.
extern "C" __declspec(dllexport) DWORD WINAPI AcBridge_PrepareForUnload(LPVOID) {
    const LONG previous = InterlockedCompareExchange(&g_unload_state, 1, 0);
    if (previous == 2) return 1;
    if (previous == 1) {
        AcBridge_NoteUnloadRefusal("another unload preparation is already in progress");
        return 0;
    }
    AcBridge_ResetUnloadRefusal();

    if (g_init_thread) {
        const DWORD wait = WaitForSingleObject(g_init_thread, 30000);
        if (wait != WAIT_OBJECT_0) {
            AcBridge_NoteUnloadRefusal("bridge init thread did not finish within 30 s");
            InterlockedExchange(&g_unload_state, 0);
            return 0;
        }
    }
    if (!AcBridge_OverlayUnloadReady()) {
        AcBridge_NoteUnloadRefusal("overlay callback routes are not certifiably quiescent "
                                   "(Decal build/route contract mismatch)");
        InterlockedExchange(&g_unload_state, 0);
        return 0;
    }
    if (!TeardownBridge()) {
        AcBridge_NoteUnloadRefusal("bridge teardown refused (no gate recorded a reason)");
        InterlockedExchange(&g_unload_state, 0);
        return 0;
    }
    InterlockedExchange(&g_unload_state, 2);
    return 1;
}

BOOL APIENTRY DllMain(HMODULE module, DWORD reason, LPVOID reserved) {
    switch (reason) {
    case DLL_PROCESS_ATTACH:
        DisableThreadLibraryCalls(module);            // no per-thread callbacks
        g_init_thread = CreateThread(nullptr, 0, InitThread, nullptr, 0, nullptr);
        break;
    case DLL_PROCESS_DETACH:
        // reserved==NULL => real FreeLibrary unload: the supported ejector must
        // already have completed PrepareForUnload outside the loader lock.
        // reserved!=NULL => process termination: do nothing and let the OS
        // reclaim. Hook teardown under the loader lock risks deadlock/crash.
        if (reserved == nullptr) {
            // The supported ejector requires PrepareForUnload before it calls
            // FreeLibrary. Never attempt a fallback teardown under the loader
            // lock; an unprepared raw FreeLibrary is an unsupported caller bug.
            if (InterlockedCompareExchange(&g_unload_state, 0, 0) != 2)
                AcBridge_DiagLog("ERROR: unprepared unload contract violation");
        } else {
            // #1443: reserved != NULL is the documented "the process is exiting" case --
            // somebody called ExitProcess. This is the ONLY in-process signal that separates
            // a client that CHOSE to exit from one that was cut down where it stood.
            AcBridge_NoteProcessExit();
        }
        break;
    default:
        break;
    }
    return TRUE;
}
