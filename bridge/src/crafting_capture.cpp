#include "crafting_capture.h"
#include "client_module.h"

#include <stdint.h>
#include <string.h>
#include "MinHook.h"
#include "crafting_operation_policy.h"

namespace {
    constexpr uintptr_t OPEN_SALVAGE_PANEL_RVA = 0x000CBF70u;
    constexpr uintptr_t CLOSE_SALVAGE_PANEL_RVA = 0x000CBFD0u;
    constexpr uintptr_t SUBMIT_SALVAGE_RVA = 0x002AC790u;
    constexpr uintptr_t RESULT_HANDLER_RVA = 0x001663C0u;
    constexpr uintptr_t LIST_FLUSH_RVA = 0x0008BC30u;
    constexpr uintptr_t LIST_INSERT_TAIL_RVA = 0x0008BD40u;
    constexpr uintptr_t LIST_VTABLE_RVA = 0x003A4ED0u;
    constexpr ULONGLONG RESULT_TIMEOUT_MS = 10000u;
    constexpr ULONGLONG LATE_RESULT_GRACE_MS = 30000u;

    using OpenSalvagePanelFn = void(__thiscall*)(void*, uint32_t);
    using CloseSalvagePanelFn = void(__thiscall*)(void*);
    using ResultHandlerFn = void(__thiscall*)(void*, void*);
    using SubmitSalvageFn = bool(__cdecl*)(uint32_t, void*);
    using ListInsertTailFn = uint32_t(__thiscall*)(void*, const uint32_t*);
    using ListFlushFn = void(__thiscall*)(void*);

    AcBridgeShared* g_shared = nullptr;
    OpenSalvagePanelFn g_originalOpen = nullptr;
    CloseSalvagePanelFn g_originalClose = nullptr;
    ResultHandlerFn g_originalResult = nullptr;
    SubmitSalvageFn g_originalSubmit = nullptr;
    void* g_openTarget = nullptr;
    void* g_closeTarget = nullptr;
    void* g_resultTarget = nullptr;
    void* g_submitTarget = nullptr;
    HANDLE g_inputMutex = nullptr;

    struct ActiveSalvage {
        bool occupied;
        bool dispatched;
        uint32_t requestSeq;
        AcCraftingOperationMailbox request;
        ULONGLONG deadline;
    };
    ActiveSalvage g_active{};
    ActiveSalvage g_late{};
    AcCraftingOperationResult g_pendingResult{};
    volatile LONG g_resultPending = 0;
    volatile LONG g_resultDepth = 0;
    volatile LONG g_submitDepth = 0;

    volatile LONG g_openDepth = 0;
    volatile LONG g_closeDepth = 0;
    volatile LONG g_lastThreadId = 0;
    volatile LONG g_threadMismatch = 0;
    volatile LONG g_open = 0;
    volatile LONG g_toolIid = 0;
    volatile LONG g_sessionGeneration = 0;
    volatile LONG g_lastEvent = AC_CRAFTING_EVENT_RESET;
    volatile LONG g_openCount = 0;
    volatile LONG g_closeCount = 0;
    volatile LONG g_dirty = 1;
    volatile LONG g_hooksEnabled = 0;
    volatile LONG g_recoveryPending = 1;
    uint32_t g_lastPlayerEpoch = 0u;
    uint32_t g_lastPlayerIid = 0u;

    void ObserveThread() {
        const LONG current = static_cast<LONG>(GetCurrentThreadId());
        const LONG first = InterlockedCompareExchange(&g_lastThreadId, current, 0);
        if (first != 0 && first != current) InterlockedExchange(&g_threadMismatch, 1);
    }

    void AdvanceSession(uint32_t event) {
        LONG next = InterlockedIncrement(&g_sessionGeneration);
        if (next == 0) InterlockedIncrement(&g_sessionGeneration);
        InterlockedExchange(&g_lastEvent, static_cast<LONG>(event));
        InterlockedExchange(&g_dirty, 1);
    }

    void __fastcall HookedOpenSalvagePanel(void* self, void*, uint32_t toolIid) {
        InterlockedIncrement(&g_openDepth);
        ObserveThread();
        OpenSalvagePanelFn original = g_originalOpen;
        if (original) original(self, toolIid);
        InterlockedExchange(&g_toolIid, static_cast<LONG>(toolIid));
        InterlockedExchange(&g_open, toolIid != 0u ? 1 : 0);
        InterlockedIncrement(&g_openCount);
        AdvanceSession(AC_CRAFTING_EVENT_OPEN);
        InterlockedDecrement(&g_openDepth);
    }

