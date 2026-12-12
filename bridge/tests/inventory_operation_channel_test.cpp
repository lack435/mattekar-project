#include "inventory_operation_policy.h"

#include <string.h>

// A hook placement completes when both authoritative generations advance, the
// exact source leaves inventory, and the hook's session ends with a close of the
// same root/session that is the placement's: the server's close after it (#5792:
// game event 0x0052, published SERVER) or the player's (USER), with the source's
// live container on the hook.
static int CheckHookPlacementCompletion(AcInventoryExtension& ext)
{
    const auto placed = [&ext](uint32_t sourceContainer = 900u) {
        return AcInventoryOperationExpectedHookPlacementState(ext.inventory, ext.external,
            100u, 900u, 0u, 5u, 11u, 7u, 900u, sourceContainer);
    };
    if (placed()) return 118;
    ext.inventory.header.generation_lo = 6u;
    ext.inventory.header.node_count = 0u;
    ext.external.header.generation_lo = 12u;
    ext.external.header.external_flags = AC_EXTERNAL_CONTAINER_NONE;
    ext.external.header.close_reason = AC_EXTERNAL_CLOSE_USER;
    if (!placed()) return 119;
    ext.external.header.close_reason = AC_EXTERNAL_CLOSE_SERVER;
    if (!placed()) return 121;
    ext.external.header.close_reason = AC_EXTERNAL_CLOSE_RANGE;
    if (placed()) return 120;
    ext.external.header.close_reason = AC_EXTERNAL_CLOSE_PLAYER_EPOCH;
    if (placed()) return 122;
    // A server close is not a placement while the source is still in the pack, or
    // when the close belongs to another session.
    ext.external.header.close_reason = AC_EXTERNAL_CLOSE_SERVER;
    ext.inventory.header.node_count = 1u;
    if (placed()) return 123;
    ext.inventory.header.node_count = 0u;
    ext.external.header.session_generation = 8u;
    if (placed()) return 124;
    ext.external.header.session_generation = 7u;
    // An unrelated removal of the source (dropped, given, or into another
    // container) followed by a server timer close is not a placement.
    if (placed(0u)) return 125;
    if (placed(901u)) return 126;
    ext.external.header.close_reason = AC_EXTERNAL_CLOSE_USER;
    if (placed(0u)) return 127;
    return 0;
}

static int CheckSequenceAndResultRing(AcInventoryExtension& ext)
{
    if (AcBridge_InventorySeqNext(0u) != 1u) return 1;
    if (AcBridge_InventorySeqNext(UINT32_MAX) != 1u) return 2;
    if (AcBridge_InventorySeqPrevious(1u) != UINT32_MAX) return 3;
    if (AcBridge_InventorySeqDistance(UINT32_MAX, 1u) != 1u) return 4;
    if (AcBridge_InventorySeqDistance(UINT32_MAX - 1u, 1u) != 2u) return 5;

    // Skipping zero makes one physical slot collide within a 64-record window
    // at wrap. The producer must detect this and backpressure at 63 retained
    // records rather than overwrite the oldest unacknowledged result.
    const uint32_t oldest = UINT32_MAX - 62u;
    if (AcInventoryOperationResultSlot(oldest) !=
        AcInventoryOperationResultSlot(1u)) return 6;
    if (AcBridge_InventorySeqDistance(oldest, UINT32_MAX) + 1u != 63u) return 7;

    ext.mailbox.terminal_ack_seq = oldest - 1u;
    ext.results.oldest_retained_seq = oldest;
    ext.results.result_publish_seq = UINT32_MAX;
    uint32_t recordSeq = oldest;
    for (uint32_t index = 0; index < 63u; ++index) {
        ext.results.results[AcInventoryOperationResultSlot(recordSeq)].published_seq = recordSeq;
        recordSeq = AcBridge_InventorySeqNext(recordSeq);
    }
    if (AcInventoryOperationResultCapacityAvailable(ext, 1u)) return 8;
    ext.mailbox.terminal_ack_seq = oldest;
    if (!AcInventoryOperationResultCapacityAvailable(ext, 1u)) return 9;
    if (AcInventoryOperationResultCapacityAvailable(ext, 2u)) return 30;

    // Backward scans cross the boundary without treating zero as a record.
    uint32_t seq = 2u;
    seq = AcBridge_InventorySeqPrevious(seq);
    if (seq != 1u) return 10;
    seq = AcBridge_InventorySeqPrevious(seq);
    if (seq != UINT32_MAX) return 11;

    // A terminal published before the final mailbox lock is recovered on the
    // next tick without appending a duplicate result.
    const uint64_t requestId = 0x1122334455667788ull;
    memset(&ext, 0, sizeof(ext));
    ext.mailbox.accepted_seq = 1u;
    ext.mailbox.dispatch_state = AC_INVENTORY_DISPATCH_NOT_DISPATCHED;
    ext.mailbox.request_id_lo = static_cast<uint32_t>(requestId);
    ext.mailbox.request_id_hi = static_cast<uint32_t>(requestId >> 32);
    ext.results.oldest_retained_seq = UINT32_MAX;
    ext.results.result_publish_seq = 1u;
    AcInventoryOperationResult& accepted =
        ext.results.results[AcInventoryOperationResultSlot(UINT32_MAX)];
    accepted.published_seq = UINT32_MAX;
    accepted.request_seq = 1u;
    accepted.request_id_lo = ext.mailbox.request_id_lo;
    accepted.request_id_hi = ext.mailbox.request_id_hi;
    AcInventoryOperationResult& terminal =
        ext.results.results[AcInventoryOperationResultSlot(1u)];
    terminal.published_seq = 1u;
    terminal.request_seq = 1u;
    terminal.request_id_lo = ext.mailbox.request_id_lo;
    terminal.request_id_hi = ext.mailbox.request_id_hi;
    terminal.state = AC_INVENTORY_OPERATION_FAILED;
    terminal.flags = AC_INVENTORY_RESULT_TERMINAL;
    if (!AcInventoryOperationRecoverPublishedTerminal(ext)) return 12;
    if (ext.mailbox.dispatch_state != AC_INVENTORY_DISPATCH_TERMINAL) return 13;
    if (ext.mailbox.terminal_result_seq != 1u) return 14;
    if (ext.results.result_publish_seq != 1u) return 15;
    return 0;
}

