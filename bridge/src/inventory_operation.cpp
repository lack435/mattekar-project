// inventory_operation.cpp -- ADR 0017 inventory operations: the request mailbox, result
// publication, confirmation answers and target queries, and the per-frame tick. The
// client-notice hooks and native dispatch live in inventory_operation_hooks.cpp and
// inventory_operation_dispatch.cpp.

#include "inventory_operation.h"
#include "client_module.h"
#include "inventory_operation_policy.h"
#include "inventory_operation_internal.h"
#include "external_container_capture.h"
#include "ui_events_hook.h"

#include <stdint.h>
#include <string.h>

namespace InventoryOperationPrivate {
    AcBridgeShared* g_shared = nullptr;
    HANDLE g_mutex = nullptr;
    bool g_nativeReadyInitialized = false;
    bool g_lastNativeReady = true;
    bool g_reconcilePending = false;
    bool g_pendingForeignFailure = false;
    UseOnDispatchContext g_useOnDispatch{};
    ActiveOperation g_active{};

    bool PrologueMatches(uintptr_t at, const uint8_t* signature, size_t length) {
        __try {
            const uint8_t* bytes = reinterpret_cast<const uint8_t*>(at);
            for (size_t index = 0; index < length; ++index) {
                if (bytes[index] != signature[index]) return false;
            }
            return true;
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            return false;
        }
    }

    bool LockInput() {
        if (!g_mutex) return false;
        const DWORD result = WaitForSingleObject(g_mutex, 0);
        return result == WAIT_OBJECT_0 || result == WAIT_ABANDONED;
    }

    void UnlockInput() {
        if (g_mutex) ReleaseMutex(g_mutex);
    }

    uint64_t Join(uint32_t lo, uint32_t hi) {
        return (static_cast<uint64_t>(hi) << 32) | lo;
    }

    bool IsTerminal(uint32_t state) {
        return state == AC_INVENTORY_OPERATION_SUCCEEDED ||
            state == AC_INVENTORY_OPERATION_FAILED ||
            state == AC_INVENTORY_OPERATION_CANCELLED ||
            state == AC_INVENTORY_OPERATION_TIMED_OUT ||
            state == AC_INVENTORY_OPERATION_INDETERMINATE;
    }

    uint32_t PublishResult(AcInventoryExtension& ext, uint32_t requestSeq,
                           uint64_t requestId, uint32_t action, uint32_t state,
                           uint32_t error, uint32_t flags,
                           uint32_t sourceIid = 0, uint32_t targetIid = 0,
                           uint32_t destinationIid = 0, uint32_t nativeError = 0) {
        const uint32_t previous = ext.results.result_publish_seq;
        const uint32_t resultSeq = AcBridge_InventorySeqNext(previous);
        const uint32_t slot = AcInventoryOperationResultSlot(resultSeq);
        uint32_t newOldest = ext.results.oldest_retained_seq;
        if (previous == 0u || newOldest == 0u) {
            newOldest = resultSeq;
        } else {
            uint32_t retained = AcBridge_InventorySeqDistance(newOldest, previous) + 1u;
            while (retained >= AC_INVENTORY_RESULT_MAX ||
                   AcInventoryOperationResultSlot(newOldest) == slot) {
                newOldest = AcBridge_InventorySeqNext(newOldest);
                --retained;
            }
        }
        AcInventoryOperationResult result{};
        result.published_seq = resultSeq;
        result.request_seq = requestSeq;
        result.request_id_lo = static_cast<uint32_t>(requestId);
        result.request_id_hi = static_cast<uint32_t>(requestId >> 32);
        result.bridge_epoch = ext.header.bridge_epoch;
        result.player_epoch = ext.inventory.header.player_epoch;
        result.action = action;
        result.state = state;
        result.error_code = error;
        result.flags = flags | (IsTerminal(state) ? AC_INVENTORY_RESULT_TERMINAL : 0u);
        result.source_iid = sourceIid;
        result.target_iid = targetIid;
        result.destination_iid = destinationIid;
        result.native_error = nativeError;
        result.observed_inventory_generation_lo = ext.inventory.header.generation_lo;
        result.observed_inventory_generation_hi = ext.inventory.header.generation_hi;
        result.observed_external_generation_lo = ext.external.header.generation_lo;
        result.observed_external_generation_hi = ext.external.header.generation_hi;
        result.observed_vendor_generation_lo = ext.vendor.header.generation_lo;
        result.observed_vendor_generation_hi = ext.vendor.header.generation_hi;
        _InterlockedIncrement(reinterpret_cast<long volatile*>(&ext.results.seq));
        _ReadWriteBarrier();
        ext.results.results[slot] = result;
        ext.results.oldest_retained_seq = newOldest;
        _ReadWriteBarrier();
        ext.results.result_publish_seq = resultSeq;
        _ReadWriteBarrier();
        _InterlockedIncrement(reinterpret_cast<long volatile*>(&ext.results.seq));
        return resultSeq;
    }