    void __fastcall HookedCloseSalvagePanel(void* self, void*) {
        InterlockedIncrement(&g_closeDepth);
        ObserveThread();
        CloseSalvagePanelFn original = g_originalClose;
        if (original) original(self);
        InterlockedExchange(&g_toolIid, 0);
        InterlockedExchange(&g_open, 0);
        InterlockedIncrement(&g_closeCount);
        AdvanceSession(AC_CRAFTING_EVENT_CLOSE);
        InterlockedDecrement(&g_closeDepth);
    }

    void ResetSession(uint32_t event) {
        InterlockedExchange(&g_toolIid, 0);
        InterlockedExchange(&g_open, 0);
        AdvanceSession(event);
    }

    bool LockInput() {
        if (!g_inputMutex) return false;
        const DWORD wait = WaitForSingleObject(g_inputMutex, 0);
        return AcCraftingMutexAcquired(wait);
    }
    void UnlockInput() { if (g_inputMutex) ReleaseMutex(g_inputMutex); }
    uint64_t Join64(uint32_t lo, uint32_t hi) {
        return (static_cast<uint64_t>(hi) << 32) | lo;
    }
    void BeginResult(AcCraftingOperationResultControl& c) {
        uint32_t seq = c.seq;
        if (seq & 1u) ++seq;
        c.seq = seq + 1u;
        MemoryBarrier();
    }
    void EndResult(AcCraftingOperationResultControl& c) {
        MemoryBarrier();
        uint32_t seq = c.seq;
        if (!(seq & 1u)) ++seq;
        c.seq = seq + 1u;
    }
    void QueueLocalTerminal(uint32_t terminal, uint32_t error) {
        if (!g_active.occupied ||
            InterlockedCompareExchange(&g_resultPending, 0, 0) != 0) return;
        AcCraftingOperationResult result{};
        result.request_seq = g_active.requestSeq;
        result.request_id_lo = g_active.request.request_id_lo;
        result.request_id_hi = g_active.request.request_id_hi;
        result.submitted_bridge_epoch = g_active.request.bridge_epoch;
        result.submitted_player_epoch = g_active.request.player_epoch;
        result.terminal_state = terminal;
        result.error_code = error;
        result.flags = AC_CRAFTING_RESULT_TERMINAL |
            AC_CRAFTING_RESULT_CAPACITY_UNCERTAIN;
        g_pendingResult = result;
        InterlockedExchange(&g_resultPending, 1);
    }
    bool CopyResultList(void* resultPtr, AcCraftingOperationResult& out) {
        __try {
            const uint8_t* result = static_cast<const uint8_t*>(resultPtr);
            out.skill_used = *reinterpret_cast<const uint32_t*>(result + 4);
            out.percent_return = *reinterpret_cast<const double*>(result + 40);
            out.augmentation_bonus = *reinterpret_cast<const uint32_t*>(result + 48);
            const uint8_t* unsuitable = result + 8;
            const uint8_t* materials = result + 24;
            const uint32_t unsuitableCount =
                *reinterpret_cast<const uint32_t*>(unsuitable + 12);
            const uint32_t materialCount =
                *reinterpret_cast<const uint32_t*>(materials + 12);
            if (unsuitableCount > AC_CRAFTING_MAX_RESULT_ROWS ||
                materialCount > AC_CRAFTING_MAX_RESULT_ROWS) return false;
            const uint8_t* node =
                *reinterpret_cast<const uint8_t* const*>(unsuitable + 4);
            for (uint32_t i = 0; i < unsuitableCount; ++i) {
                if (!node) return false;
                out.unsuitable_iids[i] = *reinterpret_cast<const uint32_t*>(node);
                node = *reinterpret_cast<const uint8_t* const*>(node + 4);
            }
            node = *reinterpret_cast<const uint8_t* const*>(materials + 4);
            for (uint32_t i = 0; i < materialCount; ++i) {
                if (!node) return false;
                out.materials[i].material =
                    *reinterpret_cast<const uint32_t*>(node + 4);
                out.materials[i].workmanship =
                    *reinterpret_cast<const double*>(node + 8);
                out.materials[i].units =
                    *reinterpret_cast<const uint32_t*>(node + 16);
                node = *reinterpret_cast<const uint8_t* const*>(node + 24);
            }
            out.unsuitable_count = unsuitableCount;
            out.material_count = materialCount;
            return true;
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            return false;
        }
    }
    void __fastcall HookedResultHandler(void* self, void*, void* resultPtr) {
        InterlockedIncrement(&g_resultDepth);
        ObserveThread();
        ActiveSalvage* owner = g_active.occupied && g_active.dispatched
            ? &g_active : (g_late.occupied ? &g_late : nullptr);
        if (owner != nullptr) {
            AcCraftingOperationResult result{};
            result.request_seq = owner->requestSeq;
            result.request_id_lo = owner->request.request_id_lo;
            result.request_id_hi = owner->request.request_id_hi;
            result.submitted_bridge_epoch = owner->request.bridge_epoch;
            result.submitted_player_epoch = owner->request.player_epoch;
            result.flags = AC_CRAFTING_RESULT_TERMINAL |
                AC_CRAFTING_RESULT_AUTHORITATIVE |
                AC_CRAFTING_RESULT_CAPACITY_UNCERTAIN;
            if (CopyResultList(resultPtr, result)) {
                result.terminal_state = AC_CRAFTING_TERMINAL_SUCCEEDED;
                result.error_code = AC_CRAFTING_ERROR_NONE;
            } else {
                result.terminal_state = AC_CRAFTING_TERMINAL_INDETERMINATE;
                result.error_code = AC_CRAFTING_ERROR_RESULT_OVERFLOW;
            }
            g_pendingResult = result;
            InterlockedExchange(&g_resultPending, 1);
            if (owner == &g_late) {
                g_active = g_late;
                g_late = ActiveSalvage{};
            }
        }
        ResultHandlerFn original = g_originalResult;
        if (original) original(self, resultPtr);
        InterlockedDecrement(&g_resultDepth);
    }
    bool __cdecl HookedSubmitSalvage(uint32_t toolIid, void* items) {
        // The product drives the hidden client through this module. Refuse a
        // competing retail/plugin submission while our one request owns result
        // correlation; our dispatch calls the trampoline directly.
        InterlockedIncrement(&g_submitDepth);
        ObserveThread();
        const bool allowed = !g_active.occupied && !g_late.occupied;
        const bool result = allowed && g_originalSubmit
            ? g_originalSubmit(toolIid, items) : false;
        InterlockedDecrement(&g_submitDepth);
        return result;
    }

