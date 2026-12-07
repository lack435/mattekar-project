#include "external_container_capture.h"
#include "client_module.h"
#include "ac_bridge_protocol.h"
#include "external_container_close_policy.h"
#include "MinHook.h"

#include <windows.h>
#include <string.h>

namespace {
    const uint32_t SET_GROUND_OBJECT_RVA = 0x0CC7C0;
    const uint32_t CLOSE_CURRENT_CONTAINER_RVA = 0x0CC8A0;
    const uint32_t ON_OBJECT_RANGE_EXIT_RVA = 0x0CC900;
    const uint32_t RECV_SET_GROUND_OBJECT_RVA = 0x0CCBC0;
    const uint32_t RECV_STOP_VIEWING_OBJECT_RVA = 0x0CC6F0;
    const uint32_t EXTERNAL_UI_GROUND_OBJECT = 0x610;

    typedef void (__thiscall* CloseCurrentContainerFn)(void* self);
    typedef void (__thiscall* ObjectNoticeFn)(void* self, uint32_t iid);

    CloseCurrentContainerFn g_originalCloseCurrentContainer = nullptr;
    ObjectNoticeFn g_originalSetGroundObject = nullptr;
    ObjectNoticeFn g_originalRecvSetGroundObject = nullptr;
    ObjectNoticeFn g_originalOnObjectRangeExit = nullptr;
    ObjectNoticeFn g_originalRecvStopViewingObject = nullptr;

    struct CloseReasonLatch {
        uint32_t iid;
        uint32_t sessionGeneration;
        uint32_t reason;
        uint32_t order;
    };
    const uint32_t CLOSE_REASON_LATCH_COUNT = 16;
    volatile LONG g_reasonLock = 0;
    CloseReasonLatch g_reasonLatches[CLOSE_REASON_LATCH_COUNT]{};
    uint32_t g_reasonOrder = 0;
    uint32_t g_activeSessionIid = 0;
    uint32_t g_activeSessionGeneration = 0;
    volatile LONG g_openContainerIid = 0;
    PVOID volatile g_externalUi = nullptr;
    volatile LONG g_captureEpoch = 1;
    volatile LONG g_inFlight = 0;
    volatile LONG g_shuttingDown = 0;
    DWORD g_recvSetTls = TLS_OUT_OF_INDEXES;
    uintptr_t g_hookTargets[5]{};
    uint32_t g_hookTargetCount = 0;

    struct RecvSetContext {
        uint32_t iid;
        LONG captureEpoch;
        void* previous;
    };

    struct InFlight {
        InFlight() { InterlockedIncrement(&g_inFlight); }
        ~InFlight() { InterlockedDecrement(&g_inFlight); }
    };

    bool IsShuttingDown() {
        return InterlockedCompareExchange(&g_shuttingDown, 0, 0) != 0;
    }

    uint32_t ReadOpenContainerIid() {
        return static_cast<uint32_t>(
            InterlockedCompareExchange(&g_openContainerIid, 0, 0));
    }

    void ClearOpenContainerIid(uint32_t iid) {
        if (iid)
            InterlockedCompareExchange(&g_openContainerIid, 0, static_cast<LONG>(iid));
        else
            InterlockedExchange(&g_openContainerIid, 0);
    }