static int CheckReconciliationAndResolution(AcInventoryExtension& ext)
{
    // P2 reconciliation never treats a generation bump alone as an exact move.
    memset(&ext, 0, sizeof(ext));
    ext.inventory.header.node_count = 2u;
    ext.inventory.header.generation_lo = 10u;
    AcInventoryNode& source = ext.inventory.nodes[0];
    source.iid = 100u;
    source.parent_iid = 200u;
    source.parent_kind = AC_INVENTORY_PARENT_CONTAINER;
    source.slot_kind = AC_INVENTORY_SLOT_ITEM;
    source.ordinal = 2u;
    source.stack_size = 8u;
    source.valid_wield_locations = 0x01000000u;
    AcInventoryNode& destination = ext.inventory.nodes[1];
    destination.iid = 200u;
    destination.stack_size = 3u;
    if (AcInventoryOperationExpectedState(ext.inventory,
        AC_INVENTORY_ACTION_MOVE_EXACT, 100u, 200u, 4u, 8u, 3u, 9u)) return 16;
    source.ordinal = 4u;
    if (!AcInventoryOperationExpectedState(ext.inventory,
        AC_INVENTORY_ACTION_MOVE_EXACT, 100u, 200u, 4u, 8u, 3u, 9u)) return 17;

    source.wielded = 1u;
    source.current_wield_location = 0x01000000u;
    if (!AcInventoryOperationExpectedState(ext.inventory,
        AC_INVENTORY_ACTION_EQUIP_EXACT, 100u, 0u, 0x01000000u,
        8u, 0u, 9u)) return 18;
    if (AcInventoryOperationExpectedState(ext.inventory,
        AC_INVENTORY_ACTION_EQUIP_EXACT, 100u, 0u, 0x00200000u,
        8u, 0u, 9u)) return 19;

    source.wielded = 0u;
    source.stack_size = 3u;
    destination.stack_size = 8u;
    if (!AcInventoryOperationExpectedState(ext.inventory,
        AC_INVENTORY_ACTION_MERGE, 100u, 200u, 0u, 8u, 3u, 9u)) return 20;
    destination.stack_size = 3u;
    if (AcInventoryOperationExpectedState(ext.inventory,
        AC_INVENTORY_ACTION_MERGE, 100u, 200u, 0u, 8u, 3u, 9u)) return 21;

    source.stack_size = 4u;
    if (!AcInventoryOperationExpectedState(ext.inventory,
        AC_INVENTORY_ACTION_SPLIT, 100u, 200u, 4u, 8u, 0u, 9u)) return 22;
    ext.inventory.header.generation_lo = 9u;
    if (AcInventoryOperationExpectedState(ext.inventory,
        AC_INVENTORY_ACTION_SPLIT, 100u, 200u, 4u, 8u, 0u, 9u)) return 23;

    AcInventoryOperationResolution resolution = AcInventoryOperationResolve(
        false, false, true, false, false, false, 10000u, 10000u);
    if (resolution.state != AC_INVENTORY_OPERATION_INDETERMINATE ||
        resolution.error != AC_INVENTORY_ERROR_TIMEOUT ||
        resolution.flags != AC_INVENTORY_RESULT_RECONCILED) return 24;
    resolution = AcInventoryOperationResolve(
        false, false, true, true, false, false, 500u, 10000u);
    if (resolution.state != AC_INVENTORY_OPERATION_NONE) return 25;
    resolution = AcInventoryOperationResolve(
        false, true, true, true, false, false, 100u, 10000u);
    if (resolution.state != AC_INVENTORY_OPERATION_SUCCEEDED) return 26;
    resolution = AcInventoryOperationResolve(
        true, false, true, false, false, false, 100u, 10000u);
    if (resolution.state != AC_INVENTORY_OPERATION_SUCCEEDED) return 27;
    resolution = AcInventoryOperationResolve(
        false, false, false, false, false, true, 1u, 10000u);
    if (resolution.state != AC_INVENTORY_OPERATION_INDETERMINATE ||
        resolution.error != AC_INVENTORY_ERROR_STALE_EPOCH) return 28;
    resolution = AcInventoryOperationResolve(
        false, false, false, true, true, false, 1u, 10000u);
    if (resolution.state != AC_INVENTORY_OPERATION_FAILED ||
        resolution.error != AC_INVENTORY_ERROR_NATIVE_REJECTED) return 29;
    for (uint32_t action = AC_INVENTORY_ACTION_NONE;
         action <= AC_INVENTORY_ACTION_PLACE_HOOK_EXACT; ++action) {
        const bool expected =
            action == AC_INVENTORY_ACTION_USE;
        if (AcInventoryOperationTerminalizesOnDispatch(action) !=
            expected) return 30;
    }
    AcInventoryNativeFailureScan dispatchScan{};
    resolution = AcInventoryOperationResolveDispatch(
        AC_INVENTORY_ACTION_USE, dispatchScan);
    if (resolution.state != AC_INVENTORY_OPERATION_SUCCEEDED ||
        resolution.error != AC_INVENTORY_ERROR_NONE ||
        resolution.flags != AC_INVENTORY_RESULT_NONE) return 31;
    dispatchScan.matching = true;
    resolution = AcInventoryOperationResolveDispatch(
        AC_INVENTORY_ACTION_USE, dispatchScan);
    if (resolution.state != AC_INVENTORY_OPERATION_FAILED ||
        resolution.error != AC_INVENTORY_ERROR_NATIVE_REJECTED) return 32;
    dispatchScan.matching = false;
    dispatchScan.overflow = true;
    resolution = AcInventoryOperationResolveDispatch(
        AC_INVENTORY_ACTION_USE, dispatchScan);
    if (resolution.state != AC_INVENTORY_OPERATION_INDETERMINATE ||
        resolution.error != AC_INVENTORY_ERROR_RESULT_OVERRUN) return 33;
    dispatchScan.overflow = false;
    resolution = AcInventoryOperationResolveDispatch(
        AC_INVENTORY_ACTION_EQUIP_AUTOMATIC, dispatchScan);
    if (resolution.state != AC_INVENTORY_OPERATION_NONE) return 34;
    return 0;
}

static int CheckNativeFailuresAndTerminalDelivery(AcInventoryExtension& ext)
{
    // A bounded failure ring preserves an active source rejection even when a
    // later unrelated notice arrives before the next bridge tick.
    uint32_t failures[AC_INVENTORY_NATIVE_FAILURE_MAX]{};
    uint32_t failureReady[AC_INVENTORY_NATIVE_FAILURE_MAX]{};
    failures[(101u - 1u) % AC_INVENTORY_NATIVE_FAILURE_MAX] = 100u;
    failures[(102u - 1u) % AC_INVENTORY_NATIVE_FAILURE_MAX] = 999u;
    failureReady[(101u - 1u) % AC_INVENTORY_NATIVE_FAILURE_MAX] = 101u;
    failureReady[(102u - 1u) % AC_INVENTORY_NATIVE_FAILURE_MAX] = 102u;
    AcInventoryNativeFailureScan failureScan =
        AcInventoryOperationScanNativeFailures(
            failures, failureReady, 102u, 100u, 100u);
    if (!failureScan.matching || failureScan.foreign_count != 1u ||
        failureScan.overflow || failureScan.consumed_seq != 102u) return 31;
    failureScan = AcInventoryOperationScanNativeFailures(
        failures, failureReady, 120u, 100u, 100u);
    if (!failureScan.overflow || failureScan.consumed_seq != 120u) return 32;

    // If N+1 completes before N, the reader stops before the gap and consumes
    // both in order after N publishes its ready sequence.
    memset(failures, 0, sizeof(failures));
    memset(failureReady, 0, sizeof(failureReady));
    failures[0] = 100u;
    failures[1] = 999u;
    failureReady[1] = 2u;
    failureScan = AcInventoryOperationScanNativeFailures(
        failures, failureReady, 2u, 0u, 100u);
    if (failureScan.consumed_seq != 0u || failureScan.matching) return 40;
    failureReady[0] = 1u;
    failureScan = AcInventoryOperationScanNativeFailures(
        failures, failureReady, 2u, 0u, 100u);
    if (failureScan.consumed_seq != 2u || !failureScan.matching ||
        failureScan.foreign_count != 1u) return 41;

    // The cursor only moves forward (#1855). A refusal recorded before a request was accepted is never
    // read again, however many ticks find nothing new: an empty scan used to return 0, so the next tick
    // replayed the ring and an old refusal attributed to the vendor failed a sale the server completed.
    memset(failures, 0, sizeof(failures));
    memset(failureReady, 0, sizeof(failureReady));
    failures[0] = 900u;
    failureReady[0] = 1u;
    uint32_t failureCursor = 1u;
    for (uint32_t tick = 0; tick < 3u; ++tick) {
        failureScan = AcInventoryOperationScanNativeFailures(
            failures, failureReady, 1u, failureCursor, 900u);
        if (failureScan.matching || failureScan.foreign_count != 0u ||
            failureScan.overflow || failureScan.consumed_seq != 1u) return 150;
        failureCursor = failureScan.consumed_seq;
    }
    // A refusal after the cursor counts, once; one reserved but not yet published keeps the cursor.
    failures[1] = 900u;
    failureReady[1] = 2u;
    failureScan = AcInventoryOperationScanNativeFailures(
        failures, failureReady, 2u, failureCursor, 900u);
    if (!failureScan.matching || failureScan.consumed_seq != 2u) return 151;
    failureCursor = failureScan.consumed_seq;
    failureScan = AcInventoryOperationScanNativeFailures(
        failures, failureReady, 3u, failureCursor, 900u);
    if (failureScan.matching || failureScan.consumed_seq != 2u) return 152;

    // v105: the matching notice carries the server's InventoryServerSaveFailed code (0x586, an
    // equip of another race's armour); a foreign notice's code is not the operation's.
    memset(failures, 0, sizeof(failures));
    memset(failureReady, 0, sizeof(failureReady));
    uint32_t failureCodes[AC_INVENTORY_NATIVE_FAILURE_MAX]{};
    failures[0] = 777u;
    failureCodes[0] = 0x585u;
    failureReady[0] = 1u;
    failures[1] = 900u;
    failureCodes[1] = 0x586u;
    failureReady[1] = 2u;
    failureScan = AcInventoryOperationScanNativeFailures(
        failures, failureReady, 2u, 0u, 900u, failureCodes);
    if (!failureScan.matching || failureScan.matching_code != 0x586u ||
        failureScan.foreign_count != 1u) return 153;
    failureScan = AcInventoryOperationScanNativeFailures(
        failures, failureReady, 2u, 0u, 555u, failureCodes);
    if (failureScan.matching || failureScan.matching_code != 0u) return 154;

    // v105: a screen line before the baseline leaves the flag clear, one after it sets it, and one
    // while a question is still open is the game's own, not this operation's answer.
    if (AcInventoryOperationGameScreenTextFlag(false, 4u, 4u) != AC_INVENTORY_RESULT_NONE) return 155;
    if (AcInventoryOperationGameScreenTextFlag(false, 4u, 5u) !=
        AC_INVENTORY_RESULT_GAME_SCREEN_TEXT) return 156;
    if (AcInventoryOperationGameScreenTextFlag(true, 4u, 5u) != AC_INVENTORY_RESULT_NONE) return 157;

    // Terminal publication is immutable while mailbox finalization retries.
    AcInventoryTerminalDelivery delivery{};
    if (!AcInventoryOperationLatchTerminalDecision(delivery,
            AC_INVENTORY_OPERATION_FAILED, AC_INVENTORY_ERROR_NATIVE_REJECTED,
            AC_INVENTORY_RESULT_NONE)) return 33;
    if (AcInventoryOperationLatchTerminalDecision(delivery,
            AC_INVENTORY_OPERATION_SUCCEEDED, AC_INVENTORY_ERROR_NONE,
            AC_INVENTORY_RESULT_RECONCILED)) return 34;
    if (!AcInventoryOperationRecordTerminalPublication(
            delivery, 10u)) return 42;
    if (AcInventoryOperationRecordTerminalPublication(
            delivery, 11u)) return 43;
    if (delivery.state != AC_INVENTORY_OPERATION_FAILED ||
        delivery.error != AC_INVENTORY_ERROR_NATIVE_REJECTED) return 44;
    memset(&ext.mailbox, 0, sizeof(ext.mailbox));
    AcInventoryOperationFinalizeTerminalMailbox(ext.mailbox, 7u, delivery);
    if (ext.mailbox.terminal_request_seq != 7u ||
        ext.mailbox.terminal_result_seq != 10u ||
        ext.mailbox.terminal_state != AC_INVENTORY_OPERATION_FAILED ||
        ext.mailbox.dispatch_state != AC_INVENTORY_DISPATCH_TERMINAL) return 35;
    return 0;
}