    bool RemoveOne(void* target) {
        if (!target) return true;
        const MH_STATUS status = MH_RemoveHook(target);
        return status == MH_OK || status == MH_ERROR_NOT_CREATED;
    }

    void RecoverTransportAfterReload(AcBridgeShared* shared) {
        AcCraftingOperationTransport& op = shared->crafting_operation;
        const AcCraftingOperationMailbox retainedMailbox = op.mailbox;
        const AcCraftingOperationResultControl retainedControl = op.result_control;
        const AcCraftingOperationResult retainedResult = op.result;
        const uint64_t retainedRequestId = Join64(
            retainedMailbox.request_id_lo, retainedMailbox.request_id_hi);
        const bool schemasCurrent =
            retainedMailbox.schema == AC_CRAFTING_OPERATION_SCHEMA &&
            retainedControl.schema == AC_CRAFTING_RESULT_SCHEMA;
        const bool coherentTerminal = schemasCurrent && retainedRequestId != 0u &&
            (retainedControl.seq & 1u) == 0u &&
            retainedControl.result_publish_seq == retainedResult.published_seq &&
            retainedMailbox.accepted_seq != 0u &&
            retainedMailbox.terminal_request_seq == retainedMailbox.accepted_seq &&
            retainedMailbox.terminal_result_seq != 0u &&
            retainedResult.published_seq == retainedMailbox.terminal_result_seq &&
            retainedResult.request_seq == retainedMailbox.terminal_request_seq &&
            Join64(retainedResult.request_id_lo, retainedResult.request_id_hi) ==
                retainedRequestId &&
            (retainedResult.flags & AC_CRAFTING_RESULT_TERMINAL) != 0u;
        const bool retainedTerminal = coherentTerminal &&
            retainedMailbox.terminal_ack_seq != retainedMailbox.terminal_result_seq;
        const bool retainedTimeout = coherentTerminal &&
            retainedResult.error_code == AC_CRAFTING_ERROR_TIMEOUT;
        const bool abandoned = schemasCurrent && retainedRequestId != 0u &&
            (retainedTimeout || (!retainedTerminal &&
             (retainedMailbox.dispatch_state == AC_CRAFTING_DISPATCH_ACCEPTED ||
              retainedMailbox.dispatch_state == AC_CRAFTING_DISPATCH_AWAITING_RESULT)));

        memset(&op, 0, sizeof(op));
        op.mailbox.schema = AC_CRAFTING_OPERATION_SCHEMA;
        op.result_control.schema = AC_CRAFTING_RESULT_SCHEMA;
        op.result_control.bridge_epoch =
            shared->inventory_extension.header.bridge_epoch;
        if (retainedTerminal && !retainedTimeout) {
            op.mailbox = retainedMailbox;
            BeginResult(op.result_control);
            op.result_control.schema = AC_CRAFTING_RESULT_SCHEMA;
            op.result_control.flags = retainedResult.flags;
            op.result_control.bridge_epoch =
                shared->inventory_extension.header.bridge_epoch;
            op.result = retainedResult;
            op.result_control.result_publish_seq = retainedResult.published_seq;
            EndResult(op.result_control);
        } else if (abandoned) {
            op.mailbox = retainedMailbox;
            const uint32_t resultSeq = AcBridge_CraftingSeqNext(
                retainedControl.result_publish_seq);
            AcCraftingOperationResult result{};
            result.published_seq = resultSeq;
            result.request_seq = retainedMailbox.accepted_seq;
            result.request_id_lo = retainedMailbox.request_id_lo;
            result.request_id_hi = retainedMailbox.request_id_hi;
            result.submitted_bridge_epoch = retainedMailbox.bridge_epoch;
            result.submitted_player_epoch = retainedMailbox.player_epoch;
            result.terminal_state = AC_CRAFTING_TERMINAL_INDETERMINATE;
            result.error_code = AC_CRAFTING_ERROR_BRIDGE_RESET;
            result.flags = AC_CRAFTING_RESULT_TERMINAL |
                AC_CRAFTING_RESULT_CAPACITY_UNCERTAIN;
            BeginResult(op.result_control);
            op.result_control.schema = AC_CRAFTING_RESULT_SCHEMA;
            op.result_control.flags = result.flags;
            op.result_control.bridge_epoch =
                shared->inventory_extension.header.bridge_epoch;
            op.result = result;
            op.result_control.result_publish_seq = resultSeq;
            EndResult(op.result_control);
            op.mailbox.terminal_request_seq = retainedMailbox.accepted_seq;
            op.mailbox.terminal_result_seq = resultSeq;
            op.mailbox.terminal_state = result.terminal_state;
            op.mailbox.dispatch_state = AC_CRAFTING_DISPATCH_TERMINAL;
        }
        InterlockedExchange(&g_recoveryPending, 0);
        InterlockedExchange(&g_dirty, 1);
    }
}

