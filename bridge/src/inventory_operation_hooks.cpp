// inventory_operation_hooks.cpp -- the client-notice hooks behind inventory operations: native attempt
// failures, the UseDone / WeenieError server answers, and retail confirmation questions,
// with the state they capture and their install / remove.
// Split from inventory_operation.cpp; the client layout, operation records and
// cross-unit entry points it uses are in inventory_operation_internal.h.

#include <windows.h>
#include "client_module.h"
#include "inventory_operation.h"
#include "present_hook.h"
#include "ui_events_hook.h"
#include "MinHook.h"
#include <stdio.h>
#include <string.h>
#include "inventory_operation_internal.h"

namespace InventoryOperationPrivate {
    volatile LONG g_nativeFailureWriteLock = 0;
    volatile LONG g_nativeFailureWriteSeq = 0;
    volatile uint32_t g_nativeFailureIids[AC_INVENTORY_NATIVE_FAILURE_MAX]{};
    volatile uint32_t g_nativeFailureReadySeqs[AC_INVENTORY_NATIVE_FAILURE_MAX]{};
    // v105: the WeenieError of each recorded notice (0 = none), beside its iid.
    volatile uint32_t g_nativeFailureCodes[AC_INVENTORY_NATIVE_FAILURE_MAX]{};

    AttemptFailedFn g_originalAttemptFailed = nullptr;
    void* g_attemptFailedTarget = nullptr;
    ServerSaysAttemptFailedFn g_originalServerSaysAttemptFailed = nullptr;
    void* g_serverSaysAttemptFailedTarget = nullptr;
    // The code of the InventoryServerSaveFailed being handled right now (set around the original
    // ServerSaysAttemptFailed), which the nested attempt-failed notice records beside its iid.
    volatile LONG g_attemptFailedCode = 0;
    volatile LONG g_attemptFailedDepth = 0;
    volatile LONG g_attemptFailedLastThreadId = 0;
    volatile LONG g_attemptFailedForeignThreadSeen = 0;
    volatile LONG g_attemptFailedUnattributedThreadId = 0;
      TargetedUsageConfirmationFn g_originalTargetedUsageConfirmation = nullptr;
    TargetedUsageConfirmationFn g_originalManaStoneConfirmation = nullptr;
    void* g_manaStoneConfirmationTarget = nullptr;
      CraftConfirmationNoticeFn g_originalCraftConfirmationNotice = nullptr;
      void* g_targetedUsageConfirmationTarget = nullptr;
      void* g_craftConfirmationNoticeTarget = nullptr;
      volatile LONG g_confirmationHookDepth = 0;
      volatile LONG g_confirmationHookLastThreadId = 0;
      volatile LONG g_confirmationHookForeignThreadSeen = 0;
      volatile LONG g_confirmationHookUnattributedThreadId = 0;
    UseDoneFn g_originalUseDone = nullptr;
    WeenieErrorFn g_originalWeenieError = nullptr;
    WeenieErrorWithStringFn g_originalWeenieErrorWithString = nullptr;
    void* g_useDoneTarget = nullptr;
    void* g_weenieErrorTarget = nullptr;
    void* g_weenieErrorWithStringTarget = nullptr;
    volatile LONG g_answerHookDepth = 0;
    volatile LONG g_answerHookLastThreadId = 0;
    volatile LONG g_answerHookForeignThreadSeen = 0;
    volatile LONG g_answerHookUnattributedThreadId = 0;
    // Each answer hook writes its code, then bumps its sequence; the tick compares the sequence
    // against the baseline the operation took when it went to the server.
    volatile LONG g_useDoneSeq = 0;
    volatile LONG g_useDoneError = 0;
    volatile LONG g_weenieErrorSeq = 0;
    volatile LONG g_weenieErrorCode = 0;