    void SetTerminal(AcInventoryExtension& ext, uint32_t state, uint32_t error,
                     uint32_t flags = AC_INVENTORY_RESULT_NONE, uint32_t nativeError = 0u) {
        if (!g_active.active) return;
        if (g_active.terminal.state == AC_INVENTORY_OPERATION_NONE) {
            flags |= AcInventoryOperationGameScreenTextFlag(g_active.awaitingConfirmation,
                g_active.screenTextBaseline, AcBridge_ReadScreenTextSeq());
        }
        AcInventoryOperationLatchTerminalDecision(
            g_active.terminal, state, error, flags, nativeError);
        if (g_active.terminal.published_seq == 0u) {
            if (!AcInventoryOperationResultCapacityAvailable(ext, 1u)) {
                ext.results.flags |= AC_INVENTORY_RESULTS_BACKPRESSURE;
                return;
            }
            const uint32_t publishedSeq = PublishResult(ext, g_active.requestSeq,
                g_active.requestId, g_active.action, g_active.terminal.state,
                g_active.terminal.error, g_active.terminal.flags,
                g_active.sourceIid, g_active.targetIid, g_active.destinationIid,
                g_active.terminal.native_error);
            AcInventoryOperationRecordTerminalPublication(
                g_active.terminal, publishedSeq);
        }
        if (LockInput()) {
            AcInventoryOperationFinalizeTerminalMailbox(
                ext.mailbox, g_active.requestSeq, g_active.terminal);
            UnlockInput();
            if (g_active.action == AC_INVENTORY_ACTION_USE_SOURCE_ON_TARGET)
                ClearConfirmationSnapshot();
            g_active = ActiveOperation{};
        }
    }

    void ReconcileRetainedRequest(AcInventoryExtension& ext) {
        AcInventoryOperationMailbox& mailbox = ext.mailbox;
        const uint64_t requestId = Join(mailbox.request_id_lo, mailbox.request_id_hi);
        if (!requestId || mailbox.accepted_seq == 0u) return;
        if (mailbox.terminal_result_seq != 0u &&
            AcInventoryOperationSequenceReached(mailbox.terminal_ack_seq,
                                                mailbox.terminal_result_seq)) {
            mailbox.dispatch_state = AC_INVENTORY_DISPATCH_NONE;
            mailbox.terminal_request_seq = 0;
            mailbox.terminal_result_seq = 0;
            mailbox.terminal_state = AC_INVENTORY_OPERATION_NONE;
            return;
        }
        AcInventoryOperationResult retained{};
        if (AcInventoryOperationFindTerminal(ext, requestId, &retained)) {
            mailbox.terminal_request_seq = retained.request_seq;
            mailbox.terminal_result_seq = retained.published_seq;
            mailbox.terminal_state = retained.state;
            mailbox.dispatch_state = AC_INVENTORY_DISPATCH_TERMINAL;
            return;
        }
        if (!AcInventoryOperationResultCapacityAvailable(ext, 1u)) return;
        const bool notDispatched = mailbox.dispatch_state == AC_INVENTORY_DISPATCH_NONE ||
            mailbox.dispatch_state == AC_INVENTORY_DISPATCH_VALIDATING ||
            mailbox.dispatch_state == AC_INVENTORY_DISPATCH_NOT_DISPATCHED;
        const uint32_t state = notDispatched ? AC_INVENTORY_OPERATION_CANCELLED
                                              : AC_INVENTORY_OPERATION_INDETERMINATE;
        const uint32_t resultSeq = PublishResult(ext, mailbox.accepted_seq, requestId,
            mailbox.action, state, AC_INVENTORY_ERROR_BRIDGE_RESET,
            AC_INVENTORY_RESULT_RECONCILED, mailbox.source_iid,
            mailbox.target_iid, mailbox.destination_iid);
        mailbox.terminal_request_seq = mailbox.accepted_seq;
        mailbox.terminal_result_seq = resultSeq;
        mailbox.terminal_state = state;
        mailbox.dispatch_state = AC_INVENTORY_DISPATCH_TERMINAL;
    }