void AcBridge_CraftingInitialize(AcBridgeShared* shared, HANDLE inputMutex) {
    g_shared = shared;
    g_inputMutex = inputMutex;
    g_active = ActiveSalvage{};
    g_late = ActiveSalvage{};
    InterlockedExchange(&g_resultPending, 0);
    InterlockedExchange(&g_recoveryPending, 1);
    if (shared && inputMutex) {
        const DWORD wait = WaitForSingleObject(inputMutex, 2000u);
        if (AcCraftingMutexAcquired(wait)) {
            RecoverTransportAfterReload(shared);
            ReleaseMutex(inputMutex);
        }
    }
    g_lastPlayerEpoch = 0u;
    g_lastPlayerIid = 0u;
    InterlockedExchange(&g_open, 0);
    InterlockedExchange(&g_toolIid, 0);
    InterlockedExchange(&g_sessionGeneration, 1);
    InterlockedExchange(&g_lastEvent, AC_CRAFTING_EVENT_RESET);
    InterlockedExchange(&g_openCount, 0);
    InterlockedExchange(&g_closeCount, 0);
    InterlockedExchange(&g_hooksEnabled, 0);
    InterlockedExchange(&g_dirty, 1);
}

void AcBridge_CraftingShutdown() {
    g_active = ActiveSalvage{};
    g_late = ActiveSalvage{};
    InterlockedExchange(&g_resultPending, 0);
    InterlockedExchange(&g_recoveryPending, 1);
    g_inputMutex = nullptr;
    g_shared = nullptr;
}