    void EnterAttemptFailed() {
        InterlockedIncrement(&g_attemptFailedDepth);
        const LONG tid = static_cast<LONG>(GetCurrentThreadId());
        InterlockedExchange(&g_attemptFailedLastThreadId, tid);
        const DWORD renderTid = AcBridge_GetRenderThreadId();
        if (renderTid == 0u) {
            const LONG first = InterlockedCompareExchange(
                &g_attemptFailedUnattributedThreadId, tid, 0);
            if (first != 0 && first != tid)
                InterlockedExchange(&g_attemptFailedForeignThreadSeen, 1);
        } else if (tid != static_cast<LONG>(renderTid)) {
            InterlockedExchange(&g_attemptFailedForeignThreadSeen, 1);
        }
    }

    void LeaveAttemptFailed() { InterlockedDecrement(&g_attemptFailedDepth); }

    void EnterAnswerHook() {
        InterlockedIncrement(&g_answerHookDepth);
        const LONG tid = static_cast<LONG>(GetCurrentThreadId());
        InterlockedExchange(&g_answerHookLastThreadId, tid);
        const DWORD renderTid = AcBridge_GetRenderThreadId();
        if (renderTid == 0u) {
            const LONG first = InterlockedCompareExchange(
                &g_answerHookUnattributedThreadId, tid, 0);
            if (first != 0 && first != tid)
                InterlockedExchange(&g_answerHookForeignThreadSeen, 1);
        } else if (tid != static_cast<LONG>(renderTid)) {
            InterlockedExchange(&g_answerHookForeignThreadSeen, 1);
        }
    }

    void LeaveAnswerHook() { InterlockedDecrement(&g_answerHookDepth); }

    void RecordWeenieError(uint32_t code) {
        InterlockedExchange(&g_weenieErrorCode, static_cast<LONG>(code));
        InterlockedIncrement(&g_weenieErrorSeq);
    }

    uint32_t __fastcall HookedUseDone(void* self, void*, uint32_t etype) {
        EnterAnswerHook();
        uint32_t result = 0u;
        __try {
            InterlockedExchange(&g_useDoneError, static_cast<LONG>(etype));
            InterlockedIncrement(&g_useDoneSeq);
            if (UseDoneFn original = g_originalUseDone) {
                result = original(self, etype);
            }
        } __finally {
            LeaveAnswerHook();
        }
        return result;
    }

    uint32_t __fastcall HookedWeenieError(void* self, void*, uint32_t code) {
        EnterAnswerHook();
        uint32_t result = 0u;
        __try {
            RecordWeenieError(code);
            if (WeenieErrorFn original = g_originalWeenieError) {
                result = original(self, code);
            }
        } __finally {
            LeaveAnswerHook();
        }
        return result;
    }

    uint32_t __fastcall HookedWeenieErrorWithString(void* self, void*, uint32_t code,
                                                    void* text) {
        EnterAnswerHook();
        uint32_t result = 0u;
        __try {
            RecordWeenieError(code);
            if (WeenieErrorWithStringFn original = g_originalWeenieErrorWithString) {
                result = original(self, code, text);
            }
        } __finally {
            LeaveAnswerHook();
        }
        return result;
    }

    // Takes the answer baselines: a UseDone or WeenieError from before this point belongs to
    // something else (an earlier use, a spell) and never ends this operation.
    void BaselineServerAnswer(ActiveOperation& operation) {
        operation.useDoneBaseline = InterlockedCompareExchange(&g_useDoneSeq, 0, 0);
        operation.weenieErrorBaseline = InterlockedCompareExchange(&g_weenieErrorSeq, 0, 0);
        operation.useDoneSeen = false;
        operation.useDoneError = 0u;
        operation.weenieErrorCode = 0u;
        operation.useDoneSeenMs = 0u;
        operation.screenTextBaseline = AcBridge_ReadScreenTextSeq();
    }