    void RecordReason(uint32_t iid, uint32_t reason) {
        if (!iid || reason == AC_EXTERNAL_CLOSE_NONE) return;
        while (InterlockedCompareExchange(&g_reasonLock, 1, 0) != 0)
            YieldProcessor();

        CloseReasonLatch* target = nullptr;
        CloseReasonLatch* oldest = nullptr;
        for (uint32_t index = 0; index < CLOSE_REASON_LATCH_COUNT; ++index) {
            CloseReasonLatch* latch = &g_reasonLatches[index];
            if (latch->iid == iid) {
                target = latch;
                break;
            }
            if (!target && latch->iid == 0) target = latch;
            const bool active = latch->iid == g_activeSessionIid &&
                latch->sessionGeneration == g_activeSessionGeneration;
            if (!active && (!oldest || latch->order < oldest->order)) oldest = latch;
        }
        if (!target) target = oldest;

        // One active entry is protected, so a non-active eviction target must
        // always exist in this 16-entry table.
        if (!target) {
            InterlockedExchange(&g_reasonLock, 0);
            return;
        }

        // First evidence for this root wins. Range is stronger because the
        // retail range path can call the generic close hook immediately first.
        if (target->iid != iid || target->reason == AC_EXTERNAL_CLOSE_NONE ||
                reason == AC_EXTERNAL_CLOSE_RANGE) {
            ++g_reasonOrder;
            if (!g_reasonOrder) ++g_reasonOrder;
            const uint32_t sessionGeneration = iid == g_activeSessionIid
                ? g_activeSessionGeneration : 0u;
            *target = CloseReasonLatch{
                iid, sessionGeneration, reason, g_reasonOrder};
        }
        InterlockedExchange(&g_reasonLock, 0);
    }

    uint32_t ReadGroundObject(void* self) {
        if (!self) return 0;
        __try {
            return *reinterpret_cast<uint32_t*>(
                reinterpret_cast<uintptr_t>(self) + EXTERNAL_UI_GROUND_OBJECT);
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            return 0;
        }
    }

    void __fastcall HookedSetGroundObject(void* self, void*, uint32_t iid) {
        InFlight inFlight;
        g_originalSetGroundObject(self, iid);
        if (IsShuttingDown()) return;
        const RecvSetContext* context = g_recvSetTls == TLS_OUT_OF_INDEXES
            ? nullptr : static_cast<const RecvSetContext*>(TlsGetValue(g_recvSetTls));
        const uint32_t committedIid = ReadGroundObject(self);
        const LONG currentEpoch = InterlockedCompareExchange(&g_captureEpoch, 0, 0);
        if (iid && context && context->iid == iid &&
                context->captureEpoch == currentEpoch && committedIid == iid) {
            InterlockedExchangePointer(&g_externalUi, self);
            InterlockedExchange(&g_openContainerIid, static_cast<LONG>(iid));
        }
    }

    void __fastcall HookedRecvSetGroundObject(void* self, void*, uint32_t iid) {
        InFlight inFlight;
        if (IsShuttingDown() || g_recvSetTls == TLS_OUT_OF_INDEXES) {
            g_originalRecvSetGroundObject(self, iid);
            return;
        }
        RecvSetContext context{
            iid, InterlockedCompareExchange(&g_captureEpoch, 0, 0),
            TlsGetValue(g_recvSetTls)};
        if (!TlsSetValue(g_recvSetTls, &context)) {
            g_originalRecvSetGroundObject(self, iid);
            return;
        }
        // RecvNotice owns server authority but its `this` is a notice receiver.
        // The nested SetGroundObject hook sees the real external UI instance.
        g_originalRecvSetGroundObject(self, iid);
        TlsSetValue(g_recvSetTls, context.previous);
    }

    void __fastcall HookedCloseCurrentContainer(void* self, void*) {
        InFlight inFlight;
        if (IsShuttingDown()) {
            g_originalCloseCurrentContainer(self);
            return;
        }
        // Read before the call: the close clears it. Zero means ClientUISystem already closed
        // the container (a server close notice), and this call closes nothing.
        const uint32_t uiGroundObject = ReadGroundObject(self);
        uint32_t iid = ReadOpenContainerIid();
        if (!iid) iid = uiGroundObject;
        RecordReason(iid, AcExternalContainerCloseCallReason(uiGroundObject));
        g_originalCloseCurrentContainer(self);
        ClearOpenContainerIid(iid);
        InterlockedExchangePointer(&g_externalUi, nullptr);
    }

    void __fastcall HookedOnObjectRangeExit(void* self, void*, uint32_t iid) {
        InFlight inFlight;
        if (IsShuttingDown()) {
            g_originalOnObjectRangeExit(self, iid);
            return;
        }
        RecordReason(iid, AC_EXTERNAL_CLOSE_RANGE);
        g_originalOnObjectRangeExit(self, iid);
        ClearOpenContainerIid(iid);
        if (!ReadOpenContainerIid()) InterlockedExchangePointer(&g_externalUi, nullptr);
    }