    bool ConsumeConfirmationResponse(uintptr_t base, AcInventoryExtension& ext,
                                     bool nativeReady) {
        if (!g_active.active || !g_active.awaitingConfirmation || !g_shared)
            return false;
        if (!LockInput()) return false;
        AcCraftingConfirmationResponse& channel =
            g_shared->crafting_confirmation.response;
        if (channel.publish_seq == channel.accepted_seq) {
            UnlockInput();
            return false;
        }
        const AcCraftingConfirmationResponse response = channel;
        channel.accepted_seq = channel.publish_seq;
        const AcCraftingConfirmationSnapshot& snapshot =
            g_shared->crafting_confirmation.snapshot;
        const bool valid = response.schema == AC_CRAFTING_CONFIRMATION_SCHEMA &&
            response.bridge_epoch == ext.header.bridge_epoch &&
            response.player_epoch == g_active.playerEpoch &&
            response.request_seq == g_active.requestSeq &&
            Join(response.request_id_lo, response.request_id_hi) == g_active.requestId &&
            response.confirmation_generation == g_active.confirmationGeneration &&
            response.confirmation_generation == snapshot.generation &&
            (snapshot.flags & (AC_CRAFTING_CONFIRMATION_VALID |
                               AC_CRAFTING_CONFIRMATION_ACTIVE)) ==
                (AC_CRAFTING_CONFIRMATION_VALID |
                 AC_CRAFTING_CONFIRMATION_ACTIVE) &&
            (response.decision == AC_CRAFTING_CONFIRMATION_DECISION_ACCEPT ||
             response.decision == AC_CRAFTING_CONFIRMATION_DECISION_DECLINE);
        UnlockInput();
        if (!valid) return false;

        const bool accept =
            response.decision == AC_CRAFTING_CONFIRMATION_DECISION_ACCEPT;
        const uint32_t kind = g_active.confirmationKind;
        const uint32_t serverType = g_active.serverType;
        const uint32_t serverContext = g_active.serverContext;
        ClearConfirmationSnapshot();
        g_active.awaitingConfirmation = false;
        g_active.confirmationGeneration = 0u;
        g_active.confirmationKind = AC_CRAFTING_CONFIRMATION_KIND_NONE;
        g_active.serverType = 0u;
        g_active.serverContext = 0u;
        // Screen lines shown while the question was open were not this answer's; a line the
        // native accept or decline path shows synchronously below is.
        const uint32_t screenTextAtAnswer = AcBridge_ReadScreenTextSeq();
        g_active.screenTextBaseline = screenTextAtAnswer;

        if (!accept) {
            if (kind == AC_CRAFTING_CONFIRMATION_KIND_SERVER_CHANCE) {
                __try {
                    reinterpret_cast<ConfirmationResponseFn>(
                        base + CONFIRMATION_RESPONSE_RVA)(
                            serverType, serverContext, 0u);
                } __except (EXCEPTION_EXECUTE_HANDLER) {
                    SetTerminal(ext, AC_INVENTORY_OPERATION_INDETERMINATE,
                        AC_INVENTORY_ERROR_NATIVE_EXCEPTION);
                    return true;
                }
            }
            SetTerminal(ext, AC_INVENTORY_OPERATION_CANCELLED,
                AC_INVENTORY_ERROR_CONFIRMATION_CANCELLED);
            return true;
        }

        bool continued = false;
        __try {
            if (kind == AC_CRAFTING_CONFIRMATION_KIND_LOCAL_DESTRUCTIVE) {
                continued = reinterpret_cast<UseWithTargetFn>(
                    base + USE_WITH_TARGET_RVA)(
                        g_active.sourceIid, g_active.targetIid);
            } else if (kind == AC_CRAFTING_CONFIRMATION_KIND_SERVER_CHANCE) {
                continued = reinterpret_cast<ConfirmationResponseFn>(
                    base + CONFIRMATION_RESPONSE_RVA)(
                        serverType, serverContext, 1u);
            }
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            SetTerminal(ext, AC_INVENTORY_OPERATION_INDETERMINATE,
                AC_INVENTORY_ERROR_NATIVE_EXCEPTION);
            return true;
        }
        if (!continued) {
            SetTerminal(ext, AC_INVENTORY_OPERATION_FAILED,
                AC_INVENTORY_ERROR_NATIVE_REJECTED);
            return true;
        }
        if (kind == AC_CRAFTING_CONFIRMATION_KIND_LOCAL_DESTRUCTIVE) {
            // Retail's TargetedUsageCallback raises the UI busy count after this send; the
            // server's UseDone lowers it again, so skipping it would wrap m_cBusy below zero.
            __try {
                if (void* ui = reinterpret_cast<GetUiSystemFn>(base + GET_UI_SYSTEM_RVA)()) {
                    reinterpret_cast<IncrementBusyCountFn>(base + INCREMENT_BUSY_COUNT_RVA)(ui);
                }
            } __except (EXCEPTION_EXECUTE_HANDLER) {
                // The use is already on its way; a missed busy raise only affects the cursor.
            }
        }
        BaselineServerAnswer(g_active);
        g_active.screenTextBaseline = screenTextAtAnswer;
        g_active.startedMs = GetTickCount64();
        g_active.nativeBusyObserved = !nativeReady;
        if (LockInput()) {
            ext.mailbox.dispatch_state = g_active.awaitingConfirmation
                ? AC_INVENTORY_DISPATCH_AWAITING_CONFIRMATION
                : AC_INVENTORY_DISPATCH_AWAITING_RESPONSE;
            UnlockInput();
        }
        return true;
    }

    bool PublishForeignNotice(AcInventoryExtension& ext, uint32_t state,
                              uint32_t reservedAfter = 0u) {
        if (!AcInventoryOperationResultCapacityAvailable(ext, 1u + reservedAfter)) {
            ext.results.flags |= AC_INVENTORY_RESULTS_BACKPRESSURE;
            return false;
        }
        PublishResult(ext, 0, 0, AC_INVENTORY_ACTION_NONE, state,
            AC_INVENTORY_ERROR_NONE, AC_INVENTORY_RESULT_FOREIGN_NATIVE);
        return true;
    }

    // v106 (#1946): the last target-mode hover question answered.
    uint32_t g_answeredTargetQuerySeq = 0u;
    // A question not askable yet (the snapshot incomplete, the source not found): its UNAVAILABLE
    // goes out once, and it is asked again each tick until it can be answered.
    uint32_t g_pendingTargetQuerySeq = 0u;