    void EnterConfirmationHook() {
        InterlockedIncrement(&g_confirmationHookDepth);
        const LONG tid = static_cast<LONG>(GetCurrentThreadId());
        InterlockedExchange(&g_confirmationHookLastThreadId, tid);
        const DWORD renderTid = AcBridge_GetRenderThreadId();
        if (renderTid == 0u) {
            const LONG first = InterlockedCompareExchange(
                &g_confirmationHookUnattributedThreadId, tid, 0);
            if (first != 0 && first != tid)
                InterlockedExchange(&g_confirmationHookForeignThreadSeen, 1);
        } else if (tid != static_cast<LONG>(renderTid)) {
            InterlockedExchange(&g_confirmationHookForeignThreadSeen, 1);
        }
    }

    void LeaveConfirmationHook() {
        InterlockedDecrement(&g_confirmationHookDepth);
    }

    __declspec(noinline) void BestEffortClearTargetMode(
        uintptr_t base, void* ui) {
        __try {
            reinterpret_cast<SetTargetModeFn>(
                base + SET_TARGET_MODE_RVA)(ui, 0);
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            // Never let cursor cleanup replace the native dispatch failure.
        }
    }

    uint32_t NextConfirmationGeneration(uint32_t value) {
        ++value;
        return value != 0u ? value : 1u;
    }

    bool CopyClientPString(const void* field, char* out, uint32_t capacity,
                           uint32_t* outLength) {
        if (outLength) *outLength = 0u;
        if (!field || !out || capacity < 2u) return false;
        __try {
            const uint8_t* buffer = *reinterpret_cast<const uint8_t* const*>(field);
            if (!buffer) return false;
            const uint32_t storedLength =
                *reinterpret_cast<const uint32_t*>(buffer + 8u);
            if (storedLength < 1u || storedLength > 4096u) return false;
            const uint32_t length = storedLength - 1u < capacity - 1u
                ? storedLength - 1u : capacity - 1u;
            memcpy(out, buffer + 0x14u, length);
            out[length] = '\0';
            if (outLength) *outLength = length;
            return true;
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            out[0] = '\0';
            return false;
        }
    }

    bool CurrentUseOnIdentity(uint32_t sourceIid, uint32_t targetIid,
                              uint32_t* requestSeq, uint64_t* requestId,
                              uint32_t* playerEpoch) {
        if (g_useOnDispatch.active &&
            g_useOnDispatch.sourceIid == sourceIid &&
            g_useOnDispatch.targetIid == targetIid) {
            if (requestSeq) *requestSeq = g_useOnDispatch.requestSeq;
            if (requestId) *requestId = g_useOnDispatch.requestId;
            if (playerEpoch) *playerEpoch = g_useOnDispatch.playerEpoch;
            return true;
        }
        if (g_active.active &&
            g_active.action == AC_INVENTORY_ACTION_USE_SOURCE_ON_TARGET &&
            g_active.sourceIid == sourceIid && g_active.targetIid == targetIid) {
            if (requestSeq) *requestSeq = g_active.requestSeq;
            if (requestId) *requestId = g_active.requestId;
            if (playerEpoch) *playerEpoch = g_active.playerEpoch;
            return true;
        }
        return false;
    }