bool AcBridge_InstallCraftingHooks() {
    if (g_openTarget || g_closeTarget || g_resultTarget || g_submitTarget)
        return g_openTarget && g_closeTarget && g_resultTarget && g_submitTarget &&
               InterlockedCompareExchange(&g_hooksEnabled, 0, 0) != 0;
    HMODULE module = AcClientModule();
    if (!module) return false;
    void* openTarget = reinterpret_cast<void*>(
        reinterpret_cast<uintptr_t>(module) + OPEN_SALVAGE_PANEL_RVA);
    void* closeTarget = reinterpret_cast<void*>(
        reinterpret_cast<uintptr_t>(module) + CLOSE_SALVAGE_PANEL_RVA);
    void* resultTarget = reinterpret_cast<void*>(
        reinterpret_cast<uintptr_t>(module) + RESULT_HANDLER_RVA);
    void* submitTarget = reinterpret_cast<void*>(
        reinterpret_cast<uintptr_t>(module) + SUBMIT_SALVAGE_RVA);
    if (MH_CreateHook(openTarget, &HookedOpenSalvagePanel,
                      reinterpret_cast<LPVOID*>(&g_originalOpen)) != MH_OK) return false;
    if (MH_CreateHook(closeTarget, &HookedCloseSalvagePanel,
                      reinterpret_cast<LPVOID*>(&g_originalClose)) != MH_OK) {
        RemoveOne(openTarget);
        g_originalOpen = nullptr;
        return false;
    }
    if (MH_CreateHook(resultTarget, &HookedResultHandler,
                      reinterpret_cast<LPVOID*>(&g_originalResult)) != MH_OK) {
        RemoveOne(closeTarget);
        RemoveOne(openTarget);
        g_originalOpen = nullptr;
        g_originalClose = nullptr;
        g_originalResult = nullptr;
        g_originalSubmit = nullptr;
        return false;
    }
    if (MH_CreateHook(submitTarget, &HookedSubmitSalvage,
                      reinterpret_cast<LPVOID*>(&g_originalSubmit)) != MH_OK) {
        RemoveOne(resultTarget);
        RemoveOne(closeTarget);
        RemoveOne(openTarget);
        g_originalOpen = nullptr;
        g_originalClose = nullptr;
        g_originalResult = nullptr;
        g_originalSubmit = nullptr;
        return false;
    }
    if (MH_EnableHook(openTarget) != MH_OK || MH_EnableHook(closeTarget) != MH_OK ||
        MH_EnableHook(resultTarget) != MH_OK || MH_EnableHook(submitTarget) != MH_OK) {
        MH_DisableHook(openTarget);
        MH_DisableHook(closeTarget);
        MH_DisableHook(resultTarget);
        MH_DisableHook(submitTarget);
        RemoveOne(submitTarget);
        RemoveOne(resultTarget);
        RemoveOne(closeTarget);
        RemoveOne(openTarget);
        g_originalOpen = nullptr;
        g_originalClose = nullptr;
        g_originalResult = nullptr;
        g_originalSubmit = nullptr;
        return false;
    }
    g_openTarget = openTarget;
    g_closeTarget = closeTarget;
    g_resultTarget = resultTarget;
    g_submitTarget = submitTarget;
    InterlockedExchange(&g_hooksEnabled, 1);
    InterlockedExchange(&g_dirty, 1);
    return true;
}