    void __fastcall HookedRecvStopViewingObject(void* self, void*, uint32_t iid) {
        InFlight inFlight;
        if (IsShuttingDown()) {
            g_originalRecvStopViewingObject(self, iid);
            return;
        }
        RecordReason(iid, AC_EXTERNAL_CLOSE_SERVER);
        g_originalRecvStopViewingObject(self, iid);
        ClearOpenContainerIid(iid);
        if (!ReadOpenContainerIid()) InterlockedExchangePointer(&g_externalUi, nullptr);
    }

    bool InstallOne(uintptr_t target, void* detour, void** original) {
        const MH_STATUS created = MH_CreateHook(
            reinterpret_cast<void*>(target), detour, original);
        if (created != MH_OK && created != MH_ERROR_ALREADY_CREATED) return false;
        bool tracked = false;
        for (uint32_t index = 0; index < g_hookTargetCount; ++index)
            tracked = tracked || g_hookTargets[index] == target;
        if (!tracked && g_hookTargetCount < 5)
            g_hookTargets[g_hookTargetCount++] = target;
        const MH_STATUS enabled = MH_EnableHook(reinterpret_cast<void*>(target));
        return enabled == MH_OK || enabled == MH_ERROR_ENABLED;
    }

    void DisableForShutdown(uintptr_t target) {
        for (;;) {
            const MH_STATUS status = MH_DisableHook(reinterpret_cast<void*>(target));
            if (status == MH_OK || status == MH_ERROR_DISABLED ||
                    status == MH_ERROR_NOT_CREATED)
                return;
            Sleep(5);
        }
    }

    void RemoveForShutdown(uintptr_t target) {
        for (;;) {
            const MH_STATUS status = MH_RemoveHook(reinterpret_cast<void*>(target));
            if (status == MH_OK || status == MH_ERROR_NOT_CREATED)
                return;
            Sleep(5);
        }
    }
}

bool AcBridge_InstallExternalContainerHooks() {
    HMODULE module = AcClientModule();
    if (!module) return false;
    if (g_recvSetTls == TLS_OUT_OF_INDEXES) g_recvSetTls = TlsAlloc();
    if (g_recvSetTls == TLS_OUT_OF_INDEXES) return false;
    InterlockedExchange(&g_shuttingDown, 0);
    const uintptr_t base = reinterpret_cast<uintptr_t>(module);
    const bool setOk = InstallOne(base + SET_GROUND_OBJECT_RVA,
        reinterpret_cast<void*>(&HookedSetGroundObject),
        reinterpret_cast<void**>(&g_originalSetGroundObject));
    const bool recvSetOk = InstallOne(base + RECV_SET_GROUND_OBJECT_RVA,
        reinterpret_cast<void*>(&HookedRecvSetGroundObject),
        reinterpret_cast<void**>(&g_originalRecvSetGroundObject));
    const bool closeOk = InstallOne(base + CLOSE_CURRENT_CONTAINER_RVA,
        reinterpret_cast<void*>(&HookedCloseCurrentContainer),
        reinterpret_cast<void**>(&g_originalCloseCurrentContainer));
    const bool rangeOk = InstallOne(base + ON_OBJECT_RANGE_EXIT_RVA,
        reinterpret_cast<void*>(&HookedOnObjectRangeExit),
        reinterpret_cast<void**>(&g_originalOnObjectRangeExit));
    const bool stopOk = InstallOne(base + RECV_STOP_VIEWING_OBJECT_RVA,
        reinterpret_cast<void*>(&HookedRecvStopViewingObject),
        reinterpret_cast<void**>(&g_originalRecvStopViewingObject));
    return setOk && recvSetOk && closeOk && rangeOk && stopOk;
}