    // text: the question as shown (null: none; UE words the question itself).
    uint32_t PublishConfirmation(uint32_t kind, uint32_t sourceIid,
                                 uint32_t targetIid, uint32_t serverType,
                                 uint32_t serverContext, const char* text) {
        if (!g_shared) return 0u;
        uint32_t requestSeq = 0u;
        uint64_t requestId = 0u;
        uint32_t playerEpoch = 0u;
        if (!CurrentUseOnIdentity(sourceIid, targetIid, &requestSeq,
                                  &requestId, &playerEpoch)) return 0u;
        AcCraftingConfirmationSnapshot& snapshot =
            g_shared->crafting_confirmation.snapshot;
        const uint32_t generation = NextConfirmationGeneration(snapshot.generation);
        const bool textValid = text != nullptr;
        const uint32_t textLength = textValid ? static_cast<uint32_t>(
            strnlen(text, AC_CRAFTING_CONFIRMATION_TEXT_MAX - 1u)) : 0u;
        _InterlockedIncrement(reinterpret_cast<volatile long*>(&snapshot.seq));
        _ReadWriteBarrier();
        snapshot.schema = AC_CRAFTING_CONFIRMATION_SCHEMA;
        snapshot.byte_size = sizeof(AcCraftingConfirmationSnapshot);
        snapshot.flags = AC_CRAFTING_CONFIRMATION_VALID |
            AC_CRAFTING_CONFIRMATION_ACTIVE |
            (textValid ? AC_CRAFTING_CONFIRMATION_TEXT_VALID : 0u);
        snapshot.bridge_epoch = g_shared->inventory_extension.header.bridge_epoch;
        snapshot.player_epoch = playerEpoch;
        snapshot.request_seq = requestSeq;
        snapshot.request_id_lo = static_cast<uint32_t>(requestId);
        snapshot.request_id_hi = static_cast<uint32_t>(requestId >> 32);
        snapshot.generation = generation;
        snapshot.kind = kind;
        snapshot.source_iid = sourceIid;
        snapshot.target_iid = targetIid;
        snapshot.server_type = serverType;
        snapshot.server_context = serverContext;
        snapshot.text_length = textLength;
        memset(snapshot.text, 0, sizeof(snapshot.text));
        if (textLength) memcpy(snapshot.text, text, textLength);
        _ReadWriteBarrier();
        _InterlockedIncrement(reinterpret_cast<volatile long*>(&snapshot.seq));
        return generation;
    }

    void ClearConfirmationSnapshot() {
        if (!g_shared) return;
        AcCraftingConfirmationSnapshot& snapshot =
            g_shared->crafting_confirmation.snapshot;
        const uint32_t generation = NextConfirmationGeneration(snapshot.generation);
        _InterlockedIncrement(reinterpret_cast<volatile long*>(&snapshot.seq));
        _ReadWriteBarrier();
        const uint32_t seq = snapshot.seq;
        memset(reinterpret_cast<uint8_t*>(&snapshot) + sizeof(snapshot.seq), 0,
               sizeof(snapshot) - sizeof(snapshot.seq));
        snapshot.seq = seq;
        snapshot.schema = AC_CRAFTING_CONFIRMATION_SCHEMA;
        snapshot.byte_size = sizeof(AcCraftingConfirmationSnapshot);
        snapshot.flags = AC_CRAFTING_CONFIRMATION_VALID;
        snapshot.bridge_epoch = g_shared->inventory_extension.header.bridge_epoch;
        snapshot.generation = generation;
        _ReadWriteBarrier();
        _InterlockedIncrement(reinterpret_cast<volatile long*>(&snapshot.seq));
    }

    // A client-local warning before our use (salvage, mana drain): publish it as the operation's
    // question. Their Use is the same (TargetedUsageCallback), so they share one kind.
    void PublishLocalConfirmation(uint32_t sourceIid, uint32_t targetIid, const char* text) {
        const uint32_t generation = PublishConfirmation(
            AC_CRAFTING_CONFIRMATION_KIND_LOCAL_DESTRUCTIVE,
            sourceIid, targetIid, 0u, 0u, text);
        if (g_useOnDispatch.active) {
            g_useOnDispatch.awaitingConfirmation = generation != 0u;
            g_useOnDispatch.confirmationGeneration = generation;
            g_useOnDispatch.confirmationKind =
                AC_CRAFTING_CONFIRMATION_KIND_LOCAL_DESTRUCTIVE;
        } else if (g_active.active) {
            g_active.awaitingConfirmation = generation != 0u;
            g_active.confirmationGeneration = generation;
            g_active.confirmationKind =
                AC_CRAFTING_CONFIRMATION_KIND_LOCAL_DESTRUCTIVE;
        }
    }

    void __stdcall HookedTargetedUsageConfirmation(
        uint32_t sourceIid, uint32_t targetIid) {
        EnterConfirmationHook();
        __try {
            if (CurrentUseOnIdentity(sourceIid, targetIid, nullptr, nullptr, nullptr)) {
                PublishLocalConfirmation(sourceIid, targetIid, nullptr);
            } else if (g_originalTargetedUsageConfirmation) {
                g_originalTargetedUsageConfirmation(sourceIid, targetIid);
            }
        } __finally {
            LeaveConfirmationHook();
        }
    }