static int CheckRequestValidationAndTake(AcInventoryExtension& ext)
{
    // Production validation rejects non-container/cyclic destinations and
    // incompatible stacks before native dispatch.
    memset(&ext, 0, sizeof(ext));
    ext.header.bridge_epoch = 3u;
    ext.inventory.header.player_epoch = 4u;
    ext.inventory.header.player_iid = 500u;
    ext.inventory.header.generation_lo = 5u;
    ext.inventory.header.flags = AC_INVENTORY_SNAPSHOT_VALID |
        AC_INVENTORY_SNAPSHOT_COMPLETE;
    ext.inventory.header.item_capacity = 10u;
    ext.inventory.header.node_count = 3u;
    AcInventoryNode& ownedSource = ext.inventory.nodes[0];
    ownedSource.iid = 100u;
    ownedSource.wcid = 77u;
    ownedSource.parent_iid = 500u;
    ownedSource.slot_kind = AC_INVENTORY_SLOT_ITEM;
    ownedSource.max_stack_size = 100u;
    ownedSource.stack_size = 10u;
    AcInventoryNode& ownedBag = ext.inventory.nodes[1];
    ownedBag.iid = 200u;
    ownedBag.parent_iid = 500u;
    ownedBag.slot_kind = AC_INVENTORY_SLOT_CONTAINER;
    ownedBag.item_capacity = 8u;
    AcInventoryNode& ownedTarget = ext.inventory.nodes[2];
    ownedTarget.iid = 300u;
    ownedTarget.wcid = 77u;
    ownedTarget.parent_iid = 200u;
    ownedTarget.slot_kind = AC_INVENTORY_SLOT_ITEM;
    ownedTarget.max_stack_size = 100u;
    ownedTarget.stack_size = 20u;
    AcInventoryOperationMailbox request{};
    request.schema = AC_INVENTORY_MAILBOX_SCHEMA;
    request.request_id_lo = 1u;
    request.bridge_epoch = 3u;
    request.player_epoch = 4u;
    request.expected_inventory_generation_lo = 5u;
    request.source_iid = 100u;
    request.action = AC_INVENTORY_ACTION_MOVE_EXACT;
    request.destination_iid = 300u;
    if (AcInventoryOperationValidateRequest(ext, request) !=
        AC_INVENTORY_ERROR_DESTINATION_NOT_FOUND) return 36;
    request.destination_iid = 200u;
    request.ordinal_or_wield_location = 2u;
    if (AcInventoryOperationValidateRequest(ext, request) !=
        AC_INVENTORY_ERROR_NONE) return 37;
    // A client-authored container-slot object may have zero capacities (for
    // example Foci of Artifice), but it still cannot enter an item slot.
    ownedSource.slot_kind = AC_INVENTORY_SLOT_CONTAINER;
    if (AcInventoryOperationValidateRequest(ext, request) !=
        AC_INVENTORY_ERROR_INVALID_REQUEST) return 45;
    ownedSource.slot_kind = AC_INVENTORY_SLOT_ITEM;
    request.action = AC_INVENTORY_ACTION_MERGE;
    request.destination_iid = 0u;
    request.target_iid = 300u;
    request.quantity = 5u;
    if (AcInventoryOperationValidateRequest(ext, request) !=
        AC_INVENTORY_ERROR_NONE) return 38;
    ownedTarget.wcid = 88u;
    if (AcInventoryOperationValidateRequest(ext, request) !=
        AC_INVENTORY_ERROR_INVALID_QUANTITY) return 39;
    ownedTarget.wcid = 77u;

    // Give and Drop require an explicit quantity and exact destructive-transfer
    // shape. Give carries an explicit non-self world target; Drop carries no target.
    request = AcInventoryOperationMailbox{};
    request.schema = AC_INVENTORY_MAILBOX_SCHEMA;
    request.request_id_lo = 20u;
    request.bridge_epoch = 3u;
    request.player_epoch = 4u;
    request.expected_inventory_generation_lo = 5u;
    request.source_iid = 100u;
    request.action = AC_INVENTORY_ACTION_GIVE;
    request.target_iid = 700u;
    request.quantity = 4u;
    if (AcInventoryOperationValidateRequest(ext, request) !=
        AC_INVENTORY_ERROR_NONE) return 89;
    request.target_iid = 500u;
    if (AcInventoryOperationValidateRequest(ext, request) !=
        AC_INVENTORY_ERROR_INVALID_REQUEST) return 90;
    request.target_iid = 700u;
    request.quantity = 11u;
    if (AcInventoryOperationValidateRequest(ext, request) !=
        AC_INVENTORY_ERROR_INVALID_QUANTITY) return 91;
    request.quantity = 4u;
    request.destination_iid = 200u;
    if (AcInventoryOperationValidateRequest(ext, request) !=
        AC_INVENTORY_ERROR_INVALID_REQUEST) return 92;
    request.destination_iid = 0u;
    request.action = AC_INVENTORY_ACTION_DROP;
    request.target_iid = 700u;
    if (AcInventoryOperationValidateRequest(ext, request) !=
        AC_INVENTORY_ERROR_INVALID_REQUEST) return 93;
    request.target_iid = 0u;
    if (AcInventoryOperationValidateRequest(ext, request) !=
        AC_INVENTORY_ERROR_NONE) return 94;

    // Use-with-target names an owned source and any other target, the player
    // included (a healing kit on yourself; the client's compatibility predicate
    // owns self-target legality). It carries no destination, slot or quantity.
    request = AcInventoryOperationMailbox{};
    request.schema = AC_INVENTORY_MAILBOX_SCHEMA;
    request.request_id_lo = 21u;
    request.bridge_epoch = 3u;
    request.player_epoch = 4u;
    request.expected_inventory_generation_lo = 5u;
    request.action = AC_INVENTORY_ACTION_USE_SOURCE_ON_TARGET;
    request.source_iid = 100u;
    request.target_iid = 300u;
    if (AcInventoryOperationValidateRequest(ext, request) !=
        AC_INVENTORY_ERROR_NONE) return 174;
    request.target_iid = 700u;
    if (AcInventoryOperationValidateRequest(ext, request) !=
        AC_INVENTORY_ERROR_NONE) return 175;
    request.target_iid = 500u;
    if (AcInventoryOperationValidateRequest(ext, request) !=
        AC_INVENTORY_ERROR_NONE) return 176;
    request.target_iid = 100u;
    if (AcInventoryOperationValidateRequest(ext, request) !=
        AC_INVENTORY_ERROR_INVALID_REQUEST) return 177;
    request.target_iid = 0u;
    if (AcInventoryOperationValidateRequest(ext, request) !=
        AC_INVENTORY_ERROR_INVALID_REQUEST) return 178;
    request.target_iid = 500u;
    request.destination_iid = 200u;
    if (AcInventoryOperationValidateRequest(ext, request) !=
        AC_INVENTORY_ERROR_INVALID_REQUEST) return 179;
    request.destination_iid = 0u;
    request.quantity = 1u;
    if (AcInventoryOperationValidateRequest(ext, request) !=
        AC_INVENTORY_ERROR_INVALID_REQUEST) return 180;
    request.quantity = 0u;
    request.ordinal_or_wield_location = 1u;
    if (AcInventoryOperationValidateRequest(ext, request) !=
        AC_INVENTORY_ERROR_INVALID_REQUEST) return 181;
    request.ordinal_or_wield_location = 0u;
    request.source_iid = 999u;
    if (AcInventoryOperationValidateRequest(ext, request) !=
        AC_INVENTORY_ERROR_SOURCE_NOT_FOUND) return 182;

    // Transfer reconciliation is exact: an unrelated generation advance is
    // insufficient, while partial and full removals have distinct postconditions.
    if (AcInventoryOperationExpectedTransferState(
            ext.inventory, 100u, 4u, 10u, 5u)) return 95;
    ext.inventory.header.generation_lo = 6u;
    if (AcInventoryOperationExpectedTransferState(
            ext.inventory, 100u, 4u, 10u, 5u)) return 96;
    ownedSource.stack_size = 6u;
    if (!AcInventoryOperationExpectedTransferState(
            ext.inventory, 100u, 4u, 10u, 5u)) return 97;
    if (AcInventoryOperationExpectedTransferState(
            ext.inventory, 100u, 10u, 10u, 5u)) return 98;
    ownedSource.iid = 0u;
    if (!AcInventoryOperationExpectedTransferState(
            ext.inventory, 100u, 10u, 10u, 5u)) return 99;
    ownedSource.iid = 100u;
    ownedSource.stack_size = 10u;
    ext.inventory.header.generation_lo = 5u;

    // Closing the external tray is serialized through the same mailbox but is
    // authorized by the active external root, not by player-inventory nodes.
    request = AcInventoryOperationMailbox{};
    request.schema = AC_INVENTORY_MAILBOX_SCHEMA;
    request.request_id_lo = 2u;
    request.bridge_epoch = 3u;
    request.player_epoch = 4u;
    request.expected_inventory_generation_lo = 5u;
    request.action = AC_INVENTORY_ACTION_CLOSE_EXTERNAL;
    request.source_iid = 900u;
    request.expected_external_generation_lo = 11u;
    ext.external.header.schema = AC_EXTERNAL_SNAPSHOT_SCHEMA;
    ext.external.header.byte_size = sizeof(AcExternalContainerSnapshot);
    ext.external.header.player_epoch = 4u;
    ext.external.header.generation_lo = 11u;
    ext.external.header.root_iid = 900u;
    ext.external.header.flags = AC_INVENTORY_SNAPSHOT_VALID |
        AC_INVENTORY_SNAPSHOT_COMPLETE;
    ext.external.header.external_flags = AC_EXTERNAL_CONTAINER_ACTIVE;
    if (AcInventoryOperationValidateRequest(ext, request) !=
        AC_INVENTORY_ERROR_NONE) return 46;
    ext.external.header.root_iid = 901u;
    if (AcInventoryOperationValidateRequest(ext, request) !=
        AC_INVENTORY_ERROR_INVALID_REQUEST) return 47;
    ext.external.header.root_iid = 900u;
    ext.external.header.external_flags = AC_EXTERNAL_CONTAINER_NONE;
    if (AcInventoryOperationValidateRequest(ext, request) !=
        AC_INVENTORY_ERROR_INVALID_REQUEST) return 48;
    ext.external.header.external_flags = AC_EXTERNAL_CONTAINER_ACTIVE;
    request.target_iid = 1u;
    if (AcInventoryOperationValidateRequest(ext, request) !=
        AC_INVENTORY_ERROR_INVALID_REQUEST) return 49;
    request.target_iid = 0u;
    request.expected_external_generation_lo = 10u;
    if (AcInventoryOperationValidateRequest(ext, request) !=
        AC_INVENTORY_ERROR_STALE_GENERATION) return 50;

    // Take binds the source to a complete active external graph, the current
    // root, and the exact external generation. Preferred Take carries no
    // destination; exact Take uses the owned item/container ordinal namespace.
    request = AcInventoryOperationMailbox{};
    request.schema = AC_INVENTORY_MAILBOX_SCHEMA;
    request.request_id_lo = 3u;
    request.bridge_epoch = 3u;
    request.player_epoch = 4u;
    request.expected_inventory_generation_lo = 5u;
    request.expected_external_generation_lo = 11u;
    request.action = AC_INVENTORY_ACTION_TAKE_PREFERRED;
    request.source_iid = 901u;
    request.target_iid = 900u;
    ext.external.header.root_iid = 900u;
    ext.external.header.node_count = 1u;
    AcInventoryNode& externalSource = ext.external.nodes[0];
    externalSource.iid = 901u;
    externalSource.wcid = 77u;
    externalSource.parent_iid = 900u;
    externalSource.parent_kind = AC_INVENTORY_PARENT_EXTERNAL;
    externalSource.slot_kind = AC_INVENTORY_SLOT_ITEM;
    externalSource.stack_size = 5u;
    externalSource.max_stack_size = 100u;
    if (AcInventoryOperationValidateRequest(ext, request) !=
        AC_INVENTORY_ERROR_NONE) return 51;
    request.target_iid = 899u;
    if (AcInventoryOperationValidateRequest(ext, request) !=
        AC_INVENTORY_ERROR_INVALID_REQUEST) return 52;
    request.target_iid = 900u;
    request.destination_iid = 200u;
    if (AcInventoryOperationValidateRequest(ext, request) !=
        AC_INVENTORY_ERROR_INVALID_REQUEST) return 53;
    request.action = AC_INVENTORY_ACTION_TAKE_EXACT;
    request.ordinal_or_wield_location = 3u;
    if (AcInventoryOperationValidateRequest(ext, request) !=
        AC_INVENTORY_ERROR_NONE) return 54;

    // Exact item placement chooses a hole, not the child count. Slot zero is
    // occupied and slot two is occupied, so only slot one is valid here.
    ownedTarget.ordinal = 0u;
    ext.inventory.header.node_count = 4u;
    AcInventoryNode& ownedHoleAfter = ext.inventory.nodes[3];
    ownedHoleAfter.iid = 400u;
    ownedHoleAfter.parent_iid = 200u;
    ownedHoleAfter.slot_kind = AC_INVENTORY_SLOT_ITEM;
    ownedHoleAfter.ordinal = 2u;
    request.ordinal_or_wield_location = 1u;
    if (AcInventoryOperationValidateRequest(ext, request) !=
        AC_INVENTORY_ERROR_NONE) return 67;
    request.ordinal_or_wield_location = 0u;
    if (AcInventoryOperationValidateRequest(ext, request) !=
        AC_INVENTORY_ERROR_DESTINATION_NOT_FOUND) return 68;
    request.ordinal_or_wield_location = 2u;
    if (AcInventoryOperationValidateRequest(ext, request) !=
        AC_INVENTORY_ERROR_DESTINATION_NOT_FOUND) return 69;
    ext.inventory.header.node_count = 3u;
    request.ordinal_or_wield_location = 8u;
    if (AcInventoryOperationValidateRequest(ext, request) !=
        AC_INVENTORY_ERROR_DESTINATION_NOT_FOUND) return 55;
    request.ordinal_or_wield_location = 3u;
    ext.external.header.node_count = 0u;
    if (AcInventoryOperationValidateRequest(ext, request) !=
        AC_INVENTORY_ERROR_SOURCE_NOT_FOUND) return 56;

    // A bag consumes the distinct container ordinal namespace, including the
    // player's or housing storage's extra container slot.
    ext.external.header.node_count = 1u;
    externalSource.slot_kind = AC_INVENTORY_SLOT_CONTAINER;
    request.destination_iid = 500u;
    ext.inventory.header.container_capacity = 3u;
    ext.inventory.header.node_count = 4u;
    ownedBag.ordinal = 0u;
    AcInventoryNode& ownedContainerHoleAfter = ext.inventory.nodes[3];
    ownedContainerHoleAfter.iid = 401u;
    ownedContainerHoleAfter.parent_iid = 500u;
    ownedContainerHoleAfter.ordinal = 2u;
    ownedContainerHoleAfter.item_capacity = 1u;
    ownedContainerHoleAfter.slot_kind = AC_INVENTORY_SLOT_CONTAINER;
    request.ordinal_or_wield_location = 1u;
    if (AcInventoryOperationValidateRequest(ext, request) !=
        AC_INVENTORY_ERROR_NONE) return 57;
    request.ordinal_or_wield_location = 0u;
    if (AcInventoryOperationValidateRequest(ext, request) !=
        AC_INVENTORY_ERROR_DESTINATION_NOT_FOUND) return 70;
    request.ordinal_or_wield_location = 2u;
    if (AcInventoryOperationValidateRequest(ext, request) !=
        AC_INVENTORY_ERROR_DESTINATION_NOT_FOUND) return 58;
    ext.inventory.header.node_count = 3u;
    ext.inventory.header.container_capacity = 1u;

    // Reconciliation waits for both independently published snapshots. The
    // external source must disappear from the same session and the owned
    // graph must show the exact destination (or preferred auto-merge delta).
    externalSource.slot_kind = AC_INVENTORY_SLOT_ITEM;
    ext.external.header.node_count = 1u;
    ext.external.header.session_generation = 7u;
    ext.external.header.generation_lo = 11u;
    ext.inventory.header.generation_lo = 5u;
    if (AcInventoryOperationExpectedTakeState(ext.inventory, ext.external,
            AC_INVENTORY_ACTION_TAKE_EXACT, 901u, 200u, 3u, 77u, 100u, 5u,
            20u, 5u, 11u, 7u, 900u)) return 59;
    ext.external.header.node_count = 0u;
    ext.external.header.generation_lo = 12u;
    if (AcInventoryOperationExpectedTakeState(ext.inventory, ext.external,
            AC_INVENTORY_ACTION_TAKE_EXACT, 901u, 200u, 3u, 77u, 100u, 5u,
            20u, 5u, 11u, 7u, 900u)) return 60;
    ext.inventory.header.generation_lo = 6u;
    ext.inventory.header.node_count = 4u;
    AcInventoryNode& taken = ext.inventory.nodes[3];
    taken.iid = 901u;
    taken.wcid = 77u;
    taken.parent_iid = 200u;
    taken.parent_kind = AC_INVENTORY_PARENT_CONTAINER;
    taken.slot_kind = AC_INVENTORY_SLOT_ITEM;
    taken.ordinal = 3u;
    if (!AcInventoryOperationExpectedTakeState(ext.inventory, ext.external,
            AC_INVENTORY_ACTION_TAKE_EXACT, 901u, 200u, 3u, 77u, 100u, 5u,
            20u, 5u, 11u, 7u, 900u)) return 61;
    taken.ordinal = 2u;
    if (AcInventoryOperationExpectedTakeState(ext.inventory, ext.external,
            AC_INVENTORY_ACTION_TAKE_EXACT, 901u, 200u, 3u, 77u, 100u, 5u,
            20u, 5u, 11u, 7u, 900u)) return 62;
    if (!AcInventoryOperationExpectedTakeState(ext.inventory, ext.external,
            AC_INVENTORY_ACTION_TAKE_PREFERRED, 901u, 0u, 0u, 77u, 100u, 5u,
            20u, 5u, 11u, 7u, 900u)) return 63;
    taken.iid = 0u;
    ownedTarget.wcid = 77u;
    ownedSource.stack_size = 15u;
    ownedTarget.stack_size = 10u;
    if (!AcInventoryOperationExpectedTakeState(ext.inventory, ext.external,
            AC_INVENTORY_ACTION_TAKE_PREFERRED, 901u, 0u, 0u, 77u, 100u, 5u,
            20u, 5u, 11u, 7u, 900u)) return 64;
    ownedTarget.stack_size = 9u;
    if (AcInventoryOperationExpectedTakeState(ext.inventory, ext.external,
            AC_INVENTORY_ACTION_TAKE_PREFERRED, 901u, 0u, 0u, 77u, 100u, 5u,
            20u, 5u, 11u, 7u, 900u)) return 65;
    ownedTarget.stack_size = 10u;
    ext.external.header.session_generation = 8u;
    if (AcInventoryOperationExpectedTakeState(ext.inventory, ext.external,
            AC_INVENTORY_ACTION_TAKE_PREFERRED, 901u, 0u, 0u, 77u, 100u, 5u,
            20u, 5u, 11u, 7u, 900u)) return 66;
    return 0;
}