    // Answer Mattekar's target-mode hover question ("would this source take this target?") with the
    // client's own predicate, as retail's ClientUISystem::UpdateCursorState does for its cursor
    // (ItemHolder::IsTargetCompatibleWithTargetingObject). TargetCompatibleWithObject is called
    // quiet (arg3 1: no refusal line) and without the success line (arg4 0), so it only reads.
    void AnswerTargetQuery(uintptr_t base, AcInventoryExtension& ext) {
        const uint32_t seq = ext.mailbox.target_query_seq;
        if (seq == g_answeredTargetQuerySeq) return;
        _ReadWriteBarrier();
        const uint32_t sourceIid = ext.mailbox.target_query_source_iid;
        const uint32_t targetIid = ext.mailbox.target_query_target_iid;
        uint32_t result = AC_TARGET_QUERY_NONE;
        bool settled = true;
        if (sourceIid || targetIid) {
            result = AC_TARGET_QUERY_UNAVAILABLE;
            if (AcInventoryTargetQueryAskable(ext.inventory, sourceIid, targetIid)) {
                __try {
                    result = reinterpret_cast<TargetCompatibleFn>(base + TARGET_COMPATIBLE_RVA)(
                        targetIid, sourceIid, 1u, 0u)
                        ? AC_TARGET_QUERY_COMPATIBLE : AC_TARGET_QUERY_INCOMPATIBLE;
                } __except (EXCEPTION_EXECUTE_HANDLER) {
                    result = AC_TARGET_QUERY_UNAVAILABLE;
                }
            } else {
                settled = false;
            }
        }
        if (settled) {
            g_answeredTargetQuerySeq = seq;
        } else if (seq == g_pendingTargetQuerySeq) {
            return;
        } else {
            g_pendingTargetQuerySeq = seq;
        }
        _InterlockedIncrement(reinterpret_cast<long volatile*>(&ext.results.seq));
        _ReadWriteBarrier();
        ext.results.target_query_seq = seq;
        ext.results.target_query_source_iid = sourceIid;
        ext.results.target_query_target_iid = targetIid;
        ext.results.target_query_result = result;
        _ReadWriteBarrier();
        _InterlockedIncrement(reinterpret_cast<long volatile*>(&ext.results.seq));
    }
}  // namespace InventoryOperationPrivate

void AcBridge_InventoryOperationsInitialize(AcBridgeShared* shared, HANDLE inputMutex) {
    using namespace InventoryOperationPrivate;
    g_shared = shared;
    g_mutex = inputMutex;
    g_nativeReadyInitialized = false;
    g_lastNativeReady = true;
    g_reconcilePending = shared != nullptr;
    g_active = ActiveOperation{};
    g_useOnDispatch = UseOnDispatchContext{};
    g_pendingForeignFailure = false;
    // A reloaded bridge answers the question standing in the mailbox on its first tick.
    g_answeredTargetQuerySeq = shared ? ~shared->inventory_extension.mailbox.target_query_seq : 0u;
    g_pendingTargetQuerySeq = g_answeredTargetQuerySeq;
    if (shared) {
        AcCraftingConfirmationResponse& response =
            shared->crafting_confirmation.response;
        memset(&response, 0, sizeof(response));
        response.schema = AC_CRAFTING_CONFIRMATION_SCHEMA;
        response.bridge_epoch = shared->inventory_extension.header.bridge_epoch;
        ClearConfirmationSnapshot();
    }
}

void AcBridge_InventoryOperationsShutdown() {
    using namespace InventoryOperationPrivate;
    g_shared = nullptr;
    g_mutex = nullptr;
    g_nativeReadyInitialized = false;
    g_reconcilePending = false;
    g_active = ActiveOperation{};
    g_useOnDispatch = UseOnDispatchContext{};
    g_pendingForeignFailure = false;
}