    // Retail's drain question, worded as TargetedUsageConfirmation_ManaStone words it.
    void BuildManaStoneQuestion(uint32_t targetIid, char* out, uint32_t capacity) {
        char name[AC_CRAFTING_CONFIRMATION_TEXT_MAX]{};
        __try {
            const uintptr_t base = reinterpret_cast<uintptr_t>(AcClientModule());
            if (base) {
                if (const uint8_t* target = static_cast<const uint8_t*>(
                        reinterpret_cast<GetWeenieFn>(base + GET_WEENIE_RVA)(targetIid))) {
                    CopyClientPString(target + WEENIE_NAME_OFFSET, name, sizeof(name), nullptr);
                }
            }
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            name[0] = '\0';
        }
        _snprintf_s(out, capacity, _TRUNCATE,
            "Are you sure you want to attempt to destroy your %s and drain its mana into this stone?",
            name[0] != '\0' ? name : "item");
    }

    void __stdcall HookedManaStoneConfirmation(uint32_t sourceIid, uint32_t targetIid) {
        EnterConfirmationHook();
        __try {
            if (CurrentUseOnIdentity(sourceIid, targetIid, nullptr, nullptr, nullptr)) {
                char question[AC_CRAFTING_CONFIRMATION_TEXT_MAX]{};
                BuildManaStoneQuestion(targetIid, question, sizeof(question));
                PublishLocalConfirmation(sourceIid, targetIid, question);
            } else if (g_originalManaStoneConfirmation) {
                g_originalManaStoneConfirmation(sourceIid, targetIid);
            }
        } __finally {
            LeaveConfirmationHook();
        }
    }

    bool __cdecl HookedCraftConfirmationNotice(const void* text, uint32_t context) {
        EnterConfirmationHook();
        bool handled = false;
        __try {
            if (g_active.active &&
                g_active.action == AC_INVENTORY_ACTION_USE_SOURCE_ON_TARGET) {
                char question[AC_CRAFTING_CONFIRMATION_TEXT_MAX]{};
                const bool questionValid = CopyClientPString(text, question,
                    AC_CRAFTING_CONFIRMATION_TEXT_MAX, nullptr);
                const uint32_t generation = PublishConfirmation(
                    AC_CRAFTING_CONFIRMATION_KIND_SERVER_CHANCE,
                    g_active.sourceIid, g_active.targetIid, 5u, context,
                    questionValid ? question : nullptr);
                if (generation != 0u) {
                    g_active.awaitingConfirmation = true;
                    g_active.confirmationGeneration = generation;
                    g_active.confirmationKind =
                        AC_CRAFTING_CONFIRMATION_KIND_SERVER_CHANCE;
                    g_active.serverType = 5u;
                    g_active.serverContext = context;
                    handled = true;
                } else if (g_originalCraftConfirmationNotice) {
                    handled = g_originalCraftConfirmationNotice(text, context);
                }
            } else if (g_originalCraftConfirmationNotice) {
                handled = g_originalCraftConfirmationNotice(text, context);
            }
        } __finally {
            LeaveConfirmationHook();
        }
        return handled;
    }

    void __fastcall HookedAttemptFailed(void* self, void*, uint32_t failedIid) {
        EnterAttemptFailed();
        __try {
            while (InterlockedCompareExchange(&g_nativeFailureWriteLock, 1, 0) != 0)
                YieldProcessor();
            const LONG seq = InterlockedIncrement(&g_nativeFailureWriteSeq);
            g_nativeFailureIids[(static_cast<uint32_t>(seq) - 1u) %
                AC_INVENTORY_NATIVE_FAILURE_MAX] = failedIid;
            g_nativeFailureCodes[(static_cast<uint32_t>(seq) - 1u) %
                AC_INVENTORY_NATIVE_FAILURE_MAX] = static_cast<uint32_t>(
                    InterlockedCompareExchange(&g_attemptFailedCode, 0, 0));
            MemoryBarrier();
            InterlockedExchange(reinterpret_cast<volatile LONG*>(
                &g_nativeFailureReadySeqs[(static_cast<uint32_t>(seq) - 1u) %
                    AC_INVENTORY_NATIVE_FAILURE_MAX]), seq);
            InterlockedExchange(&g_nativeFailureWriteLock, 0);
            AttemptFailedFn original = g_originalAttemptFailed;
            if (original) original(self, failedIid);
        } __finally {
            LeaveAttemptFailed();
        }
    }