static int CheckHousingStoreAndHookPlacement(AcInventoryExtension& ext)
{
    // Housing Store binds an owned source to the exact active Storage root,
    // generation and ordinal. A hook cannot opt in, and item/container slots
    // remain independent just as they are for Take.
    memset(&ext, 0, sizeof(ext));
    ext.header.bridge_epoch = 3u;
    ext.inventory.header.schema = AC_INVENTORY_SNAPSHOT_SCHEMA;
    ext.inventory.header.byte_size = sizeof(AcInventorySnapshot);
    ext.inventory.header.player_epoch = 4u;
    ext.inventory.header.player_iid = 500u;
    ext.inventory.header.generation_lo = 5u;
    ext.inventory.header.flags = AC_INVENTORY_SNAPSHOT_VALID |
        AC_INVENTORY_SNAPSHOT_COMPLETE;
    ext.inventory.header.node_count = 1u;
    AcInventoryNode& storeSource = ext.inventory.nodes[0];
    storeSource.iid = 100u;
    storeSource.parent_iid = 500u;
    storeSource.parent_kind = AC_INVENTORY_PARENT_PLAYER;
    storeSource.slot_kind = AC_INVENTORY_SLOT_ITEM;
    ext.external.header.schema = AC_EXTERNAL_SNAPSHOT_SCHEMA;
    ext.external.header.byte_size = sizeof(AcExternalContainerSnapshot);
    ext.external.header.player_epoch = 4u;
    ext.external.header.generation_lo = 11u;
    ext.external.header.flags = AC_INVENTORY_SNAPSHOT_VALID |
        AC_INVENTORY_SNAPSHOT_COMPLETE;
    ext.external.header.external_flags = AC_EXTERNAL_CONTAINER_ACTIVE |
        AC_EXTERNAL_CONTAINER_HOUSE_STORAGE;
    ext.external.header.root_iid = 900u;
    ext.external.header.session_generation = 7u;
    ext.external.header.item_capacity = 2u;
    ext.external.header.container_capacity = 1u;
    AcInventoryOperationMailbox request{};
    request.schema = AC_INVENTORY_MAILBOX_SCHEMA;
    request.request_id_lo = 4u;
    request.bridge_epoch = 3u;
    request.player_epoch = 4u;
    request.expected_inventory_generation_lo = 5u;
    request.expected_external_generation_lo = 11u;
    request.action = AC_INVENTORY_ACTION_STORE_EXACT;
    request.source_iid = 100u;
    request.target_iid = 900u;
    request.destination_iid = 900u;
    request.ordinal_or_wield_location = 1u;
    if (AcInventoryOperationValidateRequest(ext, request) !=
        AC_INVENTORY_ERROR_NONE) return 102;
    storeSource.wielded = 1u;
    if (AcInventoryOperationValidateRequest(ext, request) !=
        AC_INVENTORY_ERROR_DESTINATION_NOT_FOUND) return 110;
    storeSource.wielded = 0u;
    request.quantity = 1u;
    if (AcInventoryOperationValidateRequest(ext, request) !=
        AC_INVENTORY_ERROR_INVALID_REQUEST) return 111;
    request.quantity = 0u;
    // Any open container takes a store (a chest or a corpse, as retail allows); a housing
    // hook does not (it takes PLACE_HOOK_EXACT).
    ext.external.header.external_flags = AC_EXTERNAL_CONTAINER_ACTIVE;
    if (AcInventoryOperationValidateRequest(ext, request) !=
        AC_INVENTORY_ERROR_NONE) return 103;
    ext.external.header.external_flags = AC_EXTERNAL_CONTAINER_ACTIVE |
        AC_EXTERNAL_CONTAINER_HOUSE_HOOK;
    if (AcInventoryOperationValidateRequest(ext, request) !=
        AC_INVENTORY_ERROR_INVALID_REQUEST) return 121;
    ext.external.header.external_flags = AC_EXTERNAL_CONTAINER_ACTIVE |
        AC_EXTERNAL_CONTAINER_HOUSE_STORAGE;
    ext.external.header.node_count = 1u;
    AcInventoryNode& storedSlot = ext.external.nodes[0];
    storedSlot.iid = 901u;
    storedSlot.parent_iid = 900u;
    storedSlot.slot_kind = AC_INVENTORY_SLOT_ITEM;
    storedSlot.ordinal = 1u;
    if (AcInventoryOperationValidateRequest(ext, request) !=
        AC_INVENTORY_ERROR_DESTINATION_NOT_FOUND) return 104;
    storeSource.slot_kind = AC_INVENTORY_SLOT_CONTAINER;
    request.ordinal_or_wield_location = 0u;
    if (AcInventoryOperationValidateRequest(ext, request) !=
        AC_INVENTORY_ERROR_NONE) return 105;
    storedSlot.slot_kind = AC_INVENTORY_SLOT_CONTAINER;
    storedSlot.ordinal = 0u;
    if (AcInventoryOperationValidateRequest(ext, request) !=
        AC_INVENTORY_ERROR_DESTINATION_NOT_FOUND) return 106;

    // A pack directly inside the root (retail's container list) takes items into its own
    // item slots (#1800); a pack never goes into a pack, and only the root's own packs count.
    ext.external.header.node_count = 3u;
    AcInventoryNode& rootPack = ext.external.nodes[1];
    rootPack = AcInventoryNode{};
    rootPack.iid = 950u;
    rootPack.parent_iid = 900u;
    rootPack.parent_kind = AC_INVENTORY_PARENT_EXTERNAL;
    rootPack.slot_kind = AC_INVENTORY_SLOT_CONTAINER;
    rootPack.item_capacity = 2u;
    AcInventoryNode& packItem = ext.external.nodes[2];
    packItem = AcInventoryNode{};
    packItem.iid = 951u;
    packItem.parent_iid = 950u;
    packItem.parent_kind = AC_INVENTORY_PARENT_CONTAINER;
    packItem.slot_kind = AC_INVENTORY_SLOT_ITEM;
    packItem.ordinal = 0u;
    packItem.depth = 1u;
    storeSource.slot_kind = AC_INVENTORY_SLOT_ITEM;
    request.destination_iid = 950u;
    request.ordinal_or_wield_location = 1u;
    if (AcInventoryOperationValidateRequest(ext, request) !=
        AC_INVENTORY_ERROR_NONE) return 190;
    request.ordinal_or_wield_location = 0u;
    if (AcInventoryOperationValidateRequest(ext, request) !=
        AC_INVENTORY_ERROR_DESTINATION_NOT_FOUND) return 191;
    request.ordinal_or_wield_location = 2u;
    if (AcInventoryOperationValidateRequest(ext, request) !=
        AC_INVENTORY_ERROR_DESTINATION_NOT_FOUND) return 192;
    request.ordinal_or_wield_location = 1u;
    storeSource.slot_kind = AC_INVENTORY_SLOT_CONTAINER;
    if (AcInventoryOperationValidateRequest(ext, request) !=
        AC_INVENTORY_ERROR_DESTINATION_NOT_FOUND) return 193;
    storeSource.slot_kind = AC_INVENTORY_SLOT_ITEM;
    request.destination_iid = 951u;
    request.ordinal_or_wield_location = 0u;
    if (AcInventoryOperationValidateRequest(ext, request) !=
        AC_INVENTORY_ERROR_DESTINATION_NOT_FOUND) return 194;
    packItem.slot_kind = AC_INVENTORY_SLOT_CONTAINER;
    packItem.item_capacity = 4u;
    if (AcInventoryOperationValidateRequest(ext, request) !=
        AC_INVENTORY_ERROR_DESTINATION_NOT_FOUND) return 195;
    request.destination_iid = 950u;
    request.ordinal_or_wield_location = 1u;
    request.target_iid = 950u;
    if (AcInventoryOperationValidateRequest(ext, request) !=
        AC_INVENTORY_ERROR_INVALID_REQUEST) return 196;
    request.target_iid = 900u;
    ext.external.header.external_flags = AC_EXTERNAL_CONTAINER_ACTIVE |
        AC_EXTERNAL_CONTAINER_HOUSE_HOOK;
    if (AcInventoryOperationValidateRequest(ext, request) !=
        AC_INVENTORY_ERROR_INVALID_REQUEST) return 197;
    ext.external.header.external_flags = AC_EXTERNAL_CONTAINER_ACTIVE |
        AC_EXTERNAL_CONTAINER_HOUSE_STORAGE;
    ext.external.header.node_count = 1u;
    request.destination_iid = 900u;

    // Reconciliation requires both snapshots to advance and the exact iid to
    // arrive at the bound root/ordinal in the same external session.
    storeSource.slot_kind = AC_INVENTORY_SLOT_ITEM;
    if (AcInventoryOperationExpectedStoreState(ext.inventory, ext.external,
            100u, 900u, 1u, 5u, 11u, 7u, 900u)) return 107;
    ext.inventory.header.generation_lo = 6u;
    ext.inventory.header.node_count = 0u;
    ext.external.header.generation_lo = 12u;
    storedSlot.iid = 100u;
    storedSlot.slot_kind = AC_INVENTORY_SLOT_ITEM;
    storedSlot.parent_iid = 900u;
    storedSlot.ordinal = 1u;
    if (!AcInventoryOperationExpectedStoreState(ext.inventory, ext.external,
            100u, 900u, 1u, 5u, 11u, 7u, 900u)) return 108;
    ext.external.header.session_generation = 8u;
    if (AcInventoryOperationExpectedStoreState(ext.inventory, ext.external,
            100u, 900u, 1u, 5u, 11u, 7u, 900u)) return 109;
    // A store into one of the root's packs reconciles when the iid lands under that pack.
    ext.external.header.session_generation = 7u;
    ext.external.header.node_count = 2u;
    storedSlot.parent_iid = 950u;
    storedSlot.parent_kind = AC_INVENTORY_PARENT_CONTAINER;
    storedSlot.depth = 1u;
    if (!AcInventoryOperationExpectedStoreState(ext.inventory, ext.external,
            100u, 950u, 1u, 5u, 11u, 7u, 900u)) return 198;
    if (AcInventoryOperationExpectedStoreState(ext.inventory, ext.external,
            100u, 900u, 1u, 5u, 11u, 7u, 900u)) return 199;
    ext.external.header.node_count = 1u;
    storedSlot.parent_iid = 900u;
    storedSlot.parent_kind = 0u;
    storedSlot.depth = 0u;
    ext.external.header.session_generation = 8u;

    // Hook placement is a separate exact deposit: the root must be a proved
    // housing hook, only ordinary items are admitted, and the single item
    // namespace must be free. Native compatibility is checked at dispatch.
    ext.external.header.session_generation = 7u;
    ext.external.header.external_flags = AC_EXTERNAL_CONTAINER_ACTIVE |
        AC_EXTERNAL_CONTAINER_HOUSE_HOOK;
    ext.external.header.item_capacity = 1u;
    ext.external.header.container_capacity = 0u;
    ext.external.header.node_count = 0u;
    ext.external.header.generation_lo = 11u;
    ext.inventory.header.generation_lo = 5u;
    ext.inventory.header.node_count = 1u;
    storeSource.slot_kind = AC_INVENTORY_SLOT_ITEM;
    request.action = AC_INVENTORY_ACTION_PLACE_HOOK_EXACT;
    request.ordinal_or_wield_location = 0u;
    if (AcInventoryOperationValidateRequest(ext, request) !=
        AC_INVENTORY_ERROR_NONE) return 112;
    ext.external.header.external_flags = AC_EXTERNAL_CONTAINER_ACTIVE;
    if (AcInventoryOperationValidateRequest(ext, request) !=
        AC_INVENTORY_ERROR_INVALID_REQUEST) return 113;
    ext.external.header.external_flags |= AC_EXTERNAL_CONTAINER_HOUSE_HOOK;
    storeSource.slot_kind = AC_INVENTORY_SLOT_CONTAINER;
    if (AcInventoryOperationValidateRequest(ext, request) !=
        AC_INVENTORY_ERROR_DESTINATION_NOT_FOUND) return 114;
    storeSource.slot_kind = AC_INVENTORY_SLOT_ITEM;
    storeSource.wielded = 1u;
    if (AcInventoryOperationValidateRequest(ext, request) !=
        AC_INVENTORY_ERROR_DESTINATION_NOT_FOUND) return 115;
    storeSource.wielded = 0u;
    ext.external.header.node_count = 1u;
    storedSlot.slot_kind = AC_INVENTORY_SLOT_ITEM;
    storedSlot.parent_iid = 900u;
    storedSlot.ordinal = 0u;
    if (AcInventoryOperationValidateRequest(ext, request) !=
        AC_INVENTORY_ERROR_DESTINATION_NOT_FOUND) return 116;
    ext.external.header.node_count = 0u;
    request.ordinal_or_wield_location = 1u;
    if (AcInventoryOperationValidateRequest(ext, request) !=
        AC_INVENTORY_ERROR_DESTINATION_NOT_FOUND) return 117;

    request.ordinal_or_wield_location = 0u;
    if (const int failed = CheckHookPlacementCompletion(ext)) return failed;
    return 0;
}