void AcBridge_ShutdownExternalContainerHooks() {
    InterlockedExchange(&g_shuttingDown, 1);
    if (g_hookTargetCount) {
        // Disable first so no new detours enter, then require every callback to
        // leave its MinHook trampoline before removing hooks or freeing TLS.
        // These retail UI callbacks are synchronous and short. A timeout here
        // would turn a delayed callback into an unload-time use-after-free.
        for (uint32_t index = 0; index < g_hookTargetCount; ++index)
            DisableForShutdown(g_hookTargets[index]);
        while (InterlockedCompareExchange(&g_inFlight, 0, 0) != 0)
            Sleep(1);
        for (uint32_t index = 0; index < g_hookTargetCount; ++index)
            RemoveForShutdown(g_hookTargets[index]);
        memset(g_hookTargets, 0, sizeof(g_hookTargets));
        g_hookTargetCount = 0;
    }
    if (g_recvSetTls != TLS_OUT_OF_INDEXES) {
        TlsFree(g_recvSetTls);
        g_recvSetTls = TLS_OUT_OF_INDEXES;
    }
}

uint32_t AcBridge_ReadExternalContainerOpenIid() {
    return ReadOpenContainerIid();
}

bool AcBridge_CloseExternalContainer(uint32_t iid) {
    InFlight inFlight;
    if (!iid || IsShuttingDown() || ReadOpenContainerIid() != iid ||
            !g_originalCloseCurrentContainer)
        return false;
    void* externalUi = InterlockedCompareExchangePointer(&g_externalUi, nullptr, nullptr);
    if (!externalUi) return false;
    RecordReason(iid, AC_EXTERNAL_CLOSE_USER);
    g_originalCloseCurrentContainer(externalUi);
    ClearOpenContainerIid(iid);
    InterlockedExchangePointer(&g_externalUi, nullptr);
    return true;
}

void AcBridge_BeginExternalContainerSession(uint32_t iid, uint32_t sessionGeneration) {
    if (!iid || !sessionGeneration) return;
    while (InterlockedCompareExchange(&g_reasonLock, 1, 0) != 0)
        YieldProcessor();
    if (iid != g_activeSessionIid || sessionGeneration != g_activeSessionGeneration) {
        for (uint32_t index = 0; index < CLOSE_REASON_LATCH_COUNT; ++index) {
            if (g_reasonLatches[index].iid == iid)
                g_reasonLatches[index] = CloseReasonLatch{};
        }
        g_activeSessionIid = iid;
        g_activeSessionGeneration = sessionGeneration;
    }
    InterlockedExchange(&g_reasonLock, 0);
}

void AcBridge_ClearExternalContainerSessionState() {
    while (InterlockedCompareExchange(&g_reasonLock, 1, 0) != 0)
        YieldProcessor();
    memset(g_reasonLatches, 0, sizeof(g_reasonLatches));
    g_reasonOrder = 0;
    g_activeSessionIid = 0;
    g_activeSessionGeneration = 0;
    InterlockedExchange(&g_openContainerIid, 0);
    InterlockedExchangePointer(&g_externalUi, nullptr);
    LONG nextEpoch = InterlockedIncrement(&g_captureEpoch);
    if (nextEpoch == 0) InterlockedIncrement(&g_captureEpoch);
    InterlockedExchange(&g_reasonLock, 0);
}

uint32_t AcBridge_ConsumeExternalContainerCloseReason(
        uint32_t iid, uint32_t sessionGeneration) {
    if (!iid || !sessionGeneration) return AC_EXTERNAL_CLOSE_NONE;
    while (InterlockedCompareExchange(&g_reasonLock, 1, 0) != 0)
        YieldProcessor();
    uint32_t reason = AC_EXTERNAL_CLOSE_NONE;
    for (uint32_t index = 0; index < CLOSE_REASON_LATCH_COUNT; ++index) {
        CloseReasonLatch* latch = &g_reasonLatches[index];
        if (latch->iid == iid) {
            if (latch->sessionGeneration == sessionGeneration)
                reason = latch->reason;
            *latch = CloseReasonLatch{};
            break;
        }
    }
    if (iid == g_activeSessionIid && sessionGeneration == g_activeSessionGeneration) {
        g_activeSessionIid = 0;
        g_activeSessionGeneration = 0;
    }
    InterlockedExchange(&g_reasonLock, 0);
    return reason;
}