    uint32_t __fastcall HookedServerSaysAttemptFailed(void* self, void*, uint32_t code,
                                                      uint32_t flag) {
        EnterAttemptFailed();
        uint32_t result = 0u;
        const LONG outer = InterlockedExchange(&g_attemptFailedCode, static_cast<LONG>(code));
        __try {
            if (ServerSaysAttemptFailedFn original = g_originalServerSaysAttemptFailed) {
                result = original(self, code, flag);
            }
        } __finally {
            InterlockedExchange(&g_attemptFailedCode, outer);
            LeaveAttemptFailed();
        }
        return result;
    }
}

uint32_t AcBridge_ReadWeenieErrorSeq() {
    using namespace InventoryOperationPrivate;
    return static_cast<uint32_t>(InterlockedCompareExchange(&g_weenieErrorSeq, 0, 0));
}

uint32_t AcBridge_ReadWeenieErrorCode() {
    using namespace InventoryOperationPrivate;
    return static_cast<uint32_t>(InterlockedCompareExchange(&g_weenieErrorCode, 0, 0));
}

bool AcBridge_InstallInventoryOperationHooks() {
    using namespace InventoryOperationPrivate;
    HMODULE module = AcClientModule();
    if (!module) return false;
    const uintptr_t base = reinterpret_cast<uintptr_t>(module);
    void* targets[] = {
        reinterpret_cast<void*>(base + ATTEMPT_FAILED_RVA),
        reinterpret_cast<void*>(base + TARGETED_USAGE_CONFIRMATION_RVA),
        reinterpret_cast<void*>(base + CRAFT_CONFIRMATION_NOTICE_RVA),
        reinterpret_cast<void*>(base + USE_DONE_RVA),
        reinterpret_cast<void*>(base + WEENIE_ERROR_RVA),
        reinterpret_cast<void*>(base + WEENIE_ERROR_WITH_STRING_RVA),
    };
    LPVOID detours[] = {
        reinterpret_cast<LPVOID>(&HookedAttemptFailed),
        reinterpret_cast<LPVOID>(&HookedTargetedUsageConfirmation),
        reinterpret_cast<LPVOID>(&HookedCraftConfirmationNotice),
        reinterpret_cast<LPVOID>(&HookedUseDone),
        reinterpret_cast<LPVOID>(&HookedWeenieError),
        reinterpret_cast<LPVOID>(&HookedWeenieErrorWithString),
    };
    LPVOID* originals[] = {
        reinterpret_cast<LPVOID*>(&g_originalAttemptFailed),
        reinterpret_cast<LPVOID*>(&g_originalTargetedUsageConfirmation),
        reinterpret_cast<LPVOID*>(&g_originalCraftConfirmationNotice),
        reinterpret_cast<LPVOID*>(&g_originalUseDone),
        reinterpret_cast<LPVOID*>(&g_originalWeenieError),
        reinterpret_cast<LPVOID*>(&g_originalWeenieErrorWithString),
    };
    void** installed[] = {
        &g_attemptFailedTarget,
        &g_targetedUsageConfirmationTarget,
        &g_craftConfirmationNoticeTarget,
        &g_useDoneTarget,
        &g_weenieErrorTarget,
        &g_weenieErrorWithStringTarget,
    };
    const uint32_t hookCount = static_cast<uint32_t>(sizeof(targets) / sizeof(targets[0]));
    uint32_t createdMask = 0u;
    for (uint32_t index = 0u; index < hookCount; ++index) {
        if (*installed[index]) continue;
        if (MH_CreateHook(targets[index], detours[index], originals[index]) != MH_OK ||
            MH_EnableHook(targets[index]) != MH_OK) {
            MH_RemoveHook(targets[index]);
            *originals[index] = nullptr;
            for (uint32_t rollback = 0u; rollback < hookCount; ++rollback) {
                if ((createdMask & (1u << rollback)) == 0u) continue;
                MH_RemoveHook(targets[rollback]);
                *installed[rollback] = nullptr;
                *originals[rollback] = nullptr;
            }
            return false;
        }
        *installed[index] = targets[index];
        createdMask |= 1u << index;
    }
    // v105: best-effort, and only on the expected prologue -- without it the refusal codes stay 0
    // and everything else works as before.
    if (!g_serverSaysAttemptFailedTarget) {
        void* target = reinterpret_cast<void*>(base + SERVER_SAYS_ATTEMPT_FAILED_RVA);
        if (!PrologueMatches(base + SERVER_SAYS_ATTEMPT_FAILED_RVA,
                SERVER_SAYS_ATTEMPT_FAILED_PROLOGUE, sizeof(SERVER_SAYS_ATTEMPT_FAILED_PROLOGUE))) {
            OutputDebugStringA(
                "acbridge: ServerSaysAttemptFailed prologue mismatch; refusal codes not hooked\n");
        } else if (MH_CreateHook(target, reinterpret_cast<LPVOID>(&HookedServerSaysAttemptFailed),
                       reinterpret_cast<LPVOID*>(&g_originalServerSaysAttemptFailed)) != MH_OK ||
                   MH_EnableHook(target) != MH_OK) {
            MH_RemoveHook(target);
            g_originalServerSaysAttemptFailed = nullptr;
        } else {
            g_serverSaysAttemptFailedTarget = target;
        }
    }
    // #1945: best-effort too -- without it the empty mana stone's question stays the hidden
    // client's own dialog, as before.
    if (!g_manaStoneConfirmationTarget) {
        void* target = reinterpret_cast<void*>(base + MANA_STONE_CONFIRMATION_RVA);
        if (!PrologueMatches(base + MANA_STONE_CONFIRMATION_RVA,
                MANA_STONE_CONFIRMATION_PROLOGUE, sizeof(MANA_STONE_CONFIRMATION_PROLOGUE))) {
            OutputDebugStringA(
                "acbridge: TargetedUsageConfirmation_ManaStone prologue mismatch; not hooked\n");
        } else if (MH_CreateHook(target, reinterpret_cast<LPVOID>(&HookedManaStoneConfirmation),
                       reinterpret_cast<LPVOID*>(&g_originalManaStoneConfirmation)) != MH_OK ||
                   MH_EnableHook(target) != MH_OK) {
            MH_RemoveHook(target);
            g_originalManaStoneConfirmation = nullptr;
        } else {
            g_manaStoneConfirmationTarget = target;
        }
    }
    return g_attemptFailedTarget && g_targetedUsageConfirmationTarget &&
        g_craftConfirmationNoticeTarget && g_useDoneTarget && g_weenieErrorTarget &&
        g_weenieErrorWithStringTarget;
}