static int CheckVendorCommitAndClose(AcInventoryExtension& ext)
{
    // P5b commits bind every line to one complete active vendor session, exact
    // prices, current ownership/supply, exact total, and available currency.
    memset(&ext, 0, sizeof(ext));
    ext.header.bridge_epoch = 3u;
    ext.inventory.header.player_epoch = 4u;
    ext.inventory.header.generation_lo = 5u;
    ext.inventory.header.flags = AC_INVENTORY_SNAPSHOT_VALID |
        AC_INVENTORY_SNAPSHOT_COMPLETE;
    ext.inventory.header.node_count = 1u;
    AcInventoryNode& sellOwned = ext.inventory.nodes[0];
    sellOwned.iid = 2000u;
    sellOwned.wcid = 22u;
    sellOwned.slot_kind = AC_INVENTORY_SLOT_ITEM;
    sellOwned.stack_size = 5u;
    ext.vendor.header.schema = AC_VENDOR_SNAPSHOT_SCHEMA;
    ext.vendor.header.byte_size = sizeof(AcVendorSnapshot);
    ext.vendor.header.player_epoch = 4u;
    ext.vendor.header.generation_lo = 7u;
    ext.vendor.header.flags = AC_VENDOR_SNAPSHOT_VALID |
        AC_VENDOR_SNAPSHOT_COMPLETE | AC_VENDOR_SNAPSHOT_ACTIVE;
    ext.vendor.header.vendor_iid = 900u;
    ext.vendor.header.currency_wcid = 273u;
    ext.vendor.header.session_generation = 2u;
    ext.vendor.header.response_generation = 4u;
    ext.vendor.header.available_currency = 1000u;
    ext.vendor.header.item_count = 2u;
    AcVendorItem& buyLine = ext.vendor.items[0];
    buyLine.iid = 1000u;
    buyLine.wcid = 11u;
    buyLine.flags = AC_VENDOR_ITEM_STOCK | AC_VENDOR_ITEM_UNLIMITED;
    buyLine.quantity = UINT32_MAX;
    buyLine.maximum_quantity = UINT32_MAX;
    buyLine.unit_price = 100u;
    buyLine.unit_value = 100u;
    ext.vendor.header.sell_price_multiplier = 1.0f;
    buyLine.currency_wcid = 273u;
    AcVendorItem& sellLine = ext.vendor.items[1];
    sellLine.iid = 2000u;
    sellLine.wcid = 22u;
    sellLine.flags = AC_VENDOR_ITEM_PLAYER_SELL_CANDIDATE |
        AC_VENDOR_ITEM_ACCEPTED;
    sellLine.quantity = 5u;
    sellLine.maximum_quantity = 5u;
    sellLine.unit_price = 20u;
    sellLine.currency_wcid = 273u;
    AcInventoryOperationMailbox request{};
    request.schema = AC_INVENTORY_MAILBOX_SCHEMA;
    request.request_id_lo = 4u;
    request.bridge_epoch = 3u;
    request.player_epoch = 4u;
    request.expected_inventory_generation_lo = 5u;
    request.expected_vendor_generation_lo = 7u;
    request.action = AC_INVENTORY_ACTION_VENDOR_COMMIT;
    request.flags = AC_INVENTORY_REQUEST_VENDOR_BUY;
    request.source_iid = 900u;
    request.vendor_session_generation = 2u;
    request.vendor_currency_wcid = 273u;
    request.vendor_total = 200u;
    request.vendor_line_count = 1u;
    request.vendor_lines[0] = {1000u, 11u, 2u, 100u};
    if (AcInventoryOperationValidateRequest(ext, request) !=
        AC_INVENTORY_ERROR_NONE) return 71;
    request.vendor_lines[0].unit_price = 101u;
    request.vendor_total = 202u;
    if (AcInventoryOperationValidateRequest(ext, request) !=
        AC_INVENTORY_ERROR_STALE_GENERATION) return 72;
    request.vendor_lines[0] = {1000u, 11u, 11u, 100u};
    request.vendor_total = 1100u;
    if (AcInventoryOperationValidateRequest(ext, request) !=
        AC_INVENTORY_ERROR_INVALID_QUANTITY) return 73;
    request.vendor_lines[0] = {1000u, 11u, 1u, 100u};
    request.vendor_lines[1] = request.vendor_lines[0];
    request.vendor_line_count = 2u;
    request.vendor_total = 200u;
    if (AcInventoryOperationValidateRequest(ext, request) !=
        AC_INVENTORY_ERROR_INVALID_REQUEST) return 74;
    if (AcInventoryOperationVendorCurrencyDelta(ext, request) != 200u) return 153;
    // Five darts cost 13, not 15, including the bridge affordability check.
    request.vendor_line_count = 1u;
    request.vendor_lines[0] = {1000u, 11u, 5u, 3u};
    request.vendor_total = 13u;
    buyLine.unit_price = 3u;
    buyLine.unit_value = 2u;
    ext.vendor.header.sell_price_multiplier = 1.25f;
    ext.vendor.header.available_currency = 13u;
    if (AcInventoryOperationValidateRequest(ext, request) != AC_INVENTORY_ERROR_NONE) return 164;
    ext.vendor.header.available_currency = 12u;
    if (AcInventoryOperationValidateRequest(ext, request) !=
            AC_INVENTORY_ERROR_INVALID_QUANTITY) return 165;
    ext.vendor.header.available_currency = 1000u;
    request.vendor_total = 15u;
    if (AcInventoryOperationValidateRequest(ext, request) !=
            AC_INVENTORY_ERROR_INVALID_QUANTITY) return 166;
    // A sale is of the whole stack (retail's sell list carries it; the server takes the whole item
    // whatever a line says), and it pays retail's price for the stack, not unit price x quantity.
    request.flags = AC_INVENTORY_REQUEST_VENDOR_SELL;
    request.vendor_line_count = 1u;
    request.vendor_lines[0] = {2000u, 22u, 5u, 20u};
    request.vendor_total = 100u;
    sellLine.total_price = 95u;
    if (AcInventoryOperationValidateRequest(ext, request) !=
        AC_INVENTORY_ERROR_NONE) return 75;
    if (AcInventoryOperationVendorCurrencyDelta(ext, request) != 95u) return 154;
    request.vendor_lines[0].quantity = 3u;
    request.vendor_total = 60u;
    if (AcInventoryOperationValidateRequest(ext, request) !=
        AC_INVENTORY_ERROR_INVALID_QUANTITY) return 155;
    request.vendor_lines[0].quantity = 6u;
    request.vendor_total = 120u;
    if (AcInventoryOperationValidateRequest(ext, request) !=
        AC_INVENTORY_ERROR_INVALID_QUANTITY) return 76;
    request.vendor_lines[0].quantity = 5u;
    request.vendor_total = 100u;
    request.vendor_session_generation = 3u;
    if (AcInventoryOperationValidateRequest(ext, request) !=
        AC_INVENTORY_ERROR_INVALID_REQUEST) return 77;
    request.vendor_session_generation = 2u;
    ext.vendor.header.generation_lo = 8u;
    ext.vendor.header.response_generation = 5u;
    ext.vendor.header.available_currency = 1060u;
    if (!AcInventoryOperationExpectedVendorState(
            ext.vendor, false, 900u, 2u, 4u, 7u, 1000u, 60u)) return 78;
    if (AcInventoryOperationExpectedVendorState(
            ext.vendor, false, 900u, 2u, 5u, 8u, 1060u, 60u)) return 79;
    ext.vendor.header.available_currency = 800u;
    if (!AcInventoryOperationExpectedVendorState(
            ext.vendor, true, 900u, 2u, 4u, 7u, 1000u, 200u)) return 80;
    ext.vendor.header.session_generation = 3u;
    if (!AcInventoryOperationExpectedVendorState(
            ext.vendor, true, 900u, 2u, 4u, 7u, 1000u, 200u)) return 81;
    ext.vendor.header.session_generation = 4u;
    if (AcInventoryOperationExpectedVendorState(
            ext.vendor, true, 900u, 2u, 4u, 7u, 1000u, 200u)) return 82;
    ext.vendor.header.session_generation = 3u;
    ext.vendor.header.vendor_iid = 901u;
    if (AcInventoryOperationExpectedVendorState(
            ext.vendor, true, 900u, 2u, 4u, 7u, 1000u, 200u)) return 83;
    ext.vendor.header.vendor_iid = 900u;
    // A purchase is all or nothing and the server prices a stack as a whole, below unit price x
    // quantity: any charge up to the validated total is the purchase; none, or more, is not.
    ext.vendor.header.available_currency = 810u;
    if (!AcInventoryOperationExpectedVendorState(
            ext.vendor, true, 900u, 2u, 4u, 7u, 1000u, 200u)) return 156;
    ext.vendor.header.available_currency = 1000u;
    if (AcInventoryOperationExpectedVendorState(
            ext.vendor, true, 900u, 2u, 4u, 7u, 1000u, 200u)) return 157;
    ext.vendor.header.available_currency = 799u;
    if (AcInventoryOperationExpectedVendorState(
            ext.vendor, true, 900u, 2u, 4u, 7u, 1000u, 200u)) return 84;
    if (!AcInventoryOperationVendorResponseAdvanced(
            ext.vendor, true, 900u, 2u, 4u, 7u, 1000u, 200u)) return 85;
    // A sale's answer can land before its payout (ACE answers before it makes the coins): an
    // unchanged or partly raised purse is still settling; the whole payout is the sale; a purse
    // that fell or overshot is not a sale settling; a purchase never settles.
    ext.vendor.header.available_currency = 1000u;
    if (!AcInventoryOperationVendorSaleSettling(ext.vendor, false, 1000u, 60u)) return 167;
    ext.vendor.header.available_currency = 1030u;
    if (!AcInventoryOperationVendorSaleSettling(ext.vendor, false, 1000u, 60u)) return 168;
    ext.vendor.header.available_currency = 1060u;
    if (AcInventoryOperationVendorSaleSettling(ext.vendor, false, 1000u, 60u)) return 169;
    ext.vendor.header.available_currency = 1070u;
    if (AcInventoryOperationVendorSaleSettling(ext.vendor, false, 1000u, 60u)) return 170;
    ext.vendor.header.available_currency = 990u;
    if (AcInventoryOperationVendorSaleSettling(ext.vendor, false, 1000u, 60u)) return 171;
    ext.vendor.header.available_currency = 1000u;
    if (AcInventoryOperationVendorSaleSettling(ext.vendor, true, 1000u, 60u)) return 172;
    ext.vendor.header.flags |= AC_VENDOR_SNAPSHOT_ALTERNATE_CURRENCY;
    if (AcInventoryOperationVendorSaleSettling(ext.vendor, false, 1000u, 60u)) return 173;
    ext.vendor.header.flags &= ~static_cast<uint32_t>(AC_VENDOR_SNAPSHOT_ALTERNATE_CURRENCY);
    ext.vendor.header.available_currency = 799u;
    ext.vendor.header.generation_lo = 7u;
    ext.vendor.header.session_generation = 2u;
    ext.vendor.header.available_currency = 1000u;
    request.schema = 0u;
    if (AcInventoryOperationValidateRequest(ext, request) !=
            AC_INVENTORY_ERROR_INVALID_REQUEST) return 86;
    request.schema = AC_INVENTORY_MAILBOX_SCHEMA;
    ext.vendor.header.response_generation = 0u;
    if (AcInventoryOperationValidateRequest(ext, request) !=
            AC_INVENTORY_ERROR_INVALID_REQUEST) return 87;
    ext.vendor.header.response_generation = 5u;
    ext.vendor.header.close_reason = AC_VENDOR_CLOSE_SERVER;
    if (AcInventoryOperationValidateRequest(ext, request) !=
            AC_INVENTORY_ERROR_INVALID_REQUEST) return 88;

    // VENDOR_CLOSE (v100) names the open vendor and the session the player saw -- or the one before
    // a refresh that raced it -- and nothing else. It pins neither the vendor generation nor a complete
    // stock list (an active session whose list overflowed still closes).
    ext.vendor.header.close_reason = AC_VENDOR_CLOSE_NONE;
    request = AcInventoryOperationMailbox{};
    request.schema = AC_INVENTORY_MAILBOX_SCHEMA;
    request.request_id_lo = 5u;
    request.bridge_epoch = 3u;
    request.player_epoch = 4u;
    request.expected_inventory_generation_lo = 5u;
    request.action = AC_INVENTORY_ACTION_VENDOR_CLOSE;
    request.source_iid = 900u;
    request.vendor_session_generation = 2u;
    if (AcInventoryOperationValidateRequest(ext, request) !=
            AC_INVENTORY_ERROR_NONE) return 130;
    ext.vendor.header.session_generation = 3u;
    if (AcInventoryOperationValidateRequest(ext, request) !=
            AC_INVENTORY_ERROR_NONE) return 131;
    ext.vendor.header.session_generation = 4u;
    if (AcInventoryOperationValidateRequest(ext, request) !=
            AC_INVENTORY_ERROR_STALE_GENERATION) return 132;
    ext.vendor.header.session_generation = 1u;
    if (AcInventoryOperationValidateRequest(ext, request) !=
            AC_INVENTORY_ERROR_STALE_GENERATION) return 133;
    ext.vendor.header.session_generation = 2u;
    request.vendor_session_generation = 0u;
    if (AcInventoryOperationValidateRequest(ext, request) !=
            AC_INVENTORY_ERROR_STALE_GENERATION) return 134;
    request.vendor_session_generation = 2u;
    if (!AcInventoryOperationVendorCloseSessionMatches(UINT32_MAX, 1u)) return 135;
    ext.vendor.header.flags &= ~AC_VENDOR_SNAPSHOT_ACTIVE;
    if (AcInventoryOperationValidateRequest(ext, request) !=
            AC_INVENTORY_ERROR_INVALID_REQUEST) return 136;
    ext.vendor.header.flags |= AC_VENDOR_SNAPSHOT_ACTIVE;
    ext.vendor.header.flags &= ~AC_VENDOR_SNAPSHOT_COMPLETE;
    ext.vendor.header.flags |= AC_VENDOR_SNAPSHOT_OVERFLOW;
    if (AcInventoryOperationValidateRequest(ext, request) !=
            AC_INVENTORY_ERROR_NONE) return 145;
    ext.vendor.header.flags &= ~AC_VENDOR_SNAPSHOT_OVERFLOW;
    ext.vendor.header.flags |= AC_VENDOR_SNAPSHOT_COMPLETE;
    ext.vendor.header.close_reason = AC_VENDOR_CLOSE_USER;
    if (AcInventoryOperationValidateRequest(ext, request) !=
            AC_INVENTORY_ERROR_INVALID_REQUEST) return 137;
    ext.vendor.header.close_reason = AC_VENDOR_CLOSE_NONE;
    request.source_iid = 901u;
    if (AcInventoryOperationValidateRequest(ext, request) !=
            AC_INVENTORY_ERROR_INVALID_REQUEST) return 138;
    request.source_iid = 900u;
    request.quantity = 1u;
    if (AcInventoryOperationValidateRequest(ext, request) !=
            AC_INVENTORY_ERROR_INVALID_REQUEST) return 139;
    request.quantity = 0u;
    request.vendor_line_count = 1u;
    if (AcInventoryOperationValidateRequest(ext, request) !=
            AC_INVENTORY_ERROR_INVALID_REQUEST) return 140;
    request.vendor_line_count = 0u;
    request.player_epoch = 5u;
    if (AcInventoryOperationValidateRequest(ext, request) !=
            AC_INVENTORY_ERROR_STALE_EPOCH) return 141;
    request.player_epoch = 4u;
    ext.vendor.header.generation_lo = 9u;
    if (AcInventoryOperationValidateRequest(ext, request) !=
            AC_INVENTORY_ERROR_NONE) return 142;
    // The dispatch itself proves the teardown, so the close is terminal on dispatch; a commit is not.
    if (!AcInventoryOperationTerminalizesOnDispatch(AC_INVENTORY_ACTION_VENDOR_CLOSE) ||
            AcInventoryOperationTerminalizesOnDispatch(AC_INVENTORY_ACTION_VENDOR_COMMIT)) return 143;
    if (AcInventoryOperationResolveDispatch(AC_INVENTORY_ACTION_VENDOR_CLOSE,
            AcInventoryNativeFailureScan{}).state != AC_INVENTORY_OPERATION_SUCCEEDED) return 144;
    return 0;
}