void AcBridge_TickInventoryOperations(AcBridgeShared* shared) {
    using namespace InventoryOperationPrivate;
    if (!shared || shared != g_shared) return;
    AcInventoryExtension& ext = shared->inventory_extension;

    if (g_reconcilePending) {
        if (!LockInput()) return;
        ReconcileRetainedRequest(ext);
        ext.mailbox.bridge_epoch = ext.header.bridge_epoch;
        g_reconcilePending = false;
        UnlockInput();
    }

    HMODULE module = AcClientModule();
    if (!module) return;
    const uintptr_t base = reinterpret_cast<uintptr_t>(module);
    const bool ready = ReadNativeReady(base);
    if (!g_nativeReadyInitialized) {
        g_nativeReadyInitialized = true;
        g_lastNativeReady = ready;
    } else if (ready != g_lastNativeReady && !g_active.active) {
        if (LockInput()) {
            const bool bridgeRequestActive =
                ext.mailbox.dispatch_state != AC_INVENTORY_DISPATCH_NONE &&
                ext.mailbox.dispatch_state != AC_INVENTORY_DISPATCH_TERMINAL;
            if (!bridgeRequestActive) {
                PublishForeignNotice(ext, ready ? AC_INVENTORY_OPERATION_SUCCEEDED
                                                : AC_INVENTORY_OPERATION_PENDING);
            }
            UnlockInput();
        }
    }
    g_lastNativeReady = ready;
    AnswerTargetQuery(base, ext);

    if (g_active.active) {
        if (g_active.terminal.state != AC_INVENTORY_OPERATION_NONE) {
            SetTerminal(ext, g_active.terminal.state, g_active.terminal.error,
                g_active.terminal.flags, g_active.terminal.native_error);
            return;
        }
        if (g_active.awaitingConfirmation) {
            if (ext.inventory.header.player_epoch != g_active.playerEpoch) {
                SetTerminal(ext, AC_INVENTORY_OPERATION_INDETERMINATE,
                    AC_INVENTORY_ERROR_CONFIRMATION_STALE);
                return;
            }
            const ULONGLONG confirmationElapsed =
                GetTickCount64() - g_active.startedMs;
            if (confirmationElapsed >= CONFIRMATION_TIMEOUT_MS) {
                if (g_active.confirmationKind ==
                    AC_CRAFTING_CONFIRMATION_KIND_SERVER_CHANCE) {
                    __try {
                        reinterpret_cast<ConfirmationResponseFn>(
                            base + CONFIRMATION_RESPONSE_RVA)(
                                g_active.serverType, g_active.serverContext, 0u);
                    } __except (EXCEPTION_EXECUTE_HANDLER) {
                        SetTerminal(ext, AC_INVENTORY_OPERATION_INDETERMINATE,
                            AC_INVENTORY_ERROR_NATIVE_EXCEPTION);
                        return;
                    }
                }
                SetTerminal(ext, AC_INVENTORY_OPERATION_TIMED_OUT,
                    AC_INVENTORY_ERROR_TIMEOUT);
                return;
            }
            if (LockInput()) {
                ext.mailbox.dispatch_state =
                    AC_INVENTORY_DISPATCH_AWAITING_CONFIRMATION;
                UnlockInput();
            }
            ConsumeConfirmationResponse(base, ext, ready);
            return;
        }
        if (!ready) g_active.nativeBusyObserved = true;
        const uint32_t failureReserved = static_cast<uint32_t>(
            InterlockedCompareExchange(&g_nativeFailureWriteSeq, 0, 0));
        MemoryBarrier();
        const AcInventoryNativeFailureScan failureScan =
            AcInventoryOperationScanNativeFailures(g_nativeFailureIids,
                g_nativeFailureReadySeqs, failureReserved,
                static_cast<uint32_t>(g_active.nativeFailureSerial), g_active.sourceIid,
                g_nativeFailureCodes);
        g_active.nativeFailureSerial = static_cast<LONG>(failureScan.consumed_seq);
        g_pendingForeignFailure = g_pendingForeignFailure ||
            failureScan.foreign_count != 0u;
        if (g_pendingForeignFailure && LockInput()) {
            if (PublishForeignNotice(ext, AC_INVENTORY_OPERATION_FAILED, 1u))
                g_pendingForeignFailure = false;
            UnlockInput();
        }
        if (failureScan.overflow && !failureScan.matching) {
            SetTerminal(ext, AC_INVENTORY_OPERATION_INDETERMINATE,
                AC_INVENTORY_ERROR_RESULT_OVERRUN, AC_INVENTORY_RESULT_RECONCILED);
            return;
        }
        const bool take = g_active.action == AC_INVENTORY_ACTION_TAKE_PREFERRED ||
            g_active.action == AC_INVENTORY_ACTION_TAKE_EXACT;
        const bool storeExact = g_active.action == AC_INVENTORY_ACTION_STORE_EXACT;
        const bool placeHookExact =
            g_active.action == AC_INVENTORY_ACTION_PLACE_HOOK_EXACT;
        const bool vendorCommit =
            g_active.action == AC_INVENTORY_ACTION_VENDOR_COMMIT;
        const bool transfer =
            g_active.action == AC_INVENTORY_ACTION_GIVE ||
            g_active.action == AC_INVENTORY_ACTION_DROP;
        const bool expected = vendorCommit
            ? AcInventoryOperationExpectedVendorState(
                ext.vendor, g_active.vendorBuy, g_active.sourceIid,
                g_active.initialVendorSession, g_active.initialVendorResponse,
                g_active.initialVendorGeneration,
                g_active.initialVendorAvailable, g_active.vendorCurrencyDelta)
            : g_active.action == AC_INVENTORY_ACTION_CLOSE_EXTERNAL
              ? AcBridge_ReadExternalContainerOpenIid() != g_active.sourceIid
              : take ? AcInventoryOperationExpectedTakeState(
                  ext.inventory, ext.external, g_active.action, g_active.sourceIid,
                  g_active.destinationIid, g_active.ordinal, g_active.sourceWcid,
                  g_active.sourceMaxStack, g_active.initialSourceStack,
                  g_active.initialOwnedStackTotal, g_active.initialGeneration,
                  g_active.initialExternalGeneration, g_active.initialExternalSession,
                  g_active.initialExternalRoot)
              : storeExact ? AcInventoryOperationExpectedStoreState(
                  ext.inventory, ext.external, g_active.sourceIid,
                  g_active.destinationIid, g_active.ordinal,
                  g_active.initialGeneration, g_active.initialExternalGeneration,
                  g_active.initialExternalSession, g_active.initialExternalRoot)
              : placeHookExact ? AcInventoryOperationExpectedHookPlacementState(
                  ext.inventory, ext.external, g_active.sourceIid,
                  g_active.destinationIid, g_active.ordinal,
                  g_active.initialGeneration, g_active.initialExternalGeneration,
                  g_active.initialExternalSession, g_active.initialExternalRoot,
                  ReadWorldStack(base, g_active.sourceIid).container_iid)
              : transfer ? AcInventoryOperationExpectedTransferState(
                  ext.inventory, g_active.sourceIid, g_active.quantity,
                  g_active.initialSourceStack, g_active.initialGeneration)
              : g_active.externalSplit ? AcInventoryOperationExpectedExternalSplitState(
                    ext.inventory, ext.external, g_active.sourceIid, g_active.sourceWcid,
                    g_active.sourceMaxStack, g_active.initialSourceStack, g_active.quantity,
                    g_active.destinationIid, g_active.ordinal, g_active.initialGeneration,
                    g_active.initialExternalGeneration, g_active.initialExternalSession,
                    g_active.initialExternalRoot)
              : g_active.action == AC_INVENTORY_ACTION_SPLIT_FROM_WORLD && g_active.sourceMaxStack <= 1u
              ? AcInventoryOperationExpectedWorldTakeState(
                  ext.inventory, g_active.sourceIid, g_active.initialGeneration)
            : g_active.action == AC_INVENTORY_ACTION_SPLIT_FROM_WORLD
              ? AcInventoryOperationExpectedWorldSplitState(
                  ext.inventory, g_active.sourceIid, g_active.sourceWcid, g_active.quantity,
                  g_active.initialSourceStack, g_active.initialOwnedStackTotal,
                  g_active.initialGeneration, ReadWorldStack(base, g_active.sourceIid))
                : g_active.groundMerge ? AcInventoryOperationExpectedGroundMergeState(
                    ext.inventory, g_active.sourceIid, g_active.targetIid, g_active.sourceWcid,
                    g_active.quantity, g_active.initialSourceStack, g_active.initialDestinationStack,
                    g_active.initialGeneration, ReadWorldStack(base, g_active.sourceIid))
                : AcInventoryOperationExpectedState(
                  ext.inventory, g_active.action,
                  g_active.sourceIid,
                  g_active.action == AC_INVENTORY_ACTION_MERGE
                      ? g_active.targetIid : g_active.destinationIid,
                  g_active.ordinal,
                  g_active.initialSourceStack, g_active.initialDestinationStack,
                  g_active.initialGeneration);
        const bool ambiguousVendorResponse = vendorCommit && !expected &&
            AcInventoryOperationVendorResponseAdvanced(
                ext.vendor, g_active.vendorBuy, g_active.sourceIid,
                g_active.initialVendorSession, g_active.initialVendorResponse,
                g_active.initialVendorGeneration,
                g_active.initialVendorAvailable, g_active.vendorCurrencyDelta) &&
            !AcInventoryOperationVendorSaleSettling(ext.vendor, g_active.vendorBuy,
                g_active.initialVendorAvailable, g_active.vendorCurrencyDelta);
        if (ambiguousVendorResponse && !failureScan.matching) {
            SetTerminal(ext, AC_INVENTORY_OPERATION_INDETERMINATE,
                AC_INVENTORY_ERROR_TIMEOUT, AC_INVENTORY_RESULT_RECONCILED);
            return;
        }
        const ULONGLONG now = GetTickCount64();
        if (g_active.action == AC_INVENTORY_ACTION_USE_SOURCE_ON_TARGET &&
            !failureScan.matching &&
            ext.inventory.header.player_epoch == g_active.playerEpoch) {
            if (!g_active.useDoneSeen &&
                InterlockedCompareExchange(&g_useDoneSeq, 0, 0) != g_active.useDoneBaseline) {
                g_active.useDoneSeen = true;
                g_active.useDoneSeenMs = now;
                g_active.useDoneError = static_cast<uint32_t>(
                    InterlockedCompareExchange(&g_useDoneError, 0, 0));
                if (InterlockedCompareExchange(&g_weenieErrorSeq, 0, 0) !=
                    g_active.weenieErrorBaseline) {
                    g_active.weenieErrorCode = static_cast<uint32_t>(
                        InterlockedCompareExchange(&g_weenieErrorCode, 0, 0));
                }
            }
            const AcInventoryOperationResolution answered =
                AcInventoryOperationResolveUseDone(g_active.useDoneSeen,
                    g_active.useDoneError, g_active.weenieErrorCode, expected,
                    g_active.useDoneSeen ? now - g_active.useDoneSeenMs : 0u);
            if (answered.state != AC_INVENTORY_OPERATION_NONE) {
                SetTerminal(ext, answered.state, answered.error, answered.flags,
                    answered.native_error);
                return;
            }
            // Answered but settling: the UseDone rules decide, not the generic busy-to-ready one.
            if (g_active.useDoneSeen) return;
        }
        const ULONGLONG elapsed = now - g_active.startedMs;
        const bool useAction =
            g_active.action == AC_INVENTORY_ACTION_USE ||
            g_active.action == AC_INVENTORY_ACTION_USE_SOURCE_ON_TARGET;
        const AcInventoryOperationResolution resolution =
            AcInventoryOperationResolve(expected,
                useAction,
                g_active.nativeBusyObserved, ready, failureScan.matching,
                ext.inventory.header.player_epoch != g_active.playerEpoch,
                elapsed, OPERATION_TIMEOUT_MS);
        if (resolution.state != AC_INVENTORY_OPERATION_NONE) {
            SetTerminal(ext, resolution.state, resolution.error, resolution.flags,
                failureScan.matching ? failureScan.matching_code : 0u);
            return;
        }
        return;
    }

    if (g_pendingForeignFailure && LockInput()) {
        if (PublishForeignNotice(ext, AC_INVENTORY_OPERATION_FAILED))
            g_pendingForeignFailure = false;
        UnlockInput();
    }

    if (!LockInput()) return;
    AcInventoryOperationMailbox& mailbox = ext.mailbox;
    AcInventoryOperationRecoverPublishedTerminal(ext);
    if (mailbox.terminal_result_seq != 0u &&
        AcInventoryOperationSequenceReached(mailbox.terminal_ack_seq,
                                            mailbox.terminal_result_seq)) {
        mailbox.dispatch_state = AC_INVENTORY_DISPATCH_NONE;
        mailbox.terminal_request_seq = 0;
        mailbox.terminal_result_seq = 0;
        mailbox.terminal_state = AC_INVENTORY_OPERATION_NONE;
    }
    const bool capacity = AcInventoryOperationResultCapacityAvailable(ext, 3u);
    if (capacity) ext.results.flags &= ~AC_INVENTORY_RESULTS_BACKPRESSURE;
    else ext.results.flags |= AC_INVENTORY_RESULTS_BACKPRESSURE;
    if (mailbox.publish_seq == mailbox.accepted_seq ||
        mailbox.publish_seq != AcBridge_InventorySeqNext(mailbox.accepted_seq) ||
        mailbox.dispatch_state != AC_INVENTORY_DISPATCH_NONE || !capacity) {
        UnlockInput();
        return;
    }

    const AcInventoryOperationMailbox request = mailbox;
    const uint32_t requestSeq = request.publish_seq;
    const uint64_t requestId = Join(request.request_id_lo, request.request_id_hi);
    mailbox.accepted_seq = requestSeq;
    mailbox.dispatch_state = AC_INVENTORY_DISPATCH_VALIDATING;
    const bool worldSplit = request.action == AC_INVENTORY_ACTION_SPLIT_FROM_WORLD;
    const bool groundMerge = AcInventoryOperationIsGroundMerge(request);
    const AcInventoryWorldStack worldSource = (worldSplit || groundMerge)
        ? ReadWorldStack(base, request.source_iid) : AcInventoryWorldStack{};
    uint32_t error = AcInventoryOperationValidateRequest(ext, request, worldSource);
    if (error == AC_INVENTORY_ERROR_NONE && !ready) {
        error = AC_INVENTORY_ERROR_NATIVE_NOT_READY;
    }

    ActiveOperation pending{};
    pending.requestSeq = requestSeq;
    pending.requestId = requestId;
    pending.playerEpoch = request.player_epoch;
    pending.action = request.action;
    pending.externalSplit = AcInventoryOperationIsExternalSplit(request);
    pending.groundMerge = groundMerge;
    pending.sourceIid = request.source_iid;
    pending.targetIid = request.target_iid;
    pending.destinationIid = request.destination_iid;
    pending.ordinal = request.ordinal_or_wield_location;
    pending.quantity = request.quantity;
    pending.nativeFailureSerial = InterlockedCompareExchange(
        &g_nativeFailureWriteSeq, 0, 0);
    pending.screenTextBaseline = AcBridge_ReadScreenTextSeq();
    pending.initialGeneration = Join(ext.inventory.header.generation_lo,
                                     ext.inventory.header.generation_hi);
    pending.initialExternalGeneration = Join(ext.external.header.generation_lo,
                                             ext.external.header.generation_hi);
    pending.initialExternalSession = ext.external.header.session_generation;
    pending.initialExternalRoot = ext.external.header.root_iid;
    pending.initialVendorGeneration = Join(ext.vendor.header.generation_lo,
                                           ext.vendor.header.generation_hi);
    pending.initialVendorSession = ext.vendor.header.session_generation;
    pending.initialVendorResponse = ext.vendor.header.response_generation;
    pending.initialVendorAvailable = ext.vendor.header.available_currency;
    pending.vendorCurrencyDelta = AcInventoryOperationVendorCurrencyDelta(ext, request);
    pending.vendorBuy =
        (request.flags & AC_INVENTORY_REQUEST_VENDOR_BUY) != 0u;
    const bool take = pending.action == AC_INVENTORY_ACTION_TAKE_PREFERRED ||
        pending.action == AC_INVENTORY_ACTION_TAKE_EXACT;
    const AcInventoryNode* source = take
        ? AcInventoryOperationFindExternalNode(ext.external, pending.sourceIid)
        : AcInventoryOperationFindNode(ext.inventory, pending.sourceIid);
    if (worldSplit || groundMerge) {
        pending.initialSourceStack = worldSource.stack_size;
        pending.sourceWcid = worldSource.wcid;
        pending.sourceMaxStack = worldSource.max_stack_size;
        if (worldSplit) {
            pending.initialOwnedStackTotal =
                AcInventoryOperationOwnedStackTotal(ext.inventory, worldSource.wcid);
        }
    } else if (source) {
        pending.initialSourceStack = source->stack_size;
        pending.sourceWcid = source->wcid;
        pending.sourceMaxStack = source->max_stack_size;
        if (take && source->max_stack_size > 1u) {
            pending.initialOwnedStackTotal =
                AcInventoryOperationOwnedStackTotal(ext.inventory, source->wcid);
        }
    }
    if (const AcInventoryNode* destination = AcInventoryOperationFindNode(
        ext.inventory, pending.action == AC_INVENTORY_ACTION_MERGE
            ? pending.targetIid : pending.destinationIid)) {
        pending.initialDestinationStack = destination->stack_size;
    }
    mailbox.dispatch_state = error == AC_INVENTORY_ERROR_NONE
        ? AC_INVENTORY_DISPATCH_DISPATCHED : AC_INVENTORY_DISPATCH_NOT_DISPATCHED;
    UnlockInput();

    PublishResult(ext, requestSeq, requestId, pending.action,
        AC_INVENTORY_OPERATION_ACCEPTED, AC_INVENTORY_ERROR_NONE,
        AC_INVENTORY_RESULT_NONE, pending.sourceIid, pending.targetIid,
        pending.destinationIid);
    if (error != AC_INVENTORY_ERROR_NONE) {
        g_active = pending;
        g_active.active = true;
        SetTerminal(ext, AC_INVENTORY_OPERATION_FAILED, error);
        return;
    }

    if (pending.action == AC_INVENTORY_ACTION_USE_SOURCE_ON_TARGET) {
        BaselineServerAnswer(pending);
        g_useOnDispatch.active = true;
        g_useOnDispatch.requestSeq = pending.requestSeq;
        g_useOnDispatch.requestId = pending.requestId;
        g_useOnDispatch.playerEpoch = pending.playerEpoch;
        g_useOnDispatch.sourceIid = pending.sourceIid;
        g_useOnDispatch.targetIid = pending.targetIid;
    }
    bool dispatched = false;
    __try {
        dispatched = DispatchRequest(base, ext, request, &error);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        error = AC_INVENTORY_ERROR_NATIVE_EXCEPTION;
    }
      if (pending.action == AC_INVENTORY_ACTION_USE_SOURCE_ON_TARGET) {
          pending.awaitingConfirmation = g_useOnDispatch.awaitingConfirmation;
        pending.confirmationGeneration = g_useOnDispatch.confirmationGeneration;
        pending.confirmationKind = g_useOnDispatch.confirmationKind;
        pending.serverType = g_useOnDispatch.serverType;
        pending.serverContext = g_useOnDispatch.serverContext;
        g_useOnDispatch = UseOnDispatchContext{};
    }
    if (!dispatched || error != AC_INVENTORY_ERROR_NONE) {
        g_active = pending;
        g_active.active = true;
        SetTerminal(ext, AC_INVENTORY_OPERATION_FAILED,
            error != AC_INVENTORY_ERROR_NONE ? error
                                             : AC_INVENTORY_ERROR_NATIVE_REJECTED);
        return;
    }

    if (AcInventoryOperationTerminalizesOnDispatch(pending.action)) {
        const uint32_t failureReserved = static_cast<uint32_t>(
            InterlockedCompareExchange(&g_nativeFailureWriteSeq, 0, 0));
        MemoryBarrier();
        const AcInventoryNativeFailureScan failureScan =
            AcInventoryOperationScanNativeFailures(g_nativeFailureIids,
                g_nativeFailureReadySeqs, failureReserved,
                static_cast<uint32_t>(pending.nativeFailureSerial),
                pending.sourceIid, g_nativeFailureCodes);
        g_pendingForeignFailure = g_pendingForeignFailure ||
            failureScan.foreign_count != 0u;
        const AcInventoryOperationResolution resolution =
            AcInventoryOperationResolveDispatch(
                pending.action, failureScan);
        g_active = pending;
        g_active.active = true;
        SetTerminal(ext, resolution.state, resolution.error,
            resolution.flags, failureScan.matching ? failureScan.matching_code : 0u);
        return;
    }

    pending.active = true;
    pending.nativeBusyObserved = !ReadNativeReady(base);
      pending.startedMs = GetTickCount64();
    g_active = pending;
    if (LockInput()) {
        mailbox.dispatch_state = pending.awaitingConfirmation
            ? AC_INVENTORY_DISPATCH_AWAITING_CONFIRMATION
            : AC_INVENTORY_DISPATCH_AWAITING_RESPONSE;
        UnlockInput();
    }
    PublishResult(ext, requestSeq, requestId, pending.action,
        AC_INVENTORY_OPERATION_PENDING, AC_INVENTORY_ERROR_NONE,
        AC_INVENTORY_RESULT_NONE, pending.sourceIid, pending.targetIid,
        pending.destinationIid);
}