bool AcBridge_RemoveCraftingHooks(DWORD renderThreadId) {
    if (!g_openTarget && !g_closeTarget && !g_resultTarget && !g_submitTarget) return true;
    if (renderThreadId == 0u) return false;
    const LONG lastTid = InterlockedCompareExchange(&g_lastThreadId, 0, 0);
    if (InterlockedCompareExchange(&g_openDepth, 0, 0) != 0 ||
        InterlockedCompareExchange(&g_closeDepth, 0, 0) != 0 ||
        InterlockedCompareExchange(&g_resultDepth, 0, 0) != 0 ||
        InterlockedCompareExchange(&g_submitDepth, 0, 0) != 0 ||
        InterlockedCompareExchange(&g_threadMismatch, 0, 0) != 0 ||
        (lastTid != 0 && lastTid != static_cast<LONG>(renderThreadId))) return false;

    if (g_openTarget) {
        const MH_STATUS openDisabled = MH_DisableHook(g_openTarget);
        if (openDisabled != MH_OK && openDisabled != MH_ERROR_DISABLED) return false;
    }
    if (g_closeTarget) {
        const MH_STATUS closeDisabled = MH_DisableHook(g_closeTarget);
        if (closeDisabled != MH_OK && closeDisabled != MH_ERROR_DISABLED) {
            if (g_openTarget) MH_EnableHook(g_openTarget);
            return false;
        }
    }
    if (g_resultTarget) {
        const MH_STATUS disabled = MH_DisableHook(g_resultTarget);
        if (disabled != MH_OK && disabled != MH_ERROR_DISABLED) return false;
    }
    if (g_submitTarget) {
        const MH_STATUS disabled = MH_DisableHook(g_submitTarget);
        if (disabled != MH_OK && disabled != MH_ERROR_DISABLED) return false;
    }
    InterlockedExchange(&g_hooksEnabled, 0);
    ResetSession(AC_CRAFTING_EVENT_RESET);
    g_active = ActiveSalvage{};
    g_late = ActiveSalvage{};
    if (g_submitTarget) {
        if (!RemoveOne(g_submitTarget)) return false;
        g_submitTarget = nullptr;
        g_originalSubmit = nullptr;
    }
    if (g_resultTarget) {
        if (!RemoveOne(g_resultTarget)) return false;
        g_resultTarget = nullptr;
        g_originalResult = nullptr;
    }
    if (g_closeTarget) {
        if (!RemoveOne(g_closeTarget)) return false;
        g_closeTarget = nullptr;
        g_originalClose = nullptr;
    }
    if (g_openTarget) {
        if (!RemoveOne(g_openTarget)) return false;
        g_openTarget = nullptr;
        g_originalOpen = nullptr;
    }
    return true;
}