static int CheckUseDoneResolution()
{
    // v104: a use-with-target ends at the server's UseDone (live: a kit on yourself at full
    // health is WeenieErrorWithString 0x4FF then UseDone(0); an incomplete salvage bag is
    // UseDone(0x437); a pair with no recipe is a bare UseDone(0)).
    AcInventoryOperationResolution resolution = AcInventoryOperationResolveUseDone(false, 0u, 0u, false, 0u);
    if (resolution.state != AC_INVENTORY_OPERATION_NONE) return 145;
    resolution = AcInventoryOperationResolveUseDone(true, 0x437u, 0u, false, 0u);
    if (resolution.state != AC_INVENTORY_OPERATION_FAILED ||
        resolution.error != AC_INVENTORY_ERROR_SERVER_REFUSED ||
        resolution.native_error != 0x437u) return 146;
    resolution = AcInventoryOperationResolveUseDone(true, 0u, 0x4FFu, false, 0u);
    if (resolution.state != AC_INVENTORY_OPERATION_FAILED ||
        resolution.error != AC_INVENTORY_ERROR_SERVER_REFUSED ||
        resolution.native_error != 0x4FFu) return 147;
    // A refusal wins even if something else changed the inventory meanwhile.
    resolution = AcInventoryOperationResolveUseDone(true, 0x1Du, 0u, true, 0u);
    if (resolution.state != AC_INVENTORY_OPERATION_FAILED ||
        resolution.native_error != 0x1Du) return 148;
    resolution = AcInventoryOperationResolveUseDone(true, 0u, 0u, true, 0u);
    if (resolution.state != AC_INVENTORY_OPERATION_SUCCEEDED ||
        resolution.flags != AC_INVENTORY_RESULT_RECONCILED) return 149;
    // A clean UseDone with no inventory change waits out the settle window, then is "no effect".
    resolution = AcInventoryOperationResolveUseDone(
        true, 0u, 0u, false, AC_INVENTORY_USE_DONE_SETTLE_MS - 1u);
    if (resolution.state != AC_INVENTORY_OPERATION_NONE) return 150;
    resolution = AcInventoryOperationResolveUseDone(
        true, 0u, 0u, false, AC_INVENTORY_USE_DONE_SETTLE_MS);
    if (resolution.state != AC_INVENTORY_OPERATION_FAILED ||
        resolution.error != AC_INVENTORY_ERROR_SERVER_REFUSED ||
        resolution.native_error != 0u) return 151;

    // The latched terminal carries the native code into the published result.
    AcInventoryTerminalDelivery refused{};
    if (!AcInventoryOperationLatchTerminalDecision(refused, AC_INVENTORY_OPERATION_FAILED,
            AC_INVENTORY_ERROR_SERVER_REFUSED, AC_INVENTORY_RESULT_NONE, 0x4FFu) ||
        refused.native_error != 0x4FFu) return 152;
    if (AcInventoryOperationLatchTerminalDecision(refused, AC_INVENTORY_OPERATION_SUCCEEDED,
            AC_INVENTORY_ERROR_NONE, AC_INVENTORY_RESULT_NONE, 0u) ||
        refused.native_error != 0x4FFu) return 153;
    return 0;
}