bool AcBridge_RemoveInventoryOperationHooks(DWORD renderThreadId) {
    using namespace InventoryOperationPrivate;
    if (!g_attemptFailedTarget && !g_targetedUsageConfirmationTarget &&
        !g_craftConfirmationNoticeTarget && !g_useDoneTarget && !g_weenieErrorTarget &&
        !g_weenieErrorWithStringTarget && !g_serverSaysAttemptFailedTarget &&
        !g_manaStoneConfirmationTarget) return true;
    const LONG lastTid = InterlockedCompareExchange(
        &g_attemptFailedLastThreadId, 0, 0);
    const LONG unattributedTid = InterlockedCompareExchange(
        &g_attemptFailedUnattributedThreadId, 0, 0);
    const LONG confirmationLastTid = InterlockedCompareExchange(
        &g_confirmationHookLastThreadId, 0, 0);
    const LONG confirmationUnattributedTid = InterlockedCompareExchange(
        &g_confirmationHookUnattributedThreadId, 0, 0);
    const LONG answerLastTid = InterlockedCompareExchange(&g_answerHookLastThreadId, 0, 0);
    const LONG answerUnattributedTid = InterlockedCompareExchange(
        &g_answerHookUnattributedThreadId, 0, 0);
    if (renderThreadId == 0u ||
        InterlockedCompareExchange(&g_answerHookDepth, 0, 0) != 0 ||
        InterlockedCompareExchange(&g_answerHookForeignThreadSeen, 0, 0) != 0 ||
        (answerUnattributedTid != 0 &&
         answerUnattributedTid != static_cast<LONG>(renderThreadId)) ||
        (answerLastTid != 0 && answerLastTid != static_cast<LONG>(renderThreadId)) ||
        InterlockedCompareExchange(&g_attemptFailedDepth, 0, 0) != 0 ||
        InterlockedCompareExchange(&g_confirmationHookDepth, 0, 0) != 0 ||
        InterlockedCompareExchange(&g_confirmationHookForeignThreadSeen, 0, 0) != 0 ||
          InterlockedCompareExchange(&g_attemptFailedForeignThreadSeen, 0, 0) != 0 ||
          (unattributedTid != 0 && unattributedTid != static_cast<LONG>(renderThreadId)) ||
          (lastTid != 0 && lastTid != static_cast<LONG>(renderThreadId)) ||
          (confirmationUnattributedTid != 0 &&
           confirmationUnattributedTid != static_cast<LONG>(renderThreadId)) ||
          (confirmationLastTid != 0 &&
           confirmationLastTid != static_cast<LONG>(renderThreadId))) {
        return false;
    }
    if (g_active.active && g_active.awaitingConfirmation &&
        g_active.confirmationKind == AC_CRAFTING_CONFIRMATION_KIND_SERVER_CHANCE) {
        HMODULE module = AcClientModule();
        if (module) {
            __try {
                reinterpret_cast<ConfirmationResponseFn>(
                    reinterpret_cast<uintptr_t>(module) + CONFIRMATION_RESPONSE_RVA)(
                        g_active.serverType, g_active.serverContext, 0u);
            } __except (EXCEPTION_EXECUTE_HANDLER) {
                return false;
            }
        }
    }
    void** installed[] = { &g_manaStoneConfirmationTarget, &g_serverSaysAttemptFailedTarget,
        &g_weenieErrorWithStringTarget,
        &g_weenieErrorTarget, &g_useDoneTarget, &g_craftConfirmationNoticeTarget,
        &g_targetedUsageConfirmationTarget, &g_attemptFailedTarget };
    LPVOID* originals[] = {
        reinterpret_cast<LPVOID*>(&g_originalManaStoneConfirmation),
        reinterpret_cast<LPVOID*>(&g_originalServerSaysAttemptFailed),
        reinterpret_cast<LPVOID*>(&g_originalWeenieErrorWithString),
        reinterpret_cast<LPVOID*>(&g_originalWeenieError),
        reinterpret_cast<LPVOID*>(&g_originalUseDone),
        reinterpret_cast<LPVOID*>(&g_originalCraftConfirmationNotice),
        reinterpret_cast<LPVOID*>(&g_originalTargetedUsageConfirmation),
        reinterpret_cast<LPVOID*>(&g_originalAttemptFailed),
    };
    const uint32_t hookCount = static_cast<uint32_t>(sizeof(installed) / sizeof(installed[0]));
    for (uint32_t index = 0u; index < hookCount; ++index) {
        if (!*installed[index]) continue;
        const MH_STATUS removed = MH_RemoveHook(*installed[index]);
        if (removed != MH_OK && removed != MH_ERROR_NOT_CREATED) return false;
        *installed[index] = nullptr;
        *originals[index] = nullptr;
    }
    ClearConfirmationSnapshot();
    return true;
}