void AcBridge_TickCrafting(AcBridgeShared* shared) {
    if (!shared || shared != g_shared) return;
    const AcInventorySnapshotHeader& inventory = shared->inventory_extension.inventory.header;
    if (inventory.player_epoch != g_lastPlayerEpoch || inventory.player_iid != g_lastPlayerIid) {
        g_lastPlayerEpoch = inventory.player_epoch;
        g_lastPlayerIid = inventory.player_iid;
        ResetSession(AC_CRAFTING_EVENT_RESET);
        if (g_active.occupied) {
            const bool authoritativePending =
                InterlockedCompareExchange(&g_resultPending, 0, 0) != 0 &&
                (g_pendingResult.flags & AC_CRAFTING_RESULT_AUTHORITATIVE) != 0u;
            if (!authoritativePending) {
                InterlockedExchange(&g_resultPending, 0);
                QueueLocalTerminal(AC_CRAFTING_TERMINAL_INDETERMINATE,
                                   AC_CRAFTING_ERROR_BRIDGE_RESET);
            }
        } else if (g_late.occupied) {
            g_active = g_late;
            g_late = ActiveSalvage{};
            QueueLocalTerminal(AC_CRAFTING_TERMINAL_INDETERMINATE,
                               AC_CRAFTING_ERROR_BRIDGE_RESET);
        }
    }
    if (!g_active.occupied && g_late.occupied &&
        AcCraftingDeadlineReached(GetTickCount64(), g_late.deadline) &&
        InterlockedCompareExchange(&g_resultPending, 0, 0) == 0) {
        g_active = g_late;
        g_late = ActiveSalvage{};
        QueueLocalTerminal(AC_CRAFTING_TERMINAL_INDETERMINATE,
                           AC_CRAFTING_ERROR_LATE_RESULT_EXPIRED);
    }
    AcCraftingOperationTransport& operation = shared->crafting_operation;
    if (LockInput()) {
        if (InterlockedCompareExchange(&g_recoveryPending, 0, 0) != 0)
            RecoverTransportAfterReload(shared);
        AcCraftingOperationMailbox& mailbox = operation.mailbox;
        if (!g_late.occupied && mailbox.terminal_result_seq != 0u &&
            mailbox.terminal_ack_seq == mailbox.terminal_result_seq) {
            const uint32_t schema = mailbox.schema;
            const uint32_t accepted = mailbox.accepted_seq;
            memset(&mailbox, 0, sizeof(mailbox));
            mailbox.schema = schema;
            mailbox.publish_seq = accepted;
            mailbox.accepted_seq = accepted;
        }
        if (InterlockedExchange(&g_resultPending, 0) != 0 && g_active.occupied) {
            AcCraftingOperationResult next = g_pendingResult;
            const uint32_t resultSeq =
                AcBridge_CraftingSeqNext(operation.result_control.result_publish_seq);
            const uint64_t generation = Join64(inventory.generation_lo, inventory.generation_hi);
            next.observed_inventory_generation_lo = static_cast<uint32_t>(generation);
            next.observed_inventory_generation_hi = static_cast<uint32_t>(generation >> 32);
            BeginResult(operation.result_control);
            operation.result_control.schema = AC_CRAFTING_RESULT_SCHEMA;
            operation.result_control.flags = next.flags;
            operation.result_control.bridge_epoch =
                shared->inventory_extension.header.bridge_epoch;
            next.published_seq = resultSeq;
            operation.result = next;
            operation.result_control.result_publish_seq = resultSeq;
            EndResult(operation.result_control);
            mailbox.terminal_request_seq = g_active.requestSeq;
            mailbox.terminal_result_seq = resultSeq;
            mailbox.terminal_state = next.terminal_state;
            mailbox.dispatch_state = AC_CRAFTING_DISPATCH_TERMINAL;
            if (next.error_code == AC_CRAFTING_ERROR_TIMEOUT) {
                g_late = g_active;
                g_late.deadline = GetTickCount64() + LATE_RESULT_GRACE_MS;
            }
            g_active = ActiveSalvage{};
        } else if (!g_active.occupied && mailbox.publish_seq != mailbox.accepted_seq &&
                   mailbox.dispatch_state == AC_CRAFTING_DISPATCH_NONE) {
            const AcCraftingOperationMailbox request = mailbox;
            mailbox.accepted_seq = mailbox.publish_seq;
            mailbox.dispatch_state = AC_CRAFTING_DISPATCH_ACCEPTED;
            const uint64_t expected = Join64(request.expected_inventory_generation_lo,
                                             request.expected_inventory_generation_hi);
            const uint64_t observed = Join64(inventory.generation_lo, inventory.generation_hi);
            const uint32_t validationError = AcCraftingValidateEnvelope(
                request.schema,
                request.bridge_epoch == shared->inventory_extension.header.bridge_epoch,
                request.player_epoch == inventory.player_epoch,
                expected == observed,
                request.expected_session_generation ==
                    static_cast<uint32_t>(InterlockedCompareExchange(
                        &g_sessionGeneration, 0, 0)),
                request.tool_iid != 0u &&
                    request.tool_iid == static_cast<uint32_t>(
                        InterlockedCompareExchange(&g_toolIid, 0, 0)),
                InterlockedCompareExchange(&g_open, 0, 0) != 0,
                request.item_count, inventory.node_count, request.flags);
            bool valid = validationError == AC_CRAFTING_ERROR_NONE;
            for (uint32_t i = 0; valid && i < request.item_count; ++i) {
                const uint32_t iid = request.item_iids[i];
                bool found = iid != 0u && iid != request.tool_iid;
                for (uint32_t j = 0; found && j < i; ++j)
                    if (request.item_iids[j] == iid) found = false;
                bool owned = false;
                for (uint32_t j = 0; found && j < inventory.node_count; ++j)
                    if (shared->inventory_extension.inventory.nodes[j].iid == iid) {
                        owned = true;
                        break;
                    }
                valid = found && owned;
            }
            g_active = ActiveSalvage{};
            g_active.occupied = true;
            g_active.requestSeq = mailbox.publish_seq;
            g_active.request = request;
            if (!valid) QueueLocalTerminal(AC_CRAFTING_TERMINAL_INVALID_REQUEST,
                validationError != AC_CRAFTING_ERROR_NONE
                    ? validationError : AC_CRAFTING_ERROR_INVALID_REQUEST);
        }
        UnlockInput();
    }
    if (g_active.occupied && !g_active.dispatched &&
        InterlockedCompareExchange(&g_resultPending, 0, 0) == 0) {
        HMODULE module = AcClientModule();
        if (!module) {
            QueueLocalTerminal(AC_CRAFTING_TERMINAL_UNAVAILABLE,
                               AC_CRAFTING_ERROR_NATIVE_NOT_READY);
        } else {
            struct ClientList { void* vtable; void* head; void* tail; uint32_t count; };
            ClientList list{ reinterpret_cast<void*>(reinterpret_cast<uintptr_t>(module) +
                              LIST_VTABLE_RVA), nullptr, nullptr, 0u };
            ListInsertTailFn insert = reinterpret_cast<ListInsertTailFn>(
                reinterpret_cast<uintptr_t>(module) + LIST_INSERT_TAIL_RVA);
            ListFlushFn flush = reinterpret_cast<ListFlushFn>(
                reinterpret_cast<uintptr_t>(module) + LIST_FLUSH_RVA);
            SubmitSalvageFn submit = g_originalSubmit;
            bool ok = false;
            bool faulted = false;
            __try {
                for (uint32_t i = 0; i < g_active.request.item_count; ++i)
                    insert(&list, &g_active.request.item_iids[i]);
                g_active.dispatched = true;
                g_active.deadline = GetTickCount64() + RESULT_TIMEOUT_MS;
                ok = submit && submit(g_active.request.tool_iid, &list);
                flush(&list);
            } __except (EXCEPTION_EXECUTE_HANDLER) {
                QueueLocalTerminal(AC_CRAFTING_TERMINAL_INDETERMINATE,
                                   AC_CRAFTING_ERROR_NATIVE_EXCEPTION);
                faulted = true;
                __try { flush(&list); } __except (EXCEPTION_EXECUTE_HANDLER) {}
            }
            if (!faulted && !ok) QueueLocalTerminal(AC_CRAFTING_TERMINAL_REJECTED,
                                        AC_CRAFTING_ERROR_NATIVE_REJECTED);
            else if (!faulted && ok && LockInput()) {
                if (g_active.occupied)
                    operation.mailbox.dispatch_state =
                        AC_CRAFTING_DISPATCH_AWAITING_RESULT;
                UnlockInput();
            }
        }
    } else if (g_active.occupied && g_active.dispatched &&
               AcCraftingDeadlineReached(GetTickCount64(), g_active.deadline) &&
               InterlockedCompareExchange(&g_resultPending, 0, 0) == 0) {
        QueueLocalTerminal(AC_CRAFTING_TERMINAL_INDETERMINATE,
                           AC_CRAFTING_ERROR_TIMEOUT);
    }

    if (InterlockedExchange(&g_dirty, 0) == 0) return;

    AcCraftingSessionSnapshot& out = shared->crafting_session;
    uint32_t seq = out.seq;
    if (seq & 1u) ++seq;
    out.seq = seq + 1u;
    MemoryBarrier();
    out.schema = AC_CRAFTING_SESSION_SCHEMA;
    out.byte_size = sizeof(AcCraftingSessionSnapshot);
    out.flags = 0u;
    const bool hooksInstalled = g_openTarget != nullptr && g_closeTarget != nullptr &&
        g_resultTarget != nullptr && g_submitTarget != nullptr &&
        InterlockedCompareExchange(&g_hooksEnabled, 0, 0) != 0;
    if (hooksInstalled) out.flags |= AC_CRAFTING_SESSION_HOOKS_INSTALLED;
    const bool mutationReady = hooksInstalled && g_inputMutex != nullptr &&
        InterlockedCompareExchange(&g_recoveryPending, 0, 0) == 0;
    if (mutationReady)
        out.flags |= AC_CRAFTING_SESSION_MUTATION_READY;
    else if (hooksInstalled)
        out.flags |= AC_CRAFTING_SESSION_STAGING_ONLY;
    if (hooksInstalled && shared->inventory_extension.header.bridge_epoch != 0u &&
        inventory.player_epoch != 0u && inventory.player_iid != 0u)
        out.flags |= AC_CRAFTING_SESSION_VALID;
    if (InterlockedCompareExchange(&g_open, 0, 0) != 0)
        out.flags |= AC_CRAFTING_SESSION_OPEN;
    out.bridge_epoch = shared->inventory_extension.header.bridge_epoch;
    out.player_epoch = inventory.player_epoch;
    out.player_iid = inventory.player_iid;
    out.tool_iid = static_cast<uint32_t>(InterlockedCompareExchange(&g_toolIid, 0, 0));
    out.session_generation = static_cast<uint32_t>(
        InterlockedCompareExchange(&g_sessionGeneration, 0, 0));
    out.last_event = static_cast<uint32_t>(InterlockedCompareExchange(&g_lastEvent, 0, 0));
    out.open_count = static_cast<uint32_t>(InterlockedCompareExchange(&g_openCount, 0, 0));
    out.close_count = static_cast<uint32_t>(InterlockedCompareExchange(&g_closeCount, 0, 0));
    const AcBridgeFrame& frame = shared->buffers[shared->control.active_index & 1u];
    out.observed_frame_lo = static_cast<uint32_t>(frame.header.frame_index);
    out.observed_frame_hi = static_cast<uint32_t>(frame.header.frame_index >> 32);
    out._reserved[0] = 0u;
    out._reserved[1] = 0u;
    MemoryBarrier();
    out.seq = seq + 2u;
}