static int CheckTargetQueryAskable(AcInventoryExtension& ext)
{
    // v106 (#1946): the target-mode hover question goes to the client only for an owned source
    // in a complete snapshot and some other target.
    memset(&ext, 0, sizeof(ext));
    ext.inventory.header.flags = AC_INVENTORY_SNAPSHOT_VALID | AC_INVENTORY_SNAPSHOT_COMPLETE;
    ext.inventory.header.node_count = 1u;
    ext.inventory.nodes[0].iid = 0x80000101u;
    if (!AcInventoryTargetQueryAskable(ext.inventory, 0x80000101u, 0x7A9B4021u)) return 200;
    if (AcInventoryTargetQueryAskable(ext.inventory, 0x80000102u, 0x7A9B4021u)) return 201;
    if (AcInventoryTargetQueryAskable(ext.inventory, 0x80000101u, 0u)) return 202;
    if (AcInventoryTargetQueryAskable(ext.inventory, 0x80000101u, 0x80000101u)) return 203;
    ext.inventory.header.flags = AC_INVENTORY_SNAPSHOT_VALID;
    if (AcInventoryTargetQueryAskable(ext.inventory, 0x80000101u, 0x7A9B4021u)) return 204;
    return 0;
}

int main()
{
    // The extension is 1.77 MiB, larger than the default Windows test-process
    // stack. Keep the ABI-sized fixture in static storage.
    static AcInventoryExtension ext{};
    if (const int failed = CheckSequenceAndResultRing(ext)) return failed;
    if (const int failed = CheckReconciliationAndResolution(ext)) return failed;
    if (const int failed = CheckNativeFailuresAndTerminalDelivery(ext)) return failed;
    if (const int failed = CheckRequestValidationAndTake(ext)) return failed;
    if (const int failed = CheckHousingStoreAndHookPlacement(ext)) return failed;
    if (const int failed = CheckVendorCommitAndClose(ext)) return failed;
    if (const int failed = CheckUseDoneResolution()) return failed;
    if (const int failed = CheckTargetQueryAskable(ext)) return failed;
    return 0;
}
